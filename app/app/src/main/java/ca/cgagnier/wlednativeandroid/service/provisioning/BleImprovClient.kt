package ca.cgagnier.wlednativeandroid.service.provisioning

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.BluetoothLeScanner
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import androidx.core.content.ContextCompat
import co.touchlab.kermit.Logger
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.util.ArrayDeque
import java.util.UUID

private const val TAG = "BleImprovClient"
private val logger = Logger.withTag(TAG)

// Improv 帧布局：magic(6) + version + type + payloadLength + payload + checksum。
// 帧编解码是纯逻辑，放在文件级（见文件末尾），客户端类只管连接状态机。
private const val BYTE_MASK = 0xFF
private const val MAGIC_LENGTH = 6
private const val VERSION_OFFSET = 6
private const val TYPE_OFFSET = 7
private const val PAYLOAD_LENGTH_OFFSET = 8
private const val PAYLOAD_OFFSET = 9
private const val COMMAND_ID_OFFSET = 9
private const val DATA_LENGTH_OFFSET = 10
private const val COMMAND_DATA_OFFSET = 11

/** 空 payload 的最小帧长（magic+version+type+length+checksum）。 */
private const val MIN_FRAME_SIZE = 10
private const val FRAME_OVERHEAD = 10
private const val PROTOCOL_VERSION = 1
private const val PACKET_RPC_COMMAND = 0x03
private const val AUTH_OPEN = 0x01

data class BleProvisioningDevice(val address: String, val name: String, val rssi: Int)

data class ProvisioningWifiNetwork(val ssid: String, val rssi: Int, val secure: Boolean)

/**
 * Native Android Improv Wi-Fi client used by the "Add device" flow.
 *
 * 线程模型：公开方法与 Handler 任务在主线程，GATT/扫描回调在 binder 线程。
 * 全部可变状态经 [lock] 串行化；回调先做连接身份校验（旧连接迟到的回调
 * 不能误杀新会话），[Listener] 一律投递回主线程再调用（监听方直接改
 * Compose 状态，binder 线程上改会与主线程读改写竞态）。
 *
 * Scans are filtered by the standard Improv service UUID. Credentials and Wi-Fi
 * scans use the standard Improv RPC frames; `GET_IP` is a small LumiIsle vendor
 * extension so the app can add the lamp without waiting for mDNS.
 */
@SuppressLint("MissingPermission")
class BleImprovClient(context: Context) {

    interface Listener {
        fun onLampConnected(deviceName: String)
        fun onNetworks(networks: List<ProvisioningWifiNetwork>, scanComplete: Boolean, timedOut: Boolean)
        fun onProvisioningState(state: Int)
        fun onLampAddress(ipAddress: String)
        fun onError(message: String)
    }

    private val appContext = context.applicationContext
    private val bluetoothManager =
        appContext.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
    private val mainHandler by lazy { Handler(Looper.getMainLooper()) }

    private val _scanResults = MutableStateFlow<List<BleProvisioningDevice>>(emptyList())
    val scanResults = _scanResults.asStateFlow()

    private val lock = Any()
    private var listener: Listener? = null

    /** 会话代次：投递到主线程的通知若跨代（已断开/重连）直接丢弃。 */
    private var generation = 0
    private var scanning = false
    private var sessionActive = false
    private var gatt: BluetoothGatt? = null
    private var commandCharacteristic: BluetoothGattCharacteristic? = null
    private var writingCommand = false
    private var writingDescriptor = false
    private var ready = false

    // 配网特征要求加密链路（READ_ENC/WRITE_ENC）：未 bond 时先
    // createBond，等 BOND_BONDED 广播再 discoverServices。
    // bondReceiver 只在会话期间注册，disconnectLocked 注销；
    // awaitingBond 区分“正在等配对”与普通断开，discoveryStarted
    // 防 bond 广播与连接回调重复触发服务发现。
    private var bondReceiver: BroadcastReceiver? = null
    private var awaitingBond = false
    private var discoveryStarted = false

    // 已 bond 不等于当前链路已加密：发现服务后先读一次 state
    // 特征（READ_ENC），逼系统用存量 LTK 完成透明重加密，读成功
    // 才订阅 CCCD。否则 CCCD 订阅可能落在加密协商完成之前，
    // 固件侧会暂缓通知甚至超时断开。pendingNotifyCharacteristics
    // 暂存待订阅特征，awaitingEncryptionRead 区分这次读与其它读。
    private var pendingNotifyCharacteristics: List<BluetoothGattCharacteristic> = emptyList()
    private var awaitingEncryptionRead = false

    private val commandQueue = ArrayDeque<ByteArray>()
    private val descriptorQueue = ArrayDeque<BluetoothGattDescriptor>()

