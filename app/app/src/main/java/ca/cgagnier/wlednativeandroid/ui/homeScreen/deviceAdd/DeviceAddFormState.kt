package ca.cgagnier.wlednativeandroid.ui.homeScreen.deviceAdd

import androidx.annotation.StringRes
import ca.cgagnier.wlednativeandroid.model.Device
import ca.cgagnier.wlednativeandroid.service.provisioning.BleProvisioningDevice
import ca.cgagnier.wlednativeandroid.service.provisioning.ProvisioningWifiNetwork

data class DeviceAddState(
    val address: String = "",
    val ssid: String = "",
    val password: String = "",
    val step: DeviceAddStep = DeviceAddStep.BluetoothScan,
    val lamps: List<BleProvisioningDevice> = emptyList(),
    val networks: List<ProvisioningWifiNetwork> = emptyList(),
    val bleScanning: Boolean = true,
    val bluetoothOff: Boolean = false,
    val wifiScanning: Boolean = true,
    @param:StringRes val errorRes: Int? = null,
    val addAttempt: Int = 0,
    val addMaxAttempts: Int = 0,
    /** 扫码失败次数：变化时重建取景组件，允许对着正确的码重扫。 */
    val qrScanAttempt: Int = 0,
)

sealed class DeviceAddStep {
    data object BluetoothScan : DeviceAddStep()
    data class WifiSetup(val lampName: String) : DeviceAddStep()
    data class Provisioning(val phase: ProvisioningPhase) : DeviceAddStep()
    data class ManualForm(@param:StringRes val addressError: Int? = null) : DeviceAddStep()
    data object QrScan : DeviceAddStep()
    data object Adding : DeviceAddStep()
    data class Success(val device: Device) : DeviceAddStep()
}

enum class ProvisioningPhase {
    ConnectingLamp,
    WaitingForWifi,
    FindingAddress,
    AddingDevice,
}
