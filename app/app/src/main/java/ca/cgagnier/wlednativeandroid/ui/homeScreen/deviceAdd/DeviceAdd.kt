package ca.cgagnier.wlednativeandroid.ui.homeScreen.deviceAdd

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.content.Intent
import android.content.pm.PackageManager
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.key
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.core.content.ContextCompat
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.service.provisioning.BleImprovClient
import ca.cgagnier.wlednativeandroid.service.provisioning.BleProvisioningDevice
import ca.cgagnier.wlednativeandroid.service.provisioning.ProvisioningWifiNetwork
import ca.cgagnier.wlednativeandroid.ui.components.deviceName
import org.koin.androidx.compose.koinViewModel

/** Wi-Fi 列表最多展示的附近网络数，超出部分靠手动输入。 */
private const val MAX_VISIBLE_WIFI_NETWORKS = 6

@Composable
@Suppress("LongMethod", "CyclomaticComplexMethod") // 声明式布局加步骤分发：各步骤的 when 分支与启动器同属一个添加流程
fun DeviceAdd(
    modifier: Modifier = Modifier,
    onDismissRequest: () -> Unit,
    viewModel: DeviceAddViewModel = koinViewModel(),
) {
    val state = viewModel.state
    val context = LocalContext.current

    val enableBluetoothLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.StartActivityForResult(),
    ) {
        if (BleImprovClient.isEnabled(context)) {
            viewModel.startBluetoothScan()
        } else {
            viewModel.onBluetoothOff()
        }
    }

    val permissionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions(),
    ) {
        when {
            !BleImprovClient.hasPermissions(context) -> viewModel.onBluetoothPermissionDenied()
            BleImprovClient.isEnabled(context) -> viewModel.startBluetoothScan()
            else -> viewModel.onBluetoothOff()
        }
    }

    val requestBluetoothScan = {
        when {
            !BleImprovClient.isSupported(context) -> viewModel.onBluetoothUnavailable()

            BleImprovClient.requiredPermissions(context).isNotEmpty() ->
                permissionLauncher.launch(BleImprovClient.requiredPermissions(context))

            !BleImprovClient.isEnabled(context) -> viewModel.onBluetoothOff()

            else -> viewModel.startBluetoothScan()
        }
    }

    val cameraPermissionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission(),
    ) { granted ->
        if (granted) viewModel.showQrScan() else viewModel.onCameraPermissionDenied()
    }

    val requestQrScan = {
        if (ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) ==
            PackageManager.PERMISSION_GRANTED
        ) {
            viewModel.showQrScan()
        } else {
            cameraPermissionLauncher.launch(Manifest.permission.CAMERA)
        }
    }

    val requestEnableBluetooth: () -> Unit = {
        val launched = runCatching {
            enableBluetoothLauncher.launch(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE))
        }.isSuccess
        if (!launched) viewModel.onBluetoothOff()
    }

    LaunchedEffect(Unit) {
        requestBluetoothScan()
    }

    val dismissRequest = {
        onDismissRequest()
        viewModel.clear()
    }

    Dialog(onDismissRequest = dismissRequest) {
        Card(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(22.dp),
        ) {
            Column(
                modifier = modifier
                    .padding(18.dp)
                    .imePadding()
                    .verticalScroll(rememberScrollState()),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                Text(
                    text = stringResource(R.string.add_a_device),
                    style = MaterialTheme.typography.headlineSmall,
                )
                Text(
                    text = stringResource(R.string.ble_add_device_hint),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(top = 5.dp, bottom = 16.dp),
                )

                state.errorRes?.let { error ->
                    Text(
                        text = stringResource(error),
                        color = MaterialTheme.colorScheme.error,
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(bottom = 12.dp),
                    )
                }

                when (val step = state.step) {
                    DeviceAddStep.BluetoothScan -> BluetoothScanStep(
                        state = state,
                        viewModel = viewModel,
                        actions = BluetoothScanActions(
                            onRescan = requestBluetoothScan,
                            onTurnOnBluetooth = requestEnableBluetooth,
                            onScanQr = requestQrScan,
                            onDismissRequest = dismissRequest,
                        ),
                    )

                    DeviceAddStep.QrScan -> QrScanStep(
                        state = state,
                        viewModel = viewModel,
                        onBackToBluetoothScan = requestBluetoothScan,
                        onDismissRequest = dismissRequest,
                    )

                    is DeviceAddStep.WifiSetup -> WifiSetupStep(
                        state = state,
                        viewModel = viewModel,
                        lampName = step.lampName,
                        onBackToBluetoothScan = requestBluetoothScan,
                    )

                    is DeviceAddStep.Provisioning -> ProvisioningStep(
                        phase = step.phase,
                        onDismissRequest = dismissRequest,
                    )

                    is DeviceAddStep.ManualForm -> ManualAddressStep(
                        state = state,
                        step = step,
                        viewModel = viewModel,
                        onBackToBluetoothScan = requestBluetoothScan,
                        onDismissRequest = dismissRequest,
                    )

                    DeviceAddStep.Adding -> {
                        LoadingStep(
                            text = stringResource(R.string.add_adding_device, state.address),
                        )
                        if (state.addMaxAttempts > 0) {
                            Text(
                                text = stringResource(
                                    R.string.add_device_attempt,
                                    state.addAttempt,
                                    state.addMaxAttempts,
                                ),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        TextButton(onClick = viewModel::cancelAdding) {
                            Text(stringResource(R.string.cancel))
                        }
                    }

                    is DeviceAddStep.Success -> SuccessStep(
                        step = step,
                        onDismissRequest = dismissRequest,
                    )
                }
            }
        }
    }
}

// 回调打包成一个参数对象，避免 BluetoothScanStep 参数数触发 detekt 上限
private data class BluetoothScanActions(
    val onRescan: () -> Unit,
    val onTurnOnBluetooth: () -> Unit,
    val onScanQr: () -> Unit,
    val onDismissRequest: () -> Unit,
)

@Composable
private fun BluetoothScanStep(
    state: DeviceAddState,
    viewModel: DeviceAddViewModel,
    actions: BluetoothScanActions,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (state.bleScanning) {
            CircularProgressIndicator(modifier = Modifier.size(18.dp), strokeWidth = 2.dp)
            Spacer(Modifier.size(10.dp))
        }
        Text(
            text = stringResource(
                when {
                    state.bluetoothOff -> R.string.ble_turned_off
                    state.bleScanning -> R.string.ble_scanning
                    else -> R.string.ble_scan_finished
                },
            ),
            style = MaterialTheme.typography.labelLarge,
            modifier = Modifier.weight(1f),
        )
        TextButton(onClick = actions.onRescan) {
            Text(stringResource(R.string.ble_rescan))
        }
    }

    if (state.bluetoothOff) {
        Button(
            onClick = actions.onTurnOnBluetooth,
            modifier = Modifier.padding(top = 12.dp),
        ) {
            Text(stringResource(R.string.ble_turn_on_bluetooth))
        }
    }

    if (state.lamps.isEmpty()) {
        Text(
            text = stringResource(R.string.ble_no_devices),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.padding(vertical = 14.dp),
        )
    } else {
        state.lamps.forEach { lamp ->
            LampRow(lamp = lamp, onClick = { viewModel.connectToLamp(lamp) })
        }
    }

    Button(
        onClick = actions.onScanQr,
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
    ) {
        Text(stringResource(R.string.qr_scan_add))
    }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 4.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        TextButton(onClick = actions.onDismissRequest) {
            Text(stringResource(R.string.cancel))
        }
        TextButton(onClick = viewModel::showManualForm) {
            Text(stringResource(R.string.ble_enter_ip))
        }
    }
}