    private var networkRetries = 0
    private var provisioningStartedAt = 0L
    private var lastState = 0

    fun startScan() = synchronized(lock) { startScanLocked() }

    private fun startScanLocked() {
        if (scanning) return
        if (!hasPermissions(appContext)) {
            listener?.onError("Bluetooth permission is missing")
            return
        }
        val adapter = bluetoothManager?.adapter
        if (adapter == null) {
            listener?.onError("Bluetooth is unavailable")
            return
        }
        if (!runCatching { adapter.isEnabled }.getOrDefault(false)) {
            listener?.onError("Bluetooth is turned off")
            return
        }
        val scanner = runCatching { adapter.bluetoothLeScanner }.getOrNull()
        if (scanner == null) {
            listener?.onError("Bluetooth scan could not start")
            return
        }
        startScanWith(scanner)
    }

    /** 前置检查已通过后真正启动扫描（调用方须持 lock）。 */
    private fun startScanWith(scanner: BluetoothLeScanner) {
        _scanResults.value = emptyList()
        scanning = true
        val started = runCatching {
            val filter = ScanFilter.Builder()
                .setServiceUuid(ParcelUuid(IMPROV_SERVICE_UUID))
                .build()
            val settings = ScanSettings.Builder()
                .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                .build()
            scanner.startScan(listOf(filter), settings, scanCallback)
        }.isSuccess
        if (!started) {
            scanning = false
            listener?.onError("Bluetooth scan could not start")
            return
        }
        mainHandler.postDelayed(scanTimeout, SCAN_TIMEOUT_MS)
    }

    fun stopScan() = synchronized(lock) { stopScanLocked() }

    private fun stopScanLocked() {
        if (!scanning) return
        scanning = false
        mainHandler.removeCallbacks(scanTimeout)
        runCatching { bluetoothManager?.adapter?.bluetoothLeScanner?.stopScan(scanCallback) }
    }

    fun connect(address: String, listener: Listener) = synchronized(lock) {
        connectLocked(address, listener)
    }

