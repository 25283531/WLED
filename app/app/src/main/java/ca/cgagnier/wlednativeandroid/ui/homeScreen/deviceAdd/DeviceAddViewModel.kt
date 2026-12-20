package ca.cgagnier.wlednativeandroid.ui.homeScreen.deviceAdd

import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.domain.AddressValidationError
import ca.cgagnier.wlednativeandroid.domain.AddressValidationResult
import ca.cgagnier.wlednativeandroid.domain.AddressValidator
import ca.cgagnier.wlednativeandroid.domain.DeviceSharePayloadCodec
import ca.cgagnier.wlednativeandroid.service.DeviceFirstContactException
import ca.cgagnier.wlednativeandroid.service.DeviceFirstContactService
import ca.cgagnier.wlednativeandroid.service.provisioning.BleImprovClient
import ca.cgagnier.wlednativeandroid.service.provisioning.BleProvisioningDevice
import ca.cgagnier.wlednativeandroid.service.provisioning.ProvisioningWifiNetwork
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

private const val TAG = "DeviceAddViewModel"
private const val BLE_SCAN_UI_TIMEOUT_MS = 12_000L

// After BLE provisioning the lamp joins the home Wi-Fi and its hotspot
// disappears, but the phone may still be switching back to the home
// network, so the first HTTP contact often fails even though the lamp
// is fine. Retry for about a minute instead of giving up on one shot.
// Manual address entry gets a shorter window for transient hiccups.
private const val PROVISIONING_CONTACT_ATTEMPTS = 20
private const val MANUAL_CONTACT_ATTEMPTS = 3
private const val CONTACT_RETRY_DELAY_MS = 2_000L

/** Wi-Fi 名称（SSID）的协议长度上限。 */
private const val SSID_MAX_LENGTH = 32

/** Wi-Fi 密码（WPA 口令）的协议长度上限。 */
private const val WIFI_PASSWORD_MAX_LENGTH = 64

/** Improv 配网状态：正在连接 Wi-Fi（与固件 Improv 协议状态码一致）。 */
private const val IMPROV_STATE_PROVISIONING = 0x03

/** Improv 配网状态：已连上 Wi-Fi、等待取 IP（与固件 Improv 协议状态码一致）。 */
private const val IMPROV_STATE_PROVISIONED = 0x04