@Composable
private fun QrScanStep(
    state: DeviceAddState,
    viewModel: DeviceAddViewModel,
    onBackToBluetoothScan: () -> Unit,
    onDismissRequest: () -> Unit,
) {
    Text(
        text = stringResource(R.string.qr_scan_hint),
        style = MaterialTheme.typography.bodyMedium,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(bottom = 12.dp),
    )
    // 扫到无效码后 attempt 变化，重建取景以便重扫
    key(state.qrScanAttempt) {
        QrScanner(onScanned = viewModel::onQrScanned)
    }
    Row(
        Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.End,
    ) {
        TextButton(onClick = onDismissRequest) {
            Text(stringResource(R.string.cancel))
        }
        TextButton(onClick = onBackToBluetoothScan) {
            Text(stringResource(R.string.ble_bluetooth))
        }
        TextButton(onClick = viewModel::showManualForm) {
            Text(stringResource(R.string.ble_enter_ip))
        }
    }
}

@Composable
private fun LampRow(lamp: BleProvisioningDevice, onClick: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = "◉",
            color = MaterialTheme.colorScheme.primary,
            modifier = Modifier.padding(end = 12.dp),
        )
        Column(modifier = Modifier.weight(1f)) {
            Text(lamp.name, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                text = "${lamp.rssi} dBm · ${lamp.address}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Text(stringResource(R.string.ble_select), color = MaterialTheme.colorScheme.primary)
    }
}