    private fun connectLocked(address: String, listener: Listener) {
        generation++
        if (!hasPermissions(appContext)) {
            listener.onError("Bluetooth permission is missing")
            return
        }
        disconnectLocked()
        this.listener = listener
        sessionActive = true
        stopScanLocked()
        val device = runCatching { bluetoothManager?.adapter?.getRemoteDevice(address) }.getOrNull()
        if (device == null) {
            listener.onError("The selected lamp is no longer available")
            sessionActive = false
            return
        }
        gatt = runCatching {
            device.connectGatt(appContext, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
        }.getOrNull()
        if (gatt == null) {
            listener.onError("Could not connect to the selected lamp")
            sessionActive = false
            return
        }
        registerBondReceiverLocked()
        mainHandler.postDelayed(connectionTimeout, CONNECTION_TIMEOUT_MS)
    }

    fun requestNetworks() = synchronized(lock) {
        if (!sessionActive) {
            // 会话已结束时旧写法仍入队并靠重试计时器报超时，
            // 界面要空转 60 秒；直接报错让界面恢复。
            postListener { it.onError("Bluetooth connection to the lamp was lost") }
            return@synchronized
        }
        networkRetries = 0
        enqueueCommand(improvCommandFrame(CMD_GET_WIFI_NETWORKS))
        scheduleNetworkRetry()
    }

    // Resend on a timer, not only when an empty result arrives: if the
    // lamp's reply is lost (or never sent) there is no empty result to
    // react to, and the UI would spin forever.
    private fun scheduleNetworkRetry() {
        mainHandler.removeCallbacks(networkRetryRunnable)
        mainHandler.postDelayed(networkRetryRunnable, NETWORK_RETRY_MS)
    }

    /** True only while a lamp session is connected and subscribed. */
    fun isReady(): Boolean = synchronized(lock) { sessionActive && ready && gatt != null }

    fun sendCredentials(ssid: String, password: String) = synchronized(lock) {
        sendCredentialsLocked(ssid, password)
    }

    private fun sendCredentialsLocked(ssid: String, password: String) {
        // 协议长度字段是字节数：多字节 SSID 按字符数校验会超长，
        // 长度字节溢出后整帧被灯拒绝且无明确报错。
        if (ssid.isBlank() ||
            ssid.toByteArray(Charsets.UTF_8).size > MAX_SSID_BYTES ||
            password.toByteArray(Charsets.UTF_8).size > MAX_PASSWORD_BYTES
        ) {
            listener?.onError("The Wi-Fi name or password is invalid")
            return
        }
        if (!(sessionActive && ready && gatt != null)) {
            // Queueing here would wait forever for a session that has
            // already ended (field log: manual submit after a BLE
            // disconnect produced no lamp-side log at all).
            listener?.onError("Bluetooth connection to the lamp was lost")
            return
        }
        val ssidBytes = ssid.toByteArray(Charsets.UTF_8)
        val passwordBytes = password.toByteArray(Charsets.UTF_8)
        // 长度前缀 + 内容依次拼接（不用 spread，避免逐字节装箱式展开）
        val data = byteArrayOf(ssidBytes.size.toByte()) + ssidBytes +
            byteArrayOf(passwordBytes.size.toByte()) + passwordBytes
        provisioningStartedAt = System.currentTimeMillis()
        lastState = STATE_PROVISIONING
        enqueueCommand(improvCommandFrame(CMD_WIFI_SETTINGS, data))
        mainHandler.postDelayed(pollRunnable, POLL_INTERVAL_MS)
    }

    fun disconnect() = synchronized(lock) { disconnectLocked() }

    private fun disconnectLocked() {
        generation++
        mainHandler.removeCallbacks(connectionTimeout)
        mainHandler.removeCallbacks(pollRunnable)
        mainHandler.removeCallbacks(networkRetryRunnable)
        mainHandler.removeCallbacks(writeTimeoutRunnable)
        // 旧写法只摘扫描超时任务不真正停扫：disconnect 后扫描
        // 可能一直跑（低延迟模式耗电），且结果继续进列表。
        stopScanLocked()
        sessionActive = false
        ready = false
        awaitingBond = false
        discoveryStarted = false
        pendingNotifyCharacteristics = emptyList()
        awaitingEncryptionRead = false
        unregisterBondReceiverLocked()
        writingCommand = false
        writingDescriptor = false
        networkRetries = 0
        commandQueue.clear()
        descriptorQueue.clear()
        val previous = gatt
        gatt = null
        commandCharacteristic = null
        previous?.let {
            runCatching { it.disconnect() }
            runCatching { it.close() }
        }
    }

    fun clearListener() = synchronized(lock) {
        generation++
        listener = null
    }

    /** 回调线程上调用：把监听通知投递回主线程，顺序由 Handler 队列保证。 */
    private fun postListener(block: (Listener) -> Unit) {
        val target = listener ?: return
        val postedGeneration = generation
        mainHandler.post {
            synchronized(lock) {
                if (postedGeneration == generation) block(target)
            }
        }
    }

    /** GATT 回调统一入口：加锁 + 身份校验，旧连接迟到回调直接丢弃。 */
    private fun onGattCallback(activeGatt: BluetoothGatt, block: () -> Unit) {
        synchronized(lock) {
            if (gatt !== activeGatt || !sessionActive) return
            block()
        }
    }

    private fun enqueueCommand(command: ByteArray) {
        // 轮询/重试每 1.5 秒入队一条查询命令；写入卡住时旧写法
        // 队列无界增长，恢复后还要逐条把过期查询发完。查询类命令
        // 幂等：同命令已在队列里就不再重复入队，队列再设硬上限。
        val commandId = command.getOrNull(COMMAND_ID_OFFSET)?.toInt()?.and(BYTE_MASK)
        if (commandId != null && commandId in COALESCABLE_COMMANDS &&
            commandQueue.any { it.getOrNull(COMMAND_ID_OFFSET)?.toInt()?.and(BYTE_MASK) == commandId }
        ) {
            return
        }
        if (commandQueue.size >= MAX_QUEUED_COMMANDS) {
            logger.w { "BLE command queue full, dropping oldest" }
            commandQueue.removeFirst()
        }
        commandQueue.addLast(command)
        if (ready) writeNextCommand()
    }

    private fun writeNextCommand() {
        if (writingCommand || commandQueue.isEmpty()) return
        val activeGatt = gatt ?: return
        val characteristic = commandCharacteristic ?: return
        val value = commandQueue.removeFirst()
        writingCommand = true
        val submitted = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            activeGatt.writeCharacteristic(
                characteristic,
                value,
                BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT,
            ) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            run {
                characteristic.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                characteristic.value = value
                activeGatt.writeCharacteristic(characteristic)
            }
        }
        if (!submitted) {
            writingCommand = false
            postListener { it.onError("Could not send data to the lamp") }
        } else {
            // onCharacteristicWrite 可能永不回来（连接假死）：没有
            // 超时的话 writingCommand 永久置位，后续命令全部堵死。
            mainHandler.removeCallbacks(writeTimeoutRunnable)
            mainHandler.postDelayed(writeTimeoutRunnable, WRITE_TIMEOUT_MS)
        }
    }

    private val writeTimeoutRunnable = Runnable {
        synchronized(lock) {
            if (sessionActive && (writingCommand || writingDescriptor)) {
                failSession("The lamp did not respond over Bluetooth")
            }
        }
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            addScanResult(result)
        }

