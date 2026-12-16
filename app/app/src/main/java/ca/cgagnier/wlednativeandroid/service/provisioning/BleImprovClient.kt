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
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.ArrayDeque
import java.util.UUID

private const val TAG = "BleImprovClient"
private val logger = Logger.withTag(TAG)

data class BleProvisioningDevice(
    val address: String,
    val name: String,
    val rssi: Int,
)

data class ProvisioningWifiNetwork(
    val ssid: String,
    val rssi: Int,
    val secure: Boolean,
)

/**
 * Native Android Improv Wi-Fi client used by the "Add device" flow.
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

    private var listener: Listener? = null
    private var scanning = false
    private var sessionActive = false
    private var gatt: BluetoothGatt? = null
    private var commandCharacteristic: BluetoothGattCharacteristic? = null
    private var writingCommand = false
    private var ready = false

    private val commandQueue = ArrayDeque<ByteArray>()
    private val descriptorQueue = ArrayDeque<BluetoothGattDescriptor>()

    private var networkRetries = 0
    private var provisioningStartedAt = 0L
    private var lastState = 0

    fun startScan() {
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
        _scanResults.value = emptyList()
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
            listener?.onError("Bluetooth scan could not start")
            return
        }
        scanning = true
        mainHandler.postDelayed(scanTimeout, SCAN_TIMEOUT_MS)
    }

    fun stopScan() {
        if (!scanning) return
        scanning = false
        mainHandler.removeCallbacks(scanTimeout)
        runCatching { bluetoothManager?.adapter?.bluetoothLeScanner?.stopScan(scanCallback) }
    }

    fun connect(address: String, listener: Listener) {
        if (!hasPermissions(appContext)) {
            listener.onError("Bluetooth permission is missing")
            return
        }
        disconnect()
        this.listener = listener
        sessionActive = true
        stopScan()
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
        mainHandler.postDelayed(connectionTimeout, CONNECTION_TIMEOUT_MS)
    }

    fun requestNetworks() {
        networkRetries = 0
        enqueueCommand(commandFrame(CMD_GET_WIFI_NETWORKS))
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
    fun isReady(): Boolean = sessionActive && ready && gatt != null

    fun sendCredentials(ssid: String, password: String) {
        if (ssid.isBlank() || ssid.length > 32 || password.length > 64) {
            listener?.onError("The Wi-Fi name or password is invalid")
            return
        }
        if (!isReady()) {
            // Queueing here would wait forever for a session that has
            // already ended (field log: manual submit after a BLE
            // disconnect produced no lamp-side log at all).
            listener?.onError("Bluetooth connection to the lamp was lost")
            return
        }
        val ssidBytes = ssid.toByteArray(Charsets.UTF_8)
        val passwordBytes = password.toByteArray(Charsets.UTF_8)
        val data = byteArrayOf(
            ssidBytes.size.toByte(),
            *ssidBytes,
            passwordBytes.size.toByte(),
            *passwordBytes,
        )
        provisioningStartedAt = System.currentTimeMillis()
        lastState = STATE_PROVISIONING
        enqueueCommand(commandFrame(CMD_WIFI_SETTINGS, data))
        mainHandler.postDelayed(pollRunnable, POLL_INTERVAL_MS)
    }

    fun disconnect() {
        mainHandler.removeCallbacks(connectionTimeout)
        mainHandler.removeCallbacks(scanTimeout)
        mainHandler.removeCallbacks(pollRunnable)
        mainHandler.removeCallbacks(networkRetryRunnable)
        sessionActive = false
        ready = false
        writingCommand = false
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

    fun clearListener() {
        listener = null
    }

    private fun enqueueCommand(command: ByteArray) {
        if (!ready) {
            commandQueue.addLast(command)
            return
        }
        commandQueue.addLast(command)
        writeNextCommand()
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
            listener?.onError("Could not send data to the lamp")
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
            scanning = false
            logger.w { "BLE scan failed: $errorCode" }
            listener?.onError("Bluetooth scan failed ($errorCode)")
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
        val current = _scanResults.value
        _scanResults.value = (current.filterNot { it.address == item.address } + item)
            .sortedByDescending { it.rssi }
    }

    private val scanTimeout = Runnable {
        if (scanning) {
            scanning = false
            runCatching { bluetoothManager?.adapter?.bluetoothLeScanner?.stopScan(scanCallback) }
        }
    }

    private val connectionTimeout = Runnable {
        if (sessionActive && !ready) {
            listener?.onError("The lamp did not respond over Bluetooth")
            disconnect()
        }
    }

    private val pollRunnable: Runnable = Runnable {
        if (!sessionActive) return@Runnable
        if (System.currentTimeMillis() - provisioningStartedAt > PROVISION_TIMEOUT_MS) {
            listener?.onError("The lamp could not join this Wi-Fi")
            mainHandler.removeCallbacks(pollRunnable)
            return@Runnable
        }
        enqueueCommand(commandFrame(CMD_GET_CURRENT_STATE))
        if (lastState == STATE_PROVISIONED) enqueueCommand(commandFrame(CMD_GET_IP))
        mainHandler.postDelayed(pollRunnable, POLL_INTERVAL_MS)
    }

    private val networkRetryRunnable: Runnable = Runnable {
        if (!sessionActive) return@Runnable
        if (networkRetries < MAX_NETWORK_RETRIES) {
            networkRetries++
            enqueueCommand(commandFrame(CMD_GET_WIFI_NETWORKS))
            scheduleNetworkRetry()
        } else {
            listener?.onNetworks(emptyList(), scanComplete = true, timedOut = true)
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(activeGatt: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                mainHandler.removeCallbacks(connectionTimeout)
                if (!activeGatt.discoverServices()) {
                    failSession("The lamp does not expose Bluetooth services")
                }
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED && sessionActive) {
                failSession("The Bluetooth connection to the lamp was interrupted")
            }
        }

        override fun onServicesDiscovered(activeGatt: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failSession("Bluetooth service discovery failed")
                return
            }
            val service = activeGatt.getService(IMPROV_SERVICE_UUID) ?: run {
                failSession("This lamp does not support the LumiIsle provisioning service")
                return
            }
            val state = service.getCharacteristic(IMPROV_STATE_UUID)
            val error = service.getCharacteristic(IMPROV_ERROR_UUID)
            val command = service.getCharacteristic(IMPROV_RPC_COMMAND_UUID)
            val result = service.getCharacteristic(IMPROV_RPC_RESULT_UUID)
            if (state == null || error == null || command == null || result == null) {
                failSession("The lamp provisioning service is incomplete")
                return
            }
            commandCharacteristic = command
            for (characteristic in listOf(state, error, result)) {
                activeGatt.setCharacteristicNotification(characteristic, true)
                val descriptor = characteristic.getDescriptor(CLIENT_CONFIG_UUID)
                if (descriptor != null) descriptorQueue.addLast(descriptor)
            }
            writeNextDescriptor()
        }

        override fun onDescriptorWrite(
            activeGatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int,
        ) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failSession("Could not subscribe to lamp status")
                return
            }
            writeNextDescriptor()
        }

        override fun onMtuChanged(activeGatt: BluetoothGatt, mtu: Int, status: Int) {
            initializeSession(activeGatt)
        }

        override fun onCharacteristicWrite(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            completeCommandWrite(status)
        }

        override fun onCharacteristicChanged(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
        ) {
            @Suppress("DEPRECATION")
            handleNotification(characteristic.value)
        }

        override fun onCharacteristicChanged(
            activeGatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            handleNotification(value)
        }
    }

    private fun writeNextDescriptor() {
        val activeGatt = gatt ?: return
        val descriptor = descriptorQueue.pollFirst()
        if (descriptor == null) {
            if (!activeGatt.requestMtu(247)) initializeSession(activeGatt)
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
        if (!submitted) failSession("Could not subscribe to lamp status")
    }

    private fun initializeSession(activeGatt: BluetoothGatt) {
        if (!sessionActive || ready) return
        ready = true
        mainHandler.removeCallbacks(connectionTimeout)
        val deviceName = runCatching { activeGatt.device.name }.getOrNull().orEmpty()
        listener?.onLampConnected(deviceName.ifBlank { "LumiIsle" })
        enqueueCommand(commandFrame(CMD_GET_DEVICE_INFO))
        enqueueCommand(commandFrame(CMD_GET_CURRENT_STATE))
        requestNetworks()
    }

    private fun completeCommandWrite(status: Int) {
        if (!writingCommand) return
        writingCommand = false
        if (status != BluetoothGatt.GATT_SUCCESS) {
            listener?.onError("Could not send data to the lamp")
            commandQueue.clear()
            return
        }
        writeNextCommand()
    }

    private fun handleNotification(raw: ByteArray) {
        if (raw.size < 10 || String(raw, 0, 6, Charsets.US_ASCII) != "IMPROV") return
        if (raw[6].toInt() and 0xFF != 1) return
        val packetType = raw[7].toInt() and 0xFF
        val payloadLength = raw[8].toInt() and 0xFF
        // Frame: "IMPROV" + version + type + payloadLength + payload +
        // checksum. The checksum covers version..payload and sits at
        // 9 + payloadLength; summing only to 8 + payloadLength and
        // comparing against that byte (the last payload byte) rejects
        // every notification the lamp sends.
        if (raw.size < 10 + payloadLength) return
        var checksum = 0
        for (index in 6 until 9 + payloadLength) checksum += raw[index].toInt() and 0xFF
        if ((checksum and 0xFF) != (raw[9 + payloadLength].toInt() and 0xFF)) return
        val payload = raw.copyOfRange(9, 9 + payloadLength)

        when (packetType) {
            PACKET_CURRENT_STATE -> if (payload.isNotEmpty()) handleState(payload[0].toInt() and 0xFF)
            PACKET_RPC_RESULT -> handleRpcResult(payload)
            PACKET_ERROR_STATE -> if (payload.isNotEmpty()) {
                val error = payload[0].toInt() and 0xFF
                if (error != 0) listener?.onError("The lamp reported provisioning error $error")
            }
        }
    }

    private fun handleRpcResult(payload: ByteArray) {
        if (payload.size < 2) return
        val command = payload[0].toInt() and 0xFF
        val dataLength = payload[1].toInt() and 0xFF
        if (payload.size < 2 + dataLength) return
        val data = payload.copyOfRange(2, 2 + dataLength)

        when (command) {
            CMD_GET_WIFI_NETWORKS -> {
                val networks = parseNetworks(data)
                listener?.onNetworks(networks, networks.isNotEmpty(), timedOut = false)
                if (networks.isNotEmpty()) {
                    mainHandler.removeCallbacks(networkRetryRunnable)
                } else {
                    scheduleNetworkRetry()
                }
            }
            CMD_GET_CURRENT_STATE -> if (data.isNotEmpty()) {
                handleState(data[0].toInt() and 0xFF)
            }
            CMD_GET_IP -> {
                if (data.size < 4) return
                val ip = "${data[0].toInt() and 0xFF}.${data[1].toInt() and 0xFF}." +
                    "${data[2].toInt() and 0xFF}.${data[3].toInt() and 0xFF}"
                if (ip != "0.0.0.0") {
                    mainHandler.removeCallbacks(pollRunnable)
                    listener?.onLampAddress(ip)
                }
            }
        }
    }

    private fun handleState(state: Int) {
        lastState = state
        listener?.onProvisioningState(state)
        if (state == STATE_PROVISIONED) enqueueCommand(commandFrame(CMD_GET_IP))
    }

    private fun parseNetworks(data: ByteArray): List<ProvisioningWifiNetwork> {
        val result = mutableListOf<ProvisioningWifiNetwork>()
        var offset = 0
        while (offset < data.size) {
            val ssidLength = data[offset].toInt() and 0xFF
            offset++
            if (offset + ssidLength + 2 > data.size) break
            val ssid = String(data, offset, ssidLength, Charsets.UTF_8)
            offset += ssidLength
            val rssi = data[offset].toInt()
            val auth = data[offset + 1].toInt() and 0xFF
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

    private fun failSession(message: String) {
        if (!sessionActive) return
        mainHandler.post {
            listener?.onError(message)
            disconnect()
        }
    }

    private fun commandFrame(command: Int, data: ByteArray = byteArrayOf()): ByteArray {
        val packetPayloadLength = 2 + data.size
        val packet = ByteArray(6 + 4 + packetPayloadLength)
        "IMPROV".toByteArray(Charsets.US_ASCII).copyInto(packet, 0)
        packet[6] = PROTOCOL_VERSION.toByte()
        packet[7] = PACKET_RPC_COMMAND.toByte()
        packet[8] = packetPayloadLength.toByte()
        packet[9] = command.toByte()
        packet[10] = data.size.toByte()
        data.copyInto(packet, 11)
        var checksum = 0
        for (index in 6 until packet.lastIndex) checksum += packet[index].toInt() and 0xFF
        packet[packet.lastIndex] = checksum.toByte()
        return packet
    }

    companion object {
        private const val PROTOCOL_VERSION = 1
        private const val PACKET_CURRENT_STATE = 0x01
        private const val PACKET_ERROR_STATE = 0x02
        private const val PACKET_RPC_COMMAND = 0x03
        private const val PACKET_RPC_RESULT = 0x04

        private const val CMD_WIFI_SETTINGS = 0x01
        private const val CMD_GET_CURRENT_STATE = 0x03
        private const val CMD_GET_DEVICE_INFO = 0x04
        private const val CMD_GET_WIFI_NETWORKS = 0x05
        private const val CMD_GET_IP = 0x50

        private const val STATE_PROVISIONING = 0x03
        private const val STATE_PROVISIONED = 0x04
        private const val AUTH_OPEN = 0x01
        // Lamp-side Wi-Fi scans under AP+BLE coexistence can take
        // tens of seconds; 40 retries at 1.5 s give a 60 s window
        // before the UI reports a timeout instead of spinning.
        private const val MAX_NETWORK_RETRIES = 40

        private const val SCAN_TIMEOUT_MS = 12_000L
        private const val CONNECTION_TIMEOUT_MS = 15_000L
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
