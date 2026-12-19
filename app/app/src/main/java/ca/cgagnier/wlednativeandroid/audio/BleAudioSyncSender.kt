package ca.cgagnier.wlednativeandroid.audio

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import androidx.core.content.ContextCompat
import co.touchlab.kermit.Logger
import java.util.UUID

private const val TAG = "BleAudioSyncSender"
private val logger = Logger.withTag(TAG)

/**
 * 通过 BLE GATT 把 Audio Sync v2 包写给灯具（C01/G01 均支持）。
 *
 * 固件只接受无回执写入，所以这里连接完成后主动把 MTU 提到 185：
 * 一个 44 字节的包需要 MTU ≥ 47 才能整包写入，更小的 MTU 会先不发送并重试一次。
 * 断开后按固定退避重扫重连，生命周期完全由 [AudioStreamService] 控制。
 *
 * 回调和写入可能来自不同线程，所有 GATT 状态都经 [gattLock] 串行化；
 * 回调线程上只做状态更新与投递重连，不做任何阻塞操作。
 */
@SuppressLint("MissingPermission")
class BleAudioSyncSender(context: Context) : AudioTransport {

    private val appContext = context.applicationContext
    private val bluetoothManager =
        appContext.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
    private val handler = Handler(Looper.getMainLooper())
    private val gattLock = Any()

    @Volatile
    private var running = false

    private var gatt: BluetoothGatt? = null
    private var rxCharacteristic: BluetoothGattCharacteristic? = null
    private var mtuReady = false
    private var mtuRetried = false

    @Volatile
    private var scanning = false

    /**
     * 扫描代次：每次 startScan 分配新代次、stopScan 递增作废。
     * Android 回调不带令牌，靠每轮新建的 ScanCallback 捕获代次
     * 区分——旧扫描迟到的 onScanFailed/onScanResult 代次不符
     * 直接丢弃，不能清掉新扫描的 scanning 或污染候选。只在
     * gattLock 内读写。
     */
    private var scanGeneration = 0L
    private var activeScanCallback: ScanCallback? = null
    private var bestNamedResult: ScanResult? = null
    private var bestOtherResult: ScanResult? = null

    override val type: AudioTransportType = AudioTransportType.BLE

    override fun start(): Boolean {
        // 检查与置位原子化：与 stop() 并发时不会出现已停又被拉起的半开状态
        synchronized(gattLock) {
            if (running) return true
            running = true
        }
        if (!isSupported(appContext) || !hasPermissions(appContext)) {
            logger.w { "BLE audio unavailable (supported=${isSupported(appContext)})" }
            synchronized(gattLock) { running = false }
            return false
        }
        val adapter = bluetoothManager?.adapter
        if (adapter == null || !runCatching { adapter.isEnabled }.getOrDefault(false)) {
            synchronized(gattLock) { running = false }
            return false
        }
        handler.post { startScan() }
        return true
    }