        override fun onBatchScanResults(results: MutableList<ScanResult>) {
            results.forEach(::addScanResult)
        }

        override fun onScanFailed(errorCode: Int) {
            synchronized(lock) {
                scanning = false
                mainHandler.removeCallbacks(scanTimeout)
                logger.w { "BLE scan failed: $errorCode" }
                postListener { it.onError("Bluetooth scan failed ($errorCode)") }
            }
        }
    }

    private fun addScanResult(result: ScanResult) {
        val name = result.scanRecord?.deviceName
            ?: runCatching { result.device.name }.getOrNull()
            ?: "LumiIsle"
        val item = BleProvisioningDevice(
            address = result.device.address,
            name = name,
            rssi = result.rssi,
        )
        // 低延迟扫描回调密集且在 binder 线程：检查 scanning 与写入
        // 必须同一临界区，否则停扫后迟到回调仍能把结果写进列表；
        // 读改写原子化也防并发回调互相覆盖丢结果。
        synchronized(lock) {
            if (!scanning) return
            _scanResults.update { current ->
                (current.filterNot { it.address == item.address } + item)
                    .sortedByDescending { it.rssi }
            }
        }
    }

    private val scanTimeout = Runnable {
        synchronized(lock) { stopScanLocked() }
    }

    private val connectionTimeout = Runnable {
        synchronized(lock) {
            if (sessionActive && !ready) {
                listener?.onError("The lamp did not respond over Bluetooth")
                disconnectLocked()
            }
        }
    }

    private val pollRunnable: Runnable = Runnable {
        synchronized(lock) { pollLocked() }
    }

    private fun pollLocked() {
        if (!sessionActive) return
        if (System.currentTimeMillis() - provisioningStartedAt > PROVISION_TIMEOUT_MS) {
            listener?.onError("The lamp could not join this Wi-Fi")
            mainHandler.removeCallbacks(pollRunnable)
            return
        }
        enqueueCommand(improvCommandFrame(CMD_GET_CURRENT_STATE))
        if (lastState == STATE_PROVISIONED) enqueueCommand(improvCommandFrame(CMD_GET_IP))
        mainHandler.postDelayed(pollRunnable, POLL_INTERVAL_MS)
    }

    private val networkRetryRunnable: Runnable = Runnable {
        synchronized(lock) {
            if (!sessionActive) return@synchronized
            if (networkRetries < MAX_NETWORK_RETRIES) {
                networkRetries++
                enqueueCommand(improvCommandFrame(CMD_GET_WIFI_NETWORKS))
                scheduleNetworkRetry()
            } else {
                listener?.onNetworks(emptyList(), scanComplete = true, timedOut = true)
            }
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(activeGatt: BluetoothGatt, status: Int, newState: Int) {
            onGattCallback(activeGatt) {
                if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                    // 不在此取消 connectionTimeout：连上只是第一步，
                    // 配对/服务发现/描述符订阅/MTU 协商任一卡住都靠它兜底，
                    // 直到 initializeSession 真正 ready 才摘除。
                    startBondingOrDiscoverLocked(activeGatt)
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED ||
                    status != BluetoothGatt.GATT_SUCCESS
                ) {
                    failSession("The Bluetooth connection to the lamp was interrupted")
                }
            }
        }

        override fun onServicesDiscovered(activeGatt: BluetoothGatt, status: Int) {
            onGattCallback(activeGatt) { onServicesDiscoveredLocked(activeGatt, status) }
        }

        private fun onServicesDiscoveredLocked(activeGatt: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failSession("Bluetooth service discovery failed")
                return
            }
            val service = activeGatt.getService(IMPROV_SERVICE_UUID) ?: run {
                failSession("This lamp does not support the LumiIsle provisioning service")
                return
            }
            val command = service.getCharacteristic(IMPROV_RPC_COMMAND_UUID)
            // state/error/result 三个通知特征缺一不可
            val notifyCharacteristics = listOfNotNull(
                service.getCharacteristic(IMPROV_STATE_UUID),
                service.getCharacteristic(IMPROV_ERROR_UUID),
                service.getCharacteristic(IMPROV_RPC_RESULT_UUID),
            )
            if (command == null || notifyCharacteristics.size != NOTIFY_CHARACTERISTIC_COUNT) {
                failSession("The lamp provisioning service is incomplete")
                return
            }
            commandCharacteristic = command
            // 先读 state（READ_ENC）触发已 bond 链路的透明重加密，
            // 读成功（onCharacteristicRead）再订阅三个 CCCD；
            // 直接订阅可能抢在加密完成之前。
            pendingNotifyCharacteristics = notifyCharacteristics
            awaitingEncryptionRead = true
            if (!activeGatt.readCharacteristic(notifyCharacteristics.first())) {
                awaitingEncryptionRead = false
                failSession("Bluetooth pairing with the lamp failed")
            }
        }

        // API 33+ 的读回调（带 value）；与旧重载共用同一处理，
        // awaitingEncryptionRead 保证只推进一次。
        override fun onCharacteristicRead(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
            status: Int,
        ) {
            onGattCallback(activeGatt) { onEncryptionReadLocked(activeGatt, status) }
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicRead(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            onGattCallback(activeGatt) { onEncryptionReadLocked(activeGatt, status) }
        }

        private fun onEncryptionReadLocked(activeGatt: BluetoothGatt, status: Int) {
            if (!awaitingEncryptionRead) return
            awaitingEncryptionRead = false
            if (status != BluetoothGatt.GATT_SUCCESS) {
                // 单边丢 bond（手机或灯一侧删了配对）时读加密特征
                // 会失败；不做隐藏 API 的 removeBond，给明确提示
                // 让用户在系统蓝牙设置里取消配对后重试。
                failSession(
                    "Bluetooth pairing with the lamp failed. " +
                        "If you paired before, forget the lamp in system " +
                        "Bluetooth settings and retry",
                )
                return
            }
            // 链路已加密，现在才订阅通知。
            for (characteristic in pendingNotifyCharacteristics) {
                activeGatt.setCharacteristicNotification(characteristic, true)
                val descriptor = characteristic.getDescriptor(CLIENT_CONFIG_UUID)
                if (descriptor != null) descriptorQueue.addLast(descriptor)
            }
            pendingNotifyCharacteristics = emptyList()
            writeNextDescriptor()
        }

        override fun onDescriptorWrite(activeGatt: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            onGattCallback(activeGatt) {
                writingDescriptor = false
                mainHandler.removeCallbacks(writeTimeoutRunnable)
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    failSession("Could not subscribe to lamp status")
                } else {
                    writeNextDescriptor()
                }
            }
        }

        override fun onMtuChanged(activeGatt: BluetoothGatt, mtu: Int, status: Int) {
            onGattCallback(activeGatt) {
                // 按实际 MTU 判断而非只看 status：Android 14+ 上
                // status 非 SUCCESS 时 MTU 可能已经够用，只看 status
                // 会误杀；反之 status 成功但 MTU 太小，凭据帧
                // （最大 110 字节，ATT 载荷 mtu-3）装不下，发送必失败。
                if (mtu >= MIN_MTU) {
                    initializeSession(activeGatt)
                } else {
                    logger.w { "BLE MTU too small: mtu=$mtu status=$status" }
                    failSession("Bluetooth connection to the lamp is too weak")
                }
            }
        }

        override fun onCharacteristicWrite(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            onGattCallback(activeGatt) { completeCommandWrite(status) }
        }

        override fun onCharacteristicChanged(activeGatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
            onGattCallback(activeGatt) {
                @Suppress("DEPRECATION")
                handleNotification(characteristic.value)
            }
        }

        override fun onCharacteristicChanged(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            onGattCallback(activeGatt) { handleNotification(value) }
        }
    }

    /**
     * 已 bond 直接发现服务；未 bond 先配对（Just Works，无 MITM，
     * 系统弹配对确认框），等 BOND_BONDED 广播再发现。调用方须持 lock。
     * 已 bond 但链路未加密时，靠发现服务后先读 state 特征
     * （READ_ENC）显式触发系统用存量 LTK 透明重加密，读成功
     * 才订阅 CCCD，见 onServicesDiscoveredLocked。
     */
    private fun startBondingOrDiscoverLocked(activeGatt: BluetoothGatt) {
        when (runCatching { activeGatt.device.bondState }.getOrDefault(BluetoothDevice.BOND_NONE)) {
            BluetoothDevice.BOND_BONDED -> discoverServicesLocked(activeGatt)

            BluetoothDevice.BOND_BONDING -> awaitingBond = true

            else -> {
                awaitingBond = true
                val started = runCatching { activeGatt.device.createBond() }.getOrDefault(false)
                if (!started) {
                    // createBond 返回 false 也可能是状态刚翻转：
                    // 复查一次再判失败，避免误杀已配对/配对中的会话。
                    when (runCatching { activeGatt.device.bondState }.getOrDefault(BluetoothDevice.BOND_NONE)) {
                        BluetoothDevice.BOND_BONDED -> {
                            awaitingBond = false
                            discoverServicesLocked(activeGatt)
                        }

                        BluetoothDevice.BOND_BONDING -> Unit

                        // 继续等广播

                        else -> failSession("Bluetooth pairing with the lamp failed")
                    }
                }
            }
        }
    }

    private fun discoverServicesLocked(activeGatt: BluetoothGatt) {
        if (discoveryStarted) return
        discoveryStarted = true
        if (!activeGatt.discoverServices()) {
            failSession("The lamp does not expose Bluetooth services")
        }
    }

    /** 调用方须持 lock；重复注册前先注销旧的，防接收器泄漏。 */
    private fun registerBondReceiverLocked() {
        unregisterBondReceiverLocked()
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                if (intent?.action != BluetoothDevice.ACTION_BOND_STATE_CHANGED) return
                val device = bondDeviceFrom(intent) ?: return
                val bondState = intent.getIntExtra(
                    BluetoothDevice.EXTRA_BOND_STATE,
                    BluetoothDevice.BOND_NONE,
                )
                synchronized(lock) {
                    val activeGatt = gatt ?: return@synchronized
                    // 只认当前会话这台灯的配对结果；旧会话/其它设备
                    // 的广播不能推进或误杀本会话。failSession 后
                    // sessionActive 已清，迟到广播同样被挡。
                    if (!sessionActive || !awaitingBond) return@synchronized
                    if (device.address != activeGatt.device.address) return@synchronized
                    when (bondState) {
                        BluetoothDevice.BOND_BONDED -> {
                            awaitingBond = false
                            discoverServicesLocked(activeGatt)
                        }

                        BluetoothDevice.BOND_NONE ->
                            failSession("Bluetooth pairing with the lamp failed")

                        else -> Unit // BOND_BONDING：继续等
                    }
                }
            }
        }
        bondReceiver = receiver
        // ACTION_BOND_STATE_CHANGED 由蓝牙系统组件发出，该组件不在
        // system UID 下，NOT_EXPORTED 会把广播过滤掉导致等不到
        // BOND_BONDED 直到超时，必须 EXPORTED。该广播是受保护广播，
        // 普通应用无法伪造发送；接收侧另有会话/地址双重校验。
        ContextCompat.registerReceiver(
            appContext,
            receiver,
            IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED),
            ContextCompat.RECEIVER_EXPORTED,
        )
    }

    private fun bondDeviceFrom(intent: Intent): BluetoothDevice? =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
        }

    /** 调用方须持 lock。 */
    private fun unregisterBondReceiverLocked() {
        val receiver = bondReceiver ?: return
        bondReceiver = null
        runCatching { appContext.unregisterReceiver(receiver) }
    }

    private fun writeNextDescriptor() {
        val activeGatt = gatt ?: return
        val descriptor = descriptorQueue.pollFirst()
        if (descriptor == null) {
            // requestMtu 被拒就不会有 onMtuChanged 回调：旧写法直接
            // initializeSession，等于在默认 MTU 23 下宣称 ready，
            // 凭据帧超长发送必失败且无明确报错。直接失败收尾。
            if (!activeGatt.requestMtu(REQUESTED_MTU)) {
                failSession("Bluetooth connection to the lamp is too weak")
            }
            return
        }
        val submitted = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            activeGatt.writeDescriptor(
                descriptor,
                BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE,
            ) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            run {
                descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                activeGatt.writeDescriptor(descriptor)
            }
        }
        if (!submitted) {
            failSession("Could not subscribe to lamp status")
        } else {
            writingDescriptor = true
            mainHandler.removeCallbacks(writeTimeoutRunnable)
            mainHandler.postDelayed(writeTimeoutRunnable, WRITE_TIMEOUT_MS)
        }
    }

    private fun initializeSession(activeGatt: BluetoothGatt) {
        if (!sessionActive || ready || gatt !== activeGatt) return
        ready = true
        mainHandler.removeCallbacks(connectionTimeout)
        val deviceName = runCatching { activeGatt.device.name }.getOrNull().orEmpty()
        postListener { it.onLampConnected(deviceName.ifBlank { "LumiIsle" }) }
        enqueueCommand(improvCommandFrame(CMD_GET_DEVICE_INFO))
        enqueueCommand(improvCommandFrame(CMD_GET_CURRENT_STATE))
        requestNetworks()
    }

    private fun completeCommandWrite(status: Int) {
        if (!writingCommand) return
        writingCommand = false
        mainHandler.removeCallbacks(writeTimeoutRunnable)
        if (status != BluetoothGatt.GATT_SUCCESS) {
            postListener { it.onError("Could not send data to the lamp") }
            commandQueue.clear()
            return
        }
        writeNextCommand()
    }

    private fun handleNotification(raw: ByteArray) {
        if (raw.size < MIN_FRAME_SIZE || String(raw, 0, MAGIC_LENGTH, Charsets.US_ASCII) != "IMPROV") return
        if (raw.unsignedAt(VERSION_OFFSET) != PROTOCOL_VERSION) return
        val packetType = raw.unsignedAt(TYPE_OFFSET)
        val payloadLength = raw.unsignedAt(PAYLOAD_LENGTH_OFFSET)
        // Frame: "IMPROV" + version + type + payloadLength + payload +
        // checksum. The checksum covers version..payload and sits at
        // PAYLOAD_OFFSET + payloadLength; summing only to the byte before
        // that and comparing against it (the last payload byte) rejects
        // every notification the lamp sends.
        if (raw.size < MIN_FRAME_SIZE + payloadLength) return
        var checksum = 0
        for (index in VERSION_OFFSET until PAYLOAD_OFFSET + payloadLength) {
            checksum += raw.unsignedAt(index)
        }
        val expectedChecksum = raw.unsignedAt(PAYLOAD_OFFSET + payloadLength)
        if (checksum and BYTE_MASK != expectedChecksum) return
        val payload = raw.copyOfRange(PAYLOAD_OFFSET, PAYLOAD_OFFSET + payloadLength)

        when (packetType) {
            PACKET_CURRENT_STATE -> if (payload.isNotEmpty()) handleState(payload.unsignedAt(0))

            PACKET_RPC_RESULT -> handleRpcResult(payload)

            PACKET_ERROR_STATE -> if (payload.isNotEmpty()) {
                val error = payload.unsignedAt(0)
                if (error != 0) postListener { it.onError("The lamp reported provisioning error $error") }
            }
        }
    }

    private fun handleRpcResult(payload: ByteArray) {
        if (payload.size < 2) return
        val command = payload.unsignedAt(0)
        val dataLength = payload.unsignedAt(1)
        if (payload.size < 2 + dataLength) return
        val data = payload.copyOfRange(2, 2 + dataLength)

        when (command) {
            CMD_GET_WIFI_NETWORKS -> {
                val networks = parseImprovNetworks(data)
                postListener { it.onNetworks(networks, networks.isNotEmpty(), timedOut = false) }
                if (networks.isNotEmpty()) {
                    mainHandler.removeCallbacks(networkRetryRunnable)
                } else {
                    scheduleNetworkRetry()
                }
            }

            CMD_GET_CURRENT_STATE -> if (data.isNotEmpty()) {
                handleState(data.unsignedAt(0))
            }

            CMD_GET_IP -> {
                if (data.size < IPV4_BYTES) return
                val ip = (0 until IPV4_BYTES).joinToString(".") { data.unsignedAt(it).toString() }
                if (ip != "0.0.0.0") {
                    mainHandler.removeCallbacks(pollRunnable)
                    postListener { it.onLampAddress(ip) }
                }
            }
        }
    }

    private fun handleState(state: Int) {
        lastState = state
        postListener { it.onProvisioningState(state) }
        if (state == STATE_PROVISIONED) enqueueCommand(improvCommandFrame(CMD_GET_IP))
    }

    private fun failSession(message: String) {
        if (!sessionActive) return
        // 立即标记会话结束，防重复回调重复报错；清理投递到主线程，
        // 且只清理失败的这条连接——期间若已重连不能误杀新会话。
        sessionActive = false
        ready = false
        val failedGatt = gatt
        val failedGeneration = generation
        val target = listener
        mainHandler.post {
            synchronized(lock) {
                if (failedGeneration != generation) return@synchronized
                target?.onError(message)
                if (gatt === failedGatt) disconnectLocked()
            }
        }
    }

    companion object {
        private const val PACKET_CURRENT_STATE = 0x01
        private const val PACKET_ERROR_STATE = 0x02
        private const val PACKET_RPC_RESULT = 0x04

        private const val CMD_WIFI_SETTINGS = 0x01
        private const val CMD_GET_CURRENT_STATE = 0x03
        private const val CMD_GET_DEVICE_INFO = 0x04
        private const val CMD_GET_WIFI_NETWORKS = 0x05
        private const val CMD_GET_IP = 0x50

        private const val NOTIFY_CHARACTERISTIC_COUNT = 3
        private const val IPV4_BYTES = 4

        /** 802.11 SSID 上限 32 字节、WPA 口令上限 64 字节（协议长度字段为字节数）。 */
        private const val MAX_SSID_BYTES = 32
        private const val MAX_PASSWORD_BYTES = 64

        private const val STATE_PROVISIONING = 0x03
        private const val STATE_PROVISIONED = 0x04

        // Lamp-side Wi-Fi scans under AP+BLE coexistence can take
        // tens of seconds; 40 retries at 1.5 s give a 60 s window
        // before the UI reports a timeout instead of spinning.
        private const val MAX_NETWORK_RETRIES = 40

        private const val REQUESTED_MTU = 247

        /** 凭据帧最大 110 字节（ATT 载荷 mtu-3），留余量取 120。 */
        private const val MIN_MTU = 120
        private const val MAX_QUEUED_COMMANDS = 16
        private const val WRITE_TIMEOUT_MS = 5_000L

        /** 幂等查询命令：队列中已有同命令时不重复入队。 */
        private val COALESCABLE_COMMANDS = setOf(
            CMD_GET_CURRENT_STATE,
            CMD_GET_DEVICE_INFO,
            CMD_GET_WIFI_NETWORKS,
            CMD_GET_IP,
        )

        private const val SCAN_TIMEOUT_MS = 12_000L

        // 60 s：未 bond 时系统配对确认框等用户点按，15 s 会在
        // 用户确认前就把会话超时杀掉；ready 后即摘除，不影响
        // 已 bond 设备的正常连接速度。
        private const val CONNECTION_TIMEOUT_MS = 60_000L
        private const val PROVISION_TIMEOUT_MS = 45_000L
        private const val POLL_INTERVAL_MS = 1_500L
        private const val NETWORK_RETRY_MS = 1_500L

        val IMPROV_SERVICE_UUID: UUID = UUID.fromString("00467768-6228-2272-4663-277478268000")
        private val IMPROV_STATE_UUID: UUID = UUID.fromString("00467768-6228-2272-4663-277478268001")
        private val IMPROV_ERROR_UUID: UUID = UUID.fromString("00467768-6228-2272-4663-277478268002")
        private val IMPROV_RPC_COMMAND_UUID: UUID = UUID.fromString("00467768-6228-2272-4663-277478268003")
        private val IMPROV_RPC_RESULT_UUID: UUID = UUID.fromString("00467768-6228-2272-4663-277478268004")
        private val CLIENT_CONFIG_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

        fun isSupported(context: Context): Boolean =
            context.packageManager.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE) &&
                runCatching {
                    (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager)
                        .adapter != null
                }.getOrDefault(false)

        fun requiredPermissions(context: Context): Array<String> {
            if (!isSupported(context)) return emptyArray()
            val permissions = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
            } else {
                listOf(Manifest.permission.ACCESS_FINE_LOCATION)
            }
            return permissions.filter {
                ContextCompat.checkSelfPermission(context, it) != PackageManager.PERMISSION_GRANTED
            }.toTypedArray()
        }

        fun hasPermissions(context: Context): Boolean = requiredPermissions(context).isEmpty()

        fun isEnabled(context: Context): Boolean = runCatching {
            (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager)
                .adapter?.isEnabled == true
        }.getOrDefault(false)
    }
}