class DeviceAddViewModel(
    private val addressValidator: AddressValidator,
    private val deviceFirstContactService: DeviceFirstContactService,
    private val bleClient: BleImprovClient,
) : ViewModel(),
    BleImprovClient.Listener {

    var state by mutableStateOf(DeviceAddState())
        private set

    private var findDeviceJob: Job? = null
    private var scanUiJob: Job? = null
    private var activeLampAddress: String? = null
    private var usingManualAddress = false
    private var expectedMacAddress: String? = null
    private var provisionAfterReconnect = false

    init {
        viewModelScope.launch {
            bleClient.scanResults.collect { lamps ->
                state = state.copy(lamps = lamps)
            }
        }
    }

    fun startBluetoothScan() {
        if (state.step is DeviceAddStep.Success) return
        activeLampAddress = null
        bleClient.stopScan()
        bleClient.disconnect()
        state = state.copy(
            step = DeviceAddStep.BluetoothScan,
            bleScanning = true,
            bluetoothOff = false,
            wifiScanning = true,
            errorRes = null,
        )
        bleClient.startScan()
        scanUiJob?.cancel()
        scanUiJob = viewModelScope.launch {
            delay(BLE_SCAN_UI_TIMEOUT_MS)
            if (state.step is DeviceAddStep.BluetoothScan) {
                state = state.copy(bleScanning = false)
            }
        }
    }

    fun onBluetoothPermissionDenied() {
        state = state.copy(
            step = DeviceAddStep.BluetoothScan,
            bleScanning = false,
            errorRes = R.string.ble_permission_denied,
        )
    }

    fun onBluetoothOff() {
        scanUiJob?.cancel()
        state = state.copy(
            step = DeviceAddStep.BluetoothScan,
            bleScanning = false,
            bluetoothOff = true,
            errorRes = R.string.ble_turned_off,
        )
    }

    fun onBluetoothUnavailable() {
        state = state.copy(
            step = DeviceAddStep.BluetoothScan,
            bleScanning = false,
            errorRes = R.string.ble_unavailable,
        )
    }

    fun connectToLamp(lamp: BleProvisioningDevice) {
        activeLampAddress = lamp.address
        state = state.copy(
            step = DeviceAddStep.WifiSetup(lamp.name),
            ssid = "",
            password = "",
            networks = emptyList(),
            wifiScanning = true,
            errorRes = null,
        )
        bleClient.connect(lamp.address, this)
    }

    fun setSsid(ssid: String) {
        if (state.step is DeviceAddStep.WifiSetup) state = state.copy(ssid = ssid.take(SSID_MAX_LENGTH))
    }

    fun setPassword(password: String) {
        if (state.step is DeviceAddStep.WifiSetup) {
            state =
                state.copy(password = password.take(WIFI_PASSWORD_MAX_LENGTH))
        }
    }

    fun chooseNetwork(network: ProvisioningWifiNetwork) {
        if (state.step is DeviceAddStep.WifiSetup) {
            state = state.copy(ssid = network.ssid, password = if (network.secure) "" else state.password)
        }
    }

    fun rescanWifiNetworks() {
        if (state.step !is DeviceAddStep.WifiSetup) return
        state = state.copy(wifiScanning = true, errorRes = null)
        bleClient.requestNetworks()
    }

    fun provision() {
        if (state.step !is DeviceAddStep.WifiSetup) return
        if (state.ssid.isBlank()) {
            state = state.copy(errorRes = R.string.ble_wifi_name_required)
            return
        }
        // Manual entry is independent of the network list, but it does
        // need a live BLE session. If the lamp disconnected while the
        // user was typing, reconnect first and submit once ready
        // instead of silently queueing credentials into a dead session.
        val address = activeLampAddress
        if (!bleClient.isReady() && address != null) {
            provisionAfterReconnect = true
            state = state.copy(errorRes = R.string.ble_lamp_disconnected_reconnecting)
            bleClient.connect(address, this)
            return
        }
        state = state.copy(
            step = DeviceAddStep.Provisioning(ProvisioningPhase.WaitingForWifi),
            errorRes = null,
        )
        bleClient.sendCredentials(state.ssid.trim(), state.password)
    }

    fun showManualForm() {
        usingManualAddress = true
        expectedMacAddress = null
        bleClient.stopScan()
        bleClient.disconnect()
        state = state.copy(step = DeviceAddStep.ManualForm(), bleScanning = false, errorRes = null)
    }

    fun showQrScan() {
        bleClient.stopScan()
        bleClient.disconnect()
        state = state.copy(step = DeviceAddStep.QrScan, bleScanning = false, errorRes = null)
    }

    fun onCameraPermissionDenied() {
        state = state.copy(errorRes = R.string.qr_camera_permission_denied)
    }

    /**
     * 扫码结果：先严格解析（格式/私网地址/MAC），再走与手动 IP 相同的
     * 首次联系流程，但要求应答的灯 MAC 与码里一致——IP 可能已被 DHCP
     * 分给另一台灯，宁可失败也不能加错。解析失败停留在扫码页可重扫。
     */
    fun onQrScanned(raw: String) {
        if (state.step !is DeviceAddStep.QrScan) return
        val payload = DeviceSharePayloadCodec.parse(raw)
        if (payload == null) {
            state = state.copy(errorRes = R.string.qr_invalid, qrScanAttempt = state.qrScanAttempt + 1)
            return
        }
        usingManualAddress = true
        expectedMacAddress = payload.macAddress
        state = state.copy(address = payload.address, errorRes = null)
        findDeviceJob = viewModelScope.launch(Dispatchers.IO) {
            findDevice(payload.address)
        }
    }

    fun setAddress(address: String) {
        if (state.step is DeviceAddStep.ManualForm) state = state.copy(address = address)
    }

    fun submitManualAddress() {
        usingManualAddress = true
        expectedMacAddress = null
        findDeviceJob = viewModelScope.launch(Dispatchers.IO) {
            when (val validationResult = addressValidator.validate(state.address)) {
                is AddressValidationResult.Invalid -> {
                    val errorResId = when (validationResult.error) {
                        AddressValidationError.EMPTY -> R.string.please_enter_value
                        AddressValidationError.INVALID -> R.string.please_enter_valid_value
                    }
                    state = state.copy(step = DeviceAddStep.ManualForm(addressError = errorResId))
                }

                is AddressValidationResult.Valid -> findDevice(validationResult.sanitizedAddress)
            }
        }
    }

    override fun onLampConnected(deviceName: String) {
        val step = state.step
        if (step is DeviceAddStep.WifiSetup && deviceName.isNotBlank()) {
            state = state.copy(step = step.copy(lampName = deviceName))
        }
        if (provisionAfterReconnect) {
            provisionAfterReconnect = false
            provision()
        }
    }

    override fun onNetworks(networks: List<ProvisioningWifiNetwork>, scanComplete: Boolean, timedOut: Boolean) {
        state = state.copy(
            networks = networks,
            wifiScanning = !scanComplete,
            errorRes = when {
                timedOut -> R.string.ble_wifi_scan_timeout
                scanComplete && networks.isEmpty() -> R.string.ble_wifi_not_found
                else -> null
            },
        )
    }

    override fun onProvisioningState(state: Int) {
        when (state) {
            IMPROV_STATE_PROVISIONING -> this.state = this.state.copy(
                step = DeviceAddStep.Provisioning(ProvisioningPhase.WaitingForWifi),
                errorRes = null,
            )

            IMPROV_STATE_PROVISIONED -> this.state = this.state.copy(
                step = DeviceAddStep.Provisioning(ProvisioningPhase.FindingAddress),
            )
        }
    }

    override fun onLampAddress(ipAddress: String) {
        if (findDeviceJob?.isActive == true) return
        usingManualAddress = false
        bleClient.disconnect()
        state = state.copy(step = DeviceAddStep.Provisioning(ProvisioningPhase.AddingDevice))
        findDeviceJob = viewModelScope.launch(Dispatchers.IO) {
            findDevice(ipAddress)
        }
    }

    override fun onError(message: String) {
        Log.w(TAG, "BLE provisioning error: $message")
        if (message == "Bluetooth is turned off") {
            onBluetoothOff()
            return
        }
        if (message == "Bluetooth permission is missing") {
            onBluetoothPermissionDenied()
            return
        }
        val address = activeLampAddress
        state = state.copy(
            step = if (address != null) {
                DeviceAddStep.WifiSetup(state.step.lampNameOr("LumiIsle"))
            } else {
                DeviceAddStep.BluetoothScan
            },
            bleScanning = address == null && state.lamps.isEmpty(),
            wifiScanning = false,
            errorRes = if (message == "Bluetooth scan could not start") {
                R.string.ble_scan_failed
            } else if (message == "Bluetooth connection to the lamp was lost") {
                R.string.ble_lamp_disconnected_reconnecting
            } else {
                R.string.ble_provisioning_failed
            },
        )
    }

    private suspend fun findDevice(sanitizedAddress: String) {
        if (state.step !is DeviceAddStep.Success) {
            state = state.copy(
                step = if (state.step is DeviceAddStep.ManualForm || state.step is DeviceAddStep.QrScan) {
                    DeviceAddStep.Adding
                } else {
                    DeviceAddStep.Provisioning(ProvisioningPhase.AddingDevice)
                },
            )
        }
        val maxAttempts = if (usingManualAddress) MANUAL_CONTACT_ATTEMPTS else PROVISIONING_CONTACT_ATTEMPTS
        var lastError: Exception? = null
        for (attempt in 1..maxAttempts) {
            state = state.copy(addAttempt = attempt, addMaxAttempts = maxAttempts)
            try {
                val expectedMac = expectedMacAddress
                val newDevice = if (expectedMac != null) {
                    deviceFirstContactService.fetchAndUpsertDeviceExpectingMac(sanitizedAddress, expectedMac)
                } else {
                    deviceFirstContactService.fetchAndUpsertDevice(sanitizedAddress)
                }
                if (!currentCoroutineContext().isActive) return
                state = state.copy(step = DeviceAddStep.Success(newDevice), errorRes = null)
                return
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                lastError = e
                Log.w(TAG, "First contact attempt $attempt/$maxAttempts failed", e)
                // MAC 不符是确定性失败（IP 已分给别的灯），重试没有意义
                if (e is DeviceFirstContactException.MacMismatch) break
                if (attempt < maxAttempts) delay(CONTACT_RETRY_DELAY_MS)
            }
        }
        run {
            val e = lastError
            Log.w(TAG, "Error during first contact", e)
            if (!currentCoroutineContext().isActive) return
            val errorRes = addDeviceErrorRes(e)
            state = state.copy(
                step = if (usingManualAddress) {
                    DeviceAddStep.ManualForm(addressError = errorRes)
                } else {
                    DeviceAddStep.WifiSetup(state.step.lampNameOr("LumiIsle"))
                },
                errorRes = errorRes,
                addAttempt = 0,
                addMaxAttempts = 0,
            )
        }
    }

    /** Manual add must always have an exit: cancel the in-flight contact
     * attempts and return to the form instead of spinning indefinitely. */
    fun cancelAdding() {
        expectedMacAddress = null
        findDeviceJob?.cancel()
        findDeviceJob = null
        state = state.copy(
            step = DeviceAddStep.ManualForm(),
            errorRes = null,
            addAttempt = 0,
            addMaxAttempts = 0,
        )
    }

    private fun addDeviceErrorRes(e: Exception?): Int = when (e) {
        is DeviceFirstContactException.HttpError -> R.string.add_device_error_http

        is DeviceFirstContactException.MissingMacAddress -> R.string.add_device_error_no_mac

        is DeviceFirstContactException.MacMismatch -> R.string.qr_mac_mismatch

        is DeviceFirstContactException.RequestFailed -> {
            val msg = (e.cause?.message ?: e.message ?: "").lowercase()
            when {
                "timeout" in msg || "timed out" in msg -> R.string.add_device_error_timeout

                "refused" in msg || "unreachable" in msg || "failed to connect" in msg ->
                    R.string.add_device_error_unreachable

                else -> R.string.add_device_error
            }
        }

        else -> R.string.add_device_error
    }

    fun clear() {
        findDeviceJob?.cancel()
        scanUiJob?.cancel()
        bleClient.stopScan()
        bleClient.disconnect()
        bleClient.clearListener()
        activeLampAddress = null
        usingManualAddress = false
        expectedMacAddress = null
        provisionAfterReconnect = false
        state = DeviceAddState()
    }

    override fun onCleared() {
        clear()
        super.onCleared()
    }

    private fun DeviceAddStep.lampNameOr(fallback: String): String = when (this) {
        is DeviceAddStep.WifiSetup -> lampName
        else -> fallback
    }
}