    override fun send(frame: AudioFrame): Boolean {
        val payload = WledAudioSyncPacket.encode(frame)
        synchronized(gattLock) {
            if (!running || !mtuReady) return false
            val activeGatt = gatt ?: return false
            val characteristic = rxCharacteristic ?: return false
            return try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    activeGatt.writeCharacteristic(
                        characteristic,
                        payload,
                        BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE,
                    ) == BluetoothStatusCodes.SUCCESS
                } else {
                    writeLegacy(activeGatt, characteristic, payload)
                }
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                // 连接在写入瞬间被系统回收属于正常竞争，这一帧丢掉即可；
                // 保留宽捕获不让单帧失败打断采集循环，但留日志区分真故障。
                logger.w(e) { "BLE audio sync write failed" }
                false
            }
        }
    }

    @Suppress("DEPRECATION")
    private fun writeLegacy(
        activeGatt: BluetoothGatt,
        characteristic: BluetoothGattCharacteristic,
        payload: ByteArray,
    ): Boolean {
        characteristic.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        characteristic.value = payload
        return activeGatt.writeCharacteristic(characteristic)
    }

    override fun stop() {
        synchronized(gattLock) { running = false }
        handler.removeCallbacksAndMessages(null)
        stopScan()
        resetConnection()
    }

    // region 扫描与连接

    @SuppressLint("MissingPermission")
    private fun startScan() {
        if (!running || scanning) return
        val scanner = runCatching {
            bluetoothManager?.adapter?.takeIf { it.isEnabled }?.bluetoothLeScanner
        }.getOrNull()
        if (scanner == null) {
            scheduleReconnect()
            return
        }
        // 占位与系统 startScan 同一临界区：只先占位、锁外启动时，
        // stop() 可插进中间——scanning 被清、系统 stopScan 停的是
        // 尚未启动的扫描，随后 startScan 真正启动却无人再停。
        // 持锁启动后 stop() 只能在启动完成后执行，stopScan 必能停掉。
        // 每轮新建捕获代次的回调，旧轮迟到回调靠代次丢弃。
        // 返回 null 表示已被 stop/同步失败处理过，不再排重连。
        val started = synchronized(gattLock) {
            if (!running || scanning) return
            scanning = true
            bestNamedResult = null
            bestOtherResult = null
            val callback = ScanSessionCallback(++scanGeneration)
            activeScanCallback = callback
            val ok = runCatching {
                scanner.startScan(listOf(SCAN_FILTER), SCAN_SETTINGS, callback)
            }.isSuccess
            when {
                !ok -> {
                    scanning = false
                    activeScanCallback = null
                    false
                }

                !running || !scanning -> {
                    // 启动后复核：期间已被 stop（或同步 onScanFailed）
                    // 则立即停掉刚启动的扫描并作废本轮代次。
                    scanning = false
                    scanGeneration += 1
                    activeScanCallback = null
                    runCatching { scanner.stopScan(callback) }
                    null
                }

                else -> true
            }
        }
        if (started == null) return
        if (!started) {
            scheduleReconnect()
            return
        }
        handler.removeCallbacks(scanWindowRunnable)
        handler.postDelayed(scanWindowRunnable, SCAN_WINDOW_MS)
    }

    private val scanWindowRunnable = Runnable { finishScan() }

    private fun finishScan() {
        if (!running || !scanning) return
        stopScan()
        val target = synchronized(gattLock) { bestNamedResult ?: bestOtherResult }
        if (target == null) {
            scheduleReconnect()
            return
        }
        connect(target.device)
    }

    @SuppressLint("MissingPermission")
    private fun stopScan() {
        // 系统 stopScan 与状态清零同一临界区，与 startScan 的持锁
        // 启动互斥，杜绝启停脱节留下无人停的扫描。递增代次作废
        // 本轮回调：停扫后迟到的结果/失败回调一律丢弃。
        synchronized(gattLock) {
            if (!scanning) return
            scanning = false
            scanGeneration += 1
            val callback = activeScanCallback
            activeScanCallback = null
            if (callback != null) {
                runCatching {
                    bluetoothManager?.adapter?.bluetoothLeScanner?.stopScan(callback)
                }
            }
        }
        handler.removeCallbacks(scanWindowRunnable)
    }

    @SuppressLint("MissingPermission")
    private fun connect(device: BluetoothDevice) {
        if (!running) return
        resetConnection()
        // connectGatt 与装入同一临界区：回调先到时会在锁上等装入完成，
        // 身份校验不会把新连接自己的回调误判为旧连接；stop() 也无法
        // 插进中间造成装上无人关的 GATT 泄漏。
        val newGatt = synchronized(gattLock) {
            if (!running) return
            val created = runCatching {
                device.connectGatt(appContext, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
            }.getOrNull()
            if (created != null) {
                gatt = created
                mtuReady = false
                mtuRetried = false
            }
            created
        }
        if (newGatt == null) scheduleReconnect()
    }

    private fun scheduleReconnect() {
        if (!running) return
        handler.removeCallbacks(reconnectRunnable)
        handler.postDelayed(reconnectRunnable, RECONNECT_DELAY_MS)
    }

    private val reconnectRunnable = Runnable { startScan() }

    /** 丢弃当前连接并让下一次扫描从干净状态开始。 */
    private fun resetConnection() {
        val previous = synchronized(gattLock) {
            mtuReady = false
            rxCharacteristic = null
            val current = gatt
            gatt = null
            current
        }
        previous?.let { connection ->
            runCatching { connection.disconnect() }
            runCatching { connection.close() }
        }
    }

    // endregion

    // region 回调

    /** 每轮扫描一个实例，捕获本轮代次；迟到回调靠代次识别丢弃。 */
    private inner class ScanSessionCallback(private val generation: Long) : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            collectCandidate(generation, result)
        }

        override fun onBatchScanResults(results: MutableList<ScanResult>) {
            results.forEach { collectCandidate(generation, it) }
        }

        override fun onScanFailed(errorCode: Int) {
            // 旧轮迟到的失败回调不能清新扫描的 scanning、不能排重连
            val current = synchronized(gattLock) {
                if (generation != scanGeneration || !scanning) {
                    false
                } else {
                    scanning = false
                    activeScanCallback = null
                    true
                }
            }
            if (!current) return
            logger.w { "BLE scan failed: $errorCode" }
            handler.removeCallbacks(scanWindowRunnable)
            scheduleReconnect()
        }
    }

    private fun collectCandidate(generation: Long, result: ScanResult) {
        val name = result.scanRecord?.deviceName
            ?: runCatching { result.device.name }.getOrNull()
        synchronized(gattLock) {
            if (generation != scanGeneration || !scanning) return
            if (name != null && DEVICE_NAME_PREFIXES.any { name.startsWith(it) }) {
                if (bestNamedResult == null || result.rssi > bestNamedResult!!.rssi) {
                    bestNamedResult = result
                }
            } else if (bestOtherResult == null || result.rssi > bestOtherResult!!.rssi) {
                bestOtherResult = result
            }
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(connection: BluetoothGatt, status: Int, newState: Int) {
            if (!running || !isCurrent(connection)) return
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                val discovering = synchronized(gattLock) {
                    runCatching { connection.discoverServices() }.getOrDefault(false)
                }
                if (!discovering) {
                    logger.w { "discoverServices rejected" }
                    resetIfCurrent(connection)
                    scheduleReconnect()
                }
                return
            }
            if (newState == BluetoothProfile.STATE_DISCONNECTED || status != BluetoothGatt.GATT_SUCCESS) {
                resetIfCurrent(connection)
                scheduleReconnect()
            }
        }

        override fun onServicesDiscovered(connection: BluetoothGatt, status: Int) {
            if (!isCurrent(connection)) return
            if (status != BluetoothGatt.GATT_SUCCESS) {
                resetIfCurrent(connection)
                scheduleReconnect()
                return
            }
            val characteristic = connection
                .getService(SERVICE_UUID)
                ?.getCharacteristic(RX_CHARACTERISTIC_UUID)
            if (characteristic == null) {
                logger.w { "RX characteristic not found" }
                resetIfCurrent(connection)
                scheduleReconnect()
                return
            }
            // 身份复核与装入同一临界区：旧连接迟到的回调不能把自己的
            // characteristic 装到新连接上（isCurrent 的先查后装有竞态窗）。
            val installed = synchronized(gattLock) {
                if (!running || gatt !== connection) {
                    false
                } else {
                    characteristic.writeType =
                        BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
                    rxCharacteristic = characteristic
                    mtuReady = false
                    mtuRetried = false
                    true
                }
            }
            if (!installed) return
            // MTU 协商结果通过 onMtuChanged 回来，成功之前 send() 一直返回 false
            val requested = synchronized(gattLock) {
                gatt === connection &&
                    runCatching { connection.requestMtu(MTU_REQUEST) }.getOrDefault(false)
            }
            if (!requested) {
                resetIfCurrent(connection)
                scheduleReconnect()
            }
        }

        override fun onMtuChanged(connection: BluetoothGatt, mtu: Int, status: Int) {
            if (!isCurrent(connection)) return
            if (status == BluetoothGatt.GATT_SUCCESS && mtu >= MIN_USABLE_MTU) {
                synchronized(gattLock) {
                    if (running && gatt === connection) mtuReady = true
                }
                return
            }
            val retry = synchronized(gattLock) {
                if (!running || gatt !== connection || mtuRetried) {
                    false
                } else {
                    mtuRetried = true
                    true
                }
            }
            val retried = retry && synchronized(gattLock) {
                gatt === connection &&
                    runCatching { connection.requestMtu(MTU_REQUEST) }.getOrDefault(false)
            }
            if (retried) return
            logger.w { "MTU negotiation failed (mtu=$mtu, status=$status)" }
            resetIfCurrent(connection)
            scheduleReconnect()
        }
    }

    private fun isCurrent(connection: BluetoothGatt): Boolean = synchronized(gattLock) { gatt === connection }

    private fun resetIfCurrent(connection: BluetoothGatt) {
        // 身份判断与摘除同一临界区：旧写法先查后摘，中间装上的
        // 新连接会被旧回调误摘。
        val previous = synchronized(gattLock) {
            if (gatt !== connection) return
            mtuReady = false
            rxCharacteristic = null
            val current = gatt
            gatt = null
            current
        }
        previous?.let {
            runCatching { it.disconnect() }
            runCatching { it.close() }
        }
    }

    // endregion

    companion object {
        /** 固件在广播里携带的自定义服务 UUID。 */
        val SERVICE_UUID: UUID = UUID.fromString("6b1d0001-3c2a-4f5e-9d8b-0a1b2c3d4e5f")

        /** 音频包写入特征。 */
        val RX_CHARACTERISTIC_UUID: UUID = UUID.fromString("6b1d0002-3c2a-4f5e-9d8b-0a1b2c3d4e5f")

        private val DEVICE_NAME_PREFIXES = listOf("C01-", "G01-")
        private const val MTU_REQUEST = 185
        private const val MIN_USABLE_MTU = 47
        private const val SCAN_WINDOW_MS = 2_000L
        private const val RECONNECT_DELAY_MS = 2_000L

        private val SCAN_FILTER = ScanFilter.Builder()
            .setServiceUuid(ParcelUuid(SERVICE_UUID))
            .build()
        private val SCAN_SETTINGS = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()

        /** 蓝牙音频需要 Android 10+ 与 BLE 硬件（C01/G01 固件均已编入）。 */
        fun isSupported(context: Context): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q &&
            context.packageManager.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE)

        /**
         * 扫描/连接所需权限：
         * - Android 12+：BLUETOOTH_SCAN + BLUETOOTH_CONNECT
         * - Android 10/11：定位权限（系统把 BLE 扫描算作定位）
         */
        fun hasPermissions(context: Context): Boolean {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                return isGranted(context, Manifest.permission.BLUETOOTH_SCAN) &&
                    isGranted(context, Manifest.permission.BLUETOOTH_CONNECT)
            }
            return isGranted(context, Manifest.permission.ACCESS_FINE_LOCATION)
        }

        private fun isGranted(context: Context, permission: String): Boolean =
            ContextCompat.checkSelfPermission(context, permission) ==
                PackageManager.PERMISSION_GRANTED
    }
}