// ---- Improv 帧编解码（纯逻辑，无连接状态） ----

/** 协议字节按无符号读（Kotlin Byte 有符号，& 0xFF 还原 0-255）。 */
private fun ByteArray.unsignedAt(index: Int): Int = this[index].toInt() and BYTE_MASK

private fun parseImprovNetworks(data: ByteArray): List<ProvisioningWifiNetwork> {
    val result = mutableListOf<ProvisioningWifiNetwork>()
    var offset = 0
    while (offset < data.size) {
        val ssidLength = data.unsignedAt(offset)
        offset++
        if (offset + ssidLength + 2 > data.size) break
        val ssid = String(data, offset, ssidLength, Charsets.UTF_8)
        offset += ssidLength
        val rssi = data[offset].toInt()
        val auth = data.unsignedAt(offset + 1)
        offset += 2
        if (ssid.isNotBlank()) {
            result += ProvisioningWifiNetwork(
                ssid = ssid,
                rssi = rssi,
                secure = auth != AUTH_OPEN,
            )
        }
    }
    return result.sortedByDescending { it.rssi }
}

private fun improvCommandFrame(command: Int, data: ByteArray = byteArrayOf()): ByteArray {
    // payload = command + dataLength + data；整帧再加 magic/version/type/length/checksum
    val packetPayloadLength = 2 + data.size
    val packet = ByteArray(FRAME_OVERHEAD + packetPayloadLength)
    "IMPROV".toByteArray(Charsets.US_ASCII).copyInto(packet, 0)
    packet[VERSION_OFFSET] = PROTOCOL_VERSION.toByte()
    packet[TYPE_OFFSET] = PACKET_RPC_COMMAND.toByte()
    packet[PAYLOAD_LENGTH_OFFSET] = packetPayloadLength.toByte()
    packet[COMMAND_ID_OFFSET] = command.toByte()
    packet[DATA_LENGTH_OFFSET] = data.size.toByte()
    data.copyInto(packet, COMMAND_DATA_OFFSET)
    var checksum = 0
    for (index in VERSION_OFFSET until packet.lastIndex) checksum += packet.unsignedAt(index)
    packet[packet.lastIndex] = checksum.toByte()
    return packet
}