@Composable
@Suppress("LongMethod") // 声明式布局：选网、输密码与操作按钮自上而下排列
private fun WifiSetupStep(
    state: DeviceAddState,
    viewModel: DeviceAddViewModel,
    lampName: String,
    onBackToBluetoothScan: () -> Unit,
) {
    Text(
        text = stringResource(R.string.ble_selected_lamp, lampName),
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary,
    )
    Text(
        text = stringResource(R.string.ble_wifi_hint),
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(top = 5.dp, bottom = 10.dp),
    )

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = stringResource(R.string.ble_nearby_wifi),
            style = MaterialTheme.typography.labelLarge,
            modifier = Modifier.weight(1f),
        )
        if (state.wifiScanning) {
            CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
        } else {
            TextButton(onClick = viewModel::rescanWifiNetworks) {
                Text(stringResource(R.string.ble_rescan))
            }
        }
    }

    state.networks.take(MAX_VISIBLE_WIFI_NETWORKS).forEach { network ->
        WifiNetworkRow(
            network = network,
            selected = state.ssid == network.ssid,
            onClick = { viewModel.chooseNetwork(network) },
        )
    }

    OutlinedTextField(
        value = state.ssid,
        onValueChange = viewModel::setSsid,
        label = { Text(stringResource(R.string.ble_wifi_name)) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Next),
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp),
    )
    OutlinedTextField(
        value = state.password,
        onValueChange = viewModel::setPassword,
        label = { Text(stringResource(R.string.ble_wifi_password)) },
        singleLine = true,
        visualTransformation = PasswordVisualTransformation(),
        keyboardOptions = KeyboardOptions(
            keyboardType = KeyboardType.Password,
            imeAction = ImeAction.Done,
        ),
        modifier = Modifier.fillMaxWidth(),
    )

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 8.dp),
        horizontalArrangement = Arrangement.End,
    ) {
        TextButton(onClick = onBackToBluetoothScan) {
            Text(stringResource(R.string.ble_back))
        }
        Button(onClick = viewModel::provision) {
            Text(stringResource(R.string.ble_connect_wifi))
        }
    }
}

@Composable
private fun WifiNetworkRow(network: ProvisioningWifiNetwork, selected: Boolean, onClick: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = "▂▄▆",
            color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(end = 10.dp),
        )
        Text(
            text = network.ssid,
            modifier = Modifier.weight(1f),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
        )
        if (network.secure) {
            Text(
                text = "•",
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun ProvisioningStep(phase: ProvisioningPhase, onDismissRequest: () -> Unit) {
    val text = stringResource(
        when (phase) {
            ProvisioningPhase.ConnectingLamp -> R.string.ble_connecting_lamp
            ProvisioningPhase.WaitingForWifi -> R.string.ble_waiting_for_wifi
            ProvisioningPhase.FindingAddress -> R.string.ble_finding_address
            ProvisioningPhase.AddingDevice -> R.string.ble_adding_device
        },
    )
    LoadingStep(text = text)
    TextButton(onClick = onDismissRequest) {
        Text(stringResource(R.string.cancel))
    }
}

@Composable
private fun ManualAddressStep(
    state: DeviceAddState,
    step: DeviceAddStep.ManualForm,
    viewModel: DeviceAddViewModel,
    onBackToBluetoothScan: () -> Unit,
    onDismissRequest: () -> Unit,
) {
    OutlinedTextField(
        value = state.address,
        onValueChange = viewModel::setAddress,
        label = { Text(stringResource(R.string.ip_address_or_url)) },
        isError = step.addressError != null,
        supportingText = {
            step.addressError?.let { Text(stringResource(it)) }
        },
        singleLine = true,
        keyboardOptions = KeyboardOptions(
            imeAction = ImeAction.Done,
            keyboardType = KeyboardType.Uri,
        ),
        modifier = Modifier.fillMaxWidth(),
    )
    Row(
        Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.End,
    ) {
        TextButton(onClick = onDismissRequest) {
            Text(stringResource(R.string.cancel))
        }
        TextButton(onClick = onBackToBluetoothScan) {
            Text(stringResource(R.string.ble_bluetooth))
        }
        Button(onClick = viewModel::submitManualAddress) {
            Icon(
                imageVector = Icons.Filled.Add,
                contentDescription = stringResource(R.string.add_a_device),
            )
            Text(stringResource(R.string.add))
        }
    }
}

@Composable
private fun LoadingStep(text: String) {
    CircularProgressIndicator(modifier = Modifier.size(48.dp))
    Text(
        text = text,
        style = MaterialTheme.typography.titleMedium,
        modifier = Modifier.padding(12.dp),
    )
}

@Composable
private fun SuccessStep(step: DeviceAddStep.Success, onDismissRequest: () -> Unit) {
    Icon(
        modifier = Modifier.size(48.dp),
        painter = painterResource(id = R.drawable.baseline_add_task_24),
        contentDescription = stringResource(R.string.success),
        tint = Color(0xFF00b300),
    )
    Text(
        stringResource(R.string.success),
        style = MaterialTheme.typography.titleMedium,
        modifier = Modifier.padding(top = 12.dp),
    )
    Text(
        stringResource(R.string.add_device_added, deviceName(step.device)),
        maxLines = 1,
        overflow = TextOverflow.MiddleEllipsis,
    )
    Row(
        Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.End,
    ) {
        TextButton(onClick = onDismissRequest) {
            Text(stringResource(R.string.done))
        }
    }
}
