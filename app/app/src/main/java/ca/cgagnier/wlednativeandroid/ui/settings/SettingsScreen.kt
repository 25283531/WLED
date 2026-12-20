package ca.cgagnier.wlednativeandroid.ui.settings

import android.Manifest
import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import android.widget.Toast
import androidx.activity.compose.LocalActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.audio.AudioStreamService
import ca.cgagnier.wlednativeandroid.audio.AudioTransportType
import ca.cgagnier.wlednativeandroid.audio.BleAudioSyncSender
import ca.cgagnier.wlednativeandroid.domain.DeviceSharePayloadCodec
import ca.cgagnier.wlednativeandroid.model.wledapi.TimerEntry
import ca.cgagnier.wlednativeandroid.ui.device.BootEffectEvent
import ca.cgagnier.wlednativeandroid.ui.device.DeviceHomeViewModel
import ca.cgagnier.wlednativeandroid.ui.effects.EffectCatalog
import ca.cgagnier.wlednativeandroid.ui.homeScreen.deviceEdit.DeviceEditViewModel
import ca.cgagnier.wlednativeandroid.ui.isle.DeviceTube
import ca.cgagnier.wlednativeandroid.ui.isle.GlassCard
import ca.cgagnier.wlednativeandroid.ui.isle.Glyph
import ca.cgagnier.wlednativeandroid.ui.isle.GlyphIcon
import ca.cgagnier.wlednativeandroid.ui.isle.IsleBackdrop
import ca.cgagnier.wlednativeandroid.ui.isle.IsleColors
import ca.cgagnier.wlednativeandroid.util.AppLanguage
import ca.cgagnier.wlednativeandroid.util.AppLanguageManager
import org.koin.androidx.compose.koinViewModel

/**
 * 设置：智能生态 / 硬件与交互 / 系统与支持。
 *
 * 全部设置都在 App 内完成（固件已删网页界面）：智能生态、热点密码、ESP-NOW、
 * 时间与日程、音频灵敏度、备份/恢复/出厂、本地固件上传。
 */
@Composable
@Suppress("LongMethod", "CyclomaticComplexMethod") // 设置页整页布局与各弹层状态一体，拆分只会把状态传递绕远
fun SettingsScreen(
    modifier: Modifier = Modifier,
    viewModel: DeviceHomeViewModel = koinViewModel(),
    ecosystemViewModel: EcosystemSettingsViewModel = koinViewModel(),
) {
    val context = LocalContext.current
    val activity = LocalActivity.current
    val devices by viewModel.devices.collectAsStateWithLifecycle()
    val selectedMac by viewModel.selectedMacAddress.collectAsStateWithLifecycle()
    val device = devices.firstOrNull { it.device.macAddress == selectedMac } ?: devices.firstOrNull()

    val currentLanguage = remember(context) { AppLanguageManager.current(context) }
    val followingSystem = remember(context) { AppLanguageManager.isFollowingSystem(context) }
    var showLanguageSheet by remember { mutableStateOf(false) }
    var showWifiPage by remember { mutableStateOf(false) }
    var showAudioSheet by remember { mutableStateOf(false) }
    var showFirmwareDialog by remember { mutableStateOf(false) }
    var showAppUpdateDialog by remember { mutableStateOf(false) }
    var showRenameDialog by remember { mutableStateOf(false) }
    var showMatterDialog by remember { mutableStateOf(false) }
    var showAlexaDialog by remember { mutableStateOf(false) }
    var showMqttSheet by remember { mutableStateOf(false) }
    var showHueSheet by remember { mutableStateOf(false) }
    var showBootPicker by remember { mutableStateOf(false) }
    // 保存成功后立即显示新名称，不等设备状态轮询刷新 bootPresetId
    var savedBootEffectName by remember { mutableStateOf<String?>(null) }
    var showApSheet by remember { mutableStateOf(false) }
    var showTimeSheet by remember { mutableStateOf(false) }
    var showFactoryResetDialog by remember { mutableStateOf(false) }
    var showShareQrDialog by remember { mutableStateOf(false) }
    // 设备改名走设备编辑页同一个 ViewModel，保证数据库与桌面小部件同步更新
    val deviceEditViewModel: DeviceEditViewModel = koinViewModel()

    val ecosystemState by ecosystemViewModel.uiState.collectAsStateWithLifecycle()
    LaunchedEffect(device?.device?.address) {
        device?.device?.address?.let { ecosystemViewModel.load(it) }
    }
    LaunchedEffect(ecosystemState.presetSyncCount, ecosystemState.presetSyncFailed) {
        val count = ecosystemState.presetSyncCount ?: return@LaunchedEffect
        val message = if (ecosystemState.presetSyncFailed) {
            context.getString(R.string.isle_preset_sync_failed)
        } else {
            context.getString(R.string.isle_preset_sync_success, count)
        }
        Toast.makeText(context, message, Toast.LENGTH_LONG).show()
    }

    val favorites by viewModel.favorites.collectAsStateWithLifecycle()

    // 原生固件 OTA：从统一固件通道拉 manifest，用户确认后再写入设备
    val firmwareViewModel: FirmwareUpdateViewModel = koinViewModel()
    val firmwareState by firmwareViewModel.state.collectAsStateWithLifecycle()

    // APP 自更新：复用同一 manifest 的 app 节点，下载 APK 后交系统安装器
    val appUpdateViewModel: AppUpdateViewModel = koinViewModel()
    val appUpdateState by appUpdateViewModel.state.collectAsStateWithLifecycle()

    val audioViewModel: AudioSettingsViewModel = koinViewModel()
    val audioUiState by audioViewModel.uiState.collectAsStateWithLifecycle()
    val streamState by AudioStreamService.state.collectAsStateWithLifecycle()
    val audioAddress = device?.device?.address
    LaunchedEffect(audioAddress) {
        audioAddress?.let { audioViewModel.load(it) }
    }

    LaunchedEffect(Unit) {
        viewModel.bootEffectEvents.collect { event ->
            when (event) {
                is BootEffectEvent.Saved -> {
                    savedBootEffectName = event.name
                    device?.device?.let { saveBootEffectName(context, it.macAddress, event.name) }
                    Toast.makeText(
                        context,
                        context.getString(R.string.isle_boot_saved, event.name),
                        Toast.LENGTH_SHORT,
                    ).show()
                }

                is BootEffectEvent.Failed -> {
                    val base = context.getString(R.string.isle_boot_failed)
                    val text = event.detail?.let { "$base ($it)" } ?: base
                    Toast.makeText(context, text, Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    fun openFirmwareUpdate() {
        showFirmwareDialog = true
        firmwareViewModel.check(device)
    }

    /**
     * 开机默认灯效的真实状态。
     *
     * 固件里段落的 fx 不随重启持久化（cfg.json 没有 "seg" 数组），所以设备每次开机
     * 落到的灯效只有两种来源：
     *  - `bootps == 0`：不加载预设，段落用编译期的出厂默认灯效（`leds.bootfx`，本产品为 188「极光之舞」）
     *  - `bootps > 0`：加载该编号的预设，开机效果由预设内容决定
     *
     * 这里如实反映设备当前状态，不在 App 侧猜测或缓存。
     */
    fun bootStateLabel(): String? {
        val saved = savedBootEffectName
        val leds = device?.stateInfo?.info?.leds
        val presetId = leds?.bootPresetId ?: 0
        // App 自己写入的开机预设：显示用户当时选中的灯效名，而不是冷冰冰的编号
        val stored = if (saved == null && presetId == DeviceHomeViewModel.BOOT_PRESET_ID) {
            bootEffectName(context, device?.device?.macAddress.orEmpty())
        } else {
            null
        }
        val bootFxName = leds?.defaultEffectId?.let { EffectCatalog.find(it)?.nameZh }
        return when {
            saved != null -> context.getString(R.string.isle_boot_state_effect, saved)

            leds == null -> null

            presetId > 0 && !stored.isNullOrBlank() ->
                context.getString(R.string.isle_boot_state_effect, stored)

            presetId > 0 -> context.getString(R.string.isle_boot_state_preset, presetId)

            bootFxName == null -> context.getString(R.string.isle_boot_state_factory)

            else -> context.getString(R.string.isle_boot_state_effect, bootFxName)
        }
    }

    // T2：手机音频 → WLED。内录需要每次会话重新授权，因此先拿投屏 token 再启动前台服务
    var pendingTransport by remember { mutableStateOf(AudioTransportType.UDP) }

    fun missingNotificationPermission(): String? = if (
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
        ContextCompat.checkSelfPermission(context, Manifest.permission.POST_NOTIFICATIONS) !=
        PackageManager.PERMISSION_GRANTED
    ) {
        Manifest.permission.POST_NOTIFICATIONS
    } else {
        null
    }

    // 内录走 AudioRecord，系统依然要求 RECORD_AUDIO；没有它 AudioRecord 会直接初始化失败
    fun missingRecordAudioPermission(): String? = if (
        ContextCompat.checkSelfPermission(context, Manifest.permission.RECORD_AUDIO) !=
        PackageManager.PERMISSION_GRANTED
    ) {
        Manifest.permission.RECORD_AUDIO
    } else {
        null
    }

    fun bluetoothPermissionRequests(): Array<String> {
        if (!BleAudioSyncSender.isSupported(context)) return emptyArray()
        val required = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        } else {
            listOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
        return required
            .filter { ContextCompat.checkSelfPermission(context, it) != PackageManager.PERMISSION_GRANTED }
            .toTypedArray()
    }

    val projectionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.StartActivityForResult(),
    ) { result ->
        val host = device?.device?.address
        val data = result.data
        if (result.resultCode == Activity.RESULT_OK && data != null && host != null) {
            AudioStreamService.start(context, host, result.resultCode, data, pendingTransport)
        } else {
            Toast.makeText(context, R.string.isle_audio_permission_denied, Toast.LENGTH_SHORT).show()
        }
    }

    val launchProjection: () -> Unit = {
        val target = device
        val manager = context.getSystemService(Context.MEDIA_PROJECTION_SERVICE) as? MediaProjectionManager
        if (target == null) {
            Toast.makeText(context, R.string.isle_audio_switch_failed_hint, Toast.LENGTH_SHORT).show()
        } else if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || manager == null) {
            // Android 10 以下没有内录，蓝牙与直通都无法使用
            Toast.makeText(context, R.string.isle_audio_needs_android10, Toast.LENGTH_SHORT).show()
        } else {
            runCatching { projectionLauncher.launch(manager.createScreenCaptureIntent()) }
                .onFailure {
                    Toast.makeText(context, R.string.isle_audio_permission_denied, Toast.LENGTH_SHORT).show()
                }
        }
    }

    val audioPermissionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions(),
    ) { grants ->
        if (grants[Manifest.permission.POST_NOTIFICATIONS] == false) {
            Toast.makeText(context, R.string.isle_audio_notification_denied, Toast.LENGTH_SHORT).show()
        }
        if (pendingTransport == AudioTransportType.BLE && !BleAudioSyncSender.hasPermissions(context)) {
            Toast.makeText(context, R.string.isle_audio_ble_permission_denied, Toast.LENGTH_SHORT).show()
        } else if (missingRecordAudioPermission() != null) {
            Toast.makeText(context, R.string.isle_audio_permission_denied, Toast.LENGTH_SHORT).show()
        } else {
            launchProjection()
        }
    }

    val startAudioCapture: () -> Unit = {
        when (audioUiState.source) {
            DeviceAudioSource.BLE -> {
                pendingTransport = AudioTransportType.BLE
                if (!BleAudioSyncSender.isSupported(context)) {
                    Toast.makeText(context, R.string.isle_audio_ble_unsupported, Toast.LENGTH_SHORT).show()
                } else {
                    val required = bluetoothPermissionRequests().toMutableList()
                    missingNotificationPermission()?.let { required.add(it) }
                    missingRecordAudioPermission()?.let { required.add(it) }
                    if (required.isEmpty()) {
                        launchProjection()
                    } else {
                        audioPermissionLauncher.launch(required.toTypedArray())
                    }
                }
            }

            DeviceAudioSource.PLAYBACK -> {
                pendingTransport = AudioTransportType.UDP
                val required = mutableListOf<String>()
                missingNotificationPermission()?.let { required.add(it) }
                missingRecordAudioPermission()?.let { required.add(it) }
                if (required.isEmpty()) {
                    launchProjection()
                } else {
                    audioPermissionLauncher.launch(required.toTypedArray())
                }
            }

            DeviceAudioSource.DEVICE, null -> Unit
        }
    }

    val openAudioPanel: () -> Unit = {
        audioAddress?.let { audioViewModel.load(it) }
        showAudioSheet = true
    }

    val openBatterySettings: () -> Unit = {
        val requested = runCatching {
            context.startActivity(
                Intent(
                    Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                    Uri.parse("package:${context.packageName}"),
                ),
            )
        }.isSuccess
        if (!requested) {
            runCatching { context.startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) }
        }
    }

    // 配置备份：系统文件选择器保存/打开备份包；本地固件同理
    val backupCreateLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/json"),
    ) { uri ->
        if (uri != null) {
            ecosystemViewModel.exportBackup { bytes ->
                val ok = bytes != null && runCatching {
                    context.contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                }.isSuccess
                Toast.makeText(
                    context,
                    if (ok) R.string.isle_backup_saved else R.string.isle_maintenance_failed,
                    Toast.LENGTH_LONG,
                ).show()
            }
        }
    }
    val backupOpenLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            val bytes = runCatching {
                context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            }.getOrNull()
            if (bytes != null) {
                ecosystemViewModel.importBackup(bytes)
            } else {
                Toast.makeText(context, R.string.isle_maintenance_failed, Toast.LENGTH_LONG).show()
            }
        }
    }
    val firmwareFileLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            val bytes = runCatching {
                context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            }.getOrNull()
            if (bytes != null) {
                ecosystemViewModel.uploadLocalFirmware(bytes, "firmware.bin")
            } else {
                Toast.makeText(context, R.string.isle_maintenance_failed, Toast.LENGTH_LONG).show()
            }
        }
    }
    if (ecosystemState.maintenanceBusy) {
        val progress = ecosystemState.maintenanceProgress
        androidx.compose.material3.AlertDialog(
            onDismissRequest = {},
            confirmButton = {},
            title = {
                Text(
                    text = when {
                        ecosystemState.maintenanceRestarting ->
                            stringResource(R.string.isle_fw_restarting)

                        progress != null ->
                            stringResource(R.string.isle_fw_installing_progress, progress)

                        else -> stringResource(R.string.isle_fw_installing)
                    },
                )
            },
            text = {
                Column {
                    if (progress != null && !ecosystemState.maintenanceRestarting) {
                        androidx.compose.material3.LinearProgressIndicator(
                            progress = { progress / 100f },
                            modifier = Modifier.fillMaxWidth(),
                        )
                        if (ecosystemState.maintenanceAttempt > 0) {
                            Text(
                                text = stringResource(
                                    R.string.isle_fw_attempt,
                                    ecosystemState.maintenanceAttempt,
                                    LOCAL_FIRMWARE_MAX_ATTEMPTS,
                                ),
                            )
                        }
                    } else {
                        androidx.compose.material3.CircularProgressIndicator()
                    }
                    Text(text = stringResource(R.string.isle_fw_installing_hint))
                }
            },
        )
    }
    LaunchedEffect(ecosystemState.maintenanceResult) {
        val result = ecosystemState.maintenanceResult ?: return@LaunchedEffect
        Toast.makeText(
            context,
            if (result) R.string.isle_maintenance_done else R.string.isle_maintenance_failed,
            Toast.LENGTH_LONG,
        ).show()
    }

    if (showShareQrDialog) {
        val shareDevice = device
        val payload = shareDevice?.let {
            DeviceSharePayloadCodec.encode(
                name = it.device.customName.takeIf { name -> name.isNotBlank() }
                    ?: it.stateInfo?.info?.product?.takeIf { name -> name.isNotBlank() }
                    ?: it.device.originalName,
                address = it.device.address,
                macAddress = it.device.macAddress,
                product = it.stateInfo?.info?.product,
            )
        }
        if (shareDevice != null && payload != null) {
            DeviceShareQrDialog(
                deviceName = shareDevice.device.customName.takeIf { it.isNotBlank() }
                    ?: shareDevice.stateInfo?.info?.product?.takeIf { it.isNotBlank() }
                    ?: shareDevice.device.originalName,
                address = shareDevice.device.address,
                payload = payload,
                onDismissRequest = { showShareQrDialog = false },
            )
        } else {
            LaunchedEffect(Unit) {
                Toast.makeText(context, R.string.qr_share_unavailable, Toast.LENGTH_LONG).show()
                showShareQrDialog = false
            }
        }
    }

    // WiFi 已原生化：直接读设备的扫描结果与配置，不再跳系统浏览器
    val wifiTarget = device
    if (showWifiPage && wifiTarget != null) {
        WifiSettingsPage(
            address = wifiTarget.device.address,
            onBack = { showWifiPage = false },
            modifier = modifier,
        )
        return
    }

    IsleBackdrop(modifier = modifier) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .statusBarsPadding()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 18.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_tab_settings),
                style = TextStyle(fontSize = 28.sp, fontWeight = FontWeight.Light, letterSpacing = 1.sp),
                color = IsleColors.TextPrimary,
                modifier = Modifier.padding(top = 8.dp, bottom = 16.dp),
            )

            DeviceSummaryCard(
                // 未改名时显示型号（C01），而不是固件默认的 "WLED"
                name = device?.device?.customName?.takeIf { it.isNotBlank() }
                    ?: device?.stateInfo?.info?.product?.takeIf { it.isNotBlank() }
                    ?: device?.device?.originalName?.takeIf { it.isNotBlank() }
                    ?: stringResource(R.string.app_name),
                model = device?.stateInfo?.info?.product?.takeIf { it.isNotBlank() }
                    ?: device?.device?.originalName?.takeIf { it.isNotBlank() },
                online = device?.isOnline == true,
                version = device?.stateInfo?.info?.version,
                onEditName = { showRenameDialog = true },
            )

            SettingsGroup(title = stringResource(R.string.isle_settings_ecosystem)) {
                SettingsRow(
                    glyph = Glyph.Sparkle,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_matter),
                    onClick = { showMatterDialog = true },
                )
                SettingsRow(
                    glyph = Glyph.Mic,
                    iconTint = IsleColors.Pink,
                    label = stringResource(R.string.isle_ecosystem_alexa),
                    value = stringResource(
                        if (ecosystemState.alexaEnabled) R.string.control_power_on else R.string.control_power_off,
                    ),
                    onClick = {
                        device?.device?.address?.let { ecosystemViewModel.load(it, force = true) }
                        showAlexaDialog = true
                    },
                )
                SettingsRow(
                    glyph = Glyph.Sync,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_ecosystem_mqtt),
                    value = stringResource(
                        if (ecosystemState.mqttEnabled) R.string.control_power_on else R.string.control_power_off,
                    ),
                    onClick = {
                        device?.device?.address?.let { ecosystemViewModel.load(it, force = true) }
                        showMqttSheet = true
                    },
                )
                SettingsRow(
                    glyph = Glyph.Sparkle,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_ecosystem_hue),
                    value = stringResource(
                        if (ecosystemState.hueEnabled) R.string.control_power_on else R.string.control_power_off,
                    ),
                    onClick = {
                        device?.device?.address?.let { ecosystemViewModel.load(it, force = true) }
                        showHueSheet = true
                    },
                )
                SettingsRow(
                    glyph = Glyph.Sparkle,
                    iconTint = IsleColors.Pink,
                    label = stringResource(R.string.isle_preset_sync),
                    value = when {
                        ecosystemState.presetSyncing ->
                            stringResource(R.string.isle_preset_sync_running)

                        ecosystemState.presetSyncFailed ->
                            stringResource(R.string.isle_preset_sync_failed)

                        ecosystemState.presetSyncCount != null ->
                            stringResource(
                                R.string.isle_preset_sync_count,
                                ecosystemState.presetSyncCount ?: 0,
                            )

                        else -> stringResource(R.string.isle_preset_sync_hint)
                    },
                    onClick = {
                        val address = device?.device?.address
                        when {
                            address == null -> Toast.makeText(
                                context,
                                R.string.isle_preset_sync_failed,
                                Toast.LENGTH_SHORT,
                            ).show()

                            favorites.isEmpty() -> Toast.makeText(
                                context,
                                R.string.isle_preset_sync_empty,
                                Toast.LENGTH_SHORT,
                            ).show()

                            else -> ecosystemViewModel.syncFavoritePresets(address, favorites)
                        }
                    },
                )
                SettingsRow(
                    glyph = Glyph.Wifi,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_wifi),
                    value = device?.stateInfo?.info?.wifi?.let { wifi ->
                        wifi.channel?.let { "CH $it" }
                    },
                    onClick = { showWifiPage = true },
                )
                SettingsRow(
                    glyph = Glyph.Wifi,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_ap_password),
                    onClick = { showApSheet = true },
                )
                SettingsRow(
                    glyph = Glyph.Sync,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_espnow),
                    value = stringResource(
                        if (ecosystemState.espNowEnabled) R.string.control_power_on else R.string.control_power_off,
                    ),
                    onClick = { ecosystemViewModel.setEspNowEnabled(!ecosystemState.espNowEnabled) },
                )
                SettingsRow(
                    glyph = Glyph.Settings,
                    iconTint = IsleColors.Pink,
                    label = stringResource(R.string.isle_time_schedule),
                    onClick = {
                        device?.device?.address?.let { ecosystemViewModel.load(it, force = true) }
                        showTimeSheet = true
                    },
                )
            }

            SettingsGroup(title = stringResource(R.string.isle_settings_hardware)) {
                SettingsRow(
                    glyph = Glyph.Music,
                    iconTint = IsleColors.Pink,
                    label = stringResource(R.string.isle_audio_source),
                    value = when (audioUiState.source) {
                        DeviceAudioSource.BLE -> stringResource(R.string.isle_audio_source_ble)
                        DeviceAudioSource.PLAYBACK -> stringResource(R.string.isle_audio_source_passthrough)
                        DeviceAudioSource.DEVICE -> stringResource(R.string.isle_audio_source_device)
                        null -> null
                    },
                    onClick = openAudioPanel,
                )
                AudioGainSliderRow(
                    gain = ecosystemState.audioGain,
                    onGainChange = ecosystemViewModel::updateAudioGain,
                    onGainChangeFinished = ecosystemViewModel::saveAudioGain,
                )
            }

            SettingsGroup(title = stringResource(R.string.isle_settings_system)) {
                SettingsRow(
                    glyph = Glyph.Chip,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_device_model),
                    value = device?.stateInfo?.info?.product?.takeIf { it.isNotBlank() }
                        ?: device?.device?.originalName?.takeIf { it.isNotBlank() }
                        ?: "—",
                    onClick = {},
                )
                SettingsRow(
                    glyph = Glyph.Wifi,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_device_ip),
                    value = device?.device?.address?.takeIf { it.isNotBlank() } ?: "—",
                    onClick = {
                        val address = device?.device?.address?.takeIf { it.isNotBlank() }
                        if (address != null) {
                            val clipboard = context.getSystemService(ClipboardManager::class.java)
                            clipboard?.setPrimaryClip(ClipData.newPlainText("device-ip", address))
                            Toast.makeText(context, R.string.isle_ip_copied, Toast.LENGTH_SHORT).show()
                        }
                    },
                )
                SettingsRow(
                    glyph = Glyph.Sparkle,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_share_qr),
                    value = stringResource(R.string.isle_share_qr_value),
                    onClick = { showShareQrDialog = true },
                )
                SettingsRow(
                    glyph = Glyph.Power,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_boot_state),
                    value = bootStateLabel(),
                    onClick = { showBootPicker = true },
                )
                SettingsRow(
                    glyph = Glyph.Chip,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_firmware),
                    value = device?.stateInfo?.info?.version,
                    onClick = ::openFirmwareUpdate,
                )
                SettingsRow(
                    glyph = Glyph.Settings,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_app_version),
                    value = appUpdateState.currentVersion,
                    onClick = {
                        showAppUpdateDialog = true
                        appUpdateViewModel.check()
                    },
                )

                SettingsRow(
                    glyph = Glyph.Settings,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_backup_config),
                    onClick = { backupCreateLauncher.launch("lumiisle-backup.json") },
                )
                SettingsRow(
                    glyph = Glyph.Settings,
                    iconTint = IsleColors.Cyan,
                    label = stringResource(R.string.isle_restore_config),
                    onClick = { backupOpenLauncher.launch(arrayOf("application/json", "*/*")) },
                )
                SettingsRow(
                    glyph = Glyph.Chip,
                    iconTint = IsleColors.Violet,
                    label = stringResource(R.string.isle_local_firmware),
                    onClick = { firmwareFileLauncher.launch(arrayOf("application/octet-stream", "*/*")) },
                )
                SettingsRow(
                    glyph = Glyph.Power,
                    iconTint = IsleColors.Pink,
                    label = stringResource(R.string.isle_factory_reset),
                    onClick = { showFactoryResetDialog = true },
                )
                SettingsRow(
                    glyph = Glyph.Text,
                    iconTint = IsleColors.TextSecondary,
                    label = stringResource(R.string.isle_language),
                    value = if (followingSystem) {
                        stringResource(R.string.isle_follow_system)
                    } else {
                        currentLanguage.nativeName
                    },
                    onClick = { showLanguageSheet = true },
                )
            }

            Text(
                text = stringResource(R.string.isle_settings_footer),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 8.dp, bottom = 24.dp),
            )
        }
    }

    if (showLanguageSheet) {
        LanguageSheet(
            current = currentLanguage,
            followingSystem = followingSystem,
            onFollowSystem = {
                activity?.let { AppLanguageManager.followSystem(it) }
                showLanguageSheet = false
            },
            onSelect = { language ->
                activity?.let { AppLanguageManager.set(it, language) }
                showLanguageSheet = false
            },
            onDismiss = { showLanguageSheet = false },
        )
    }

    if (showAudioSheet) {
        AudioSettingsSheet(
            uiState = audioUiState,
            streamState = streamState,
            onSelectSource = { source ->
                // 换来源后旧通道不再有效，先停掉再写 cfg/等设备重启
                if (source != audioUiState.source) {
                    AudioStreamService.stop(context)
                }
                audioViewModel.selectSource(source)
            },
            onStart = startAudioCapture,
            onStop = { AudioStreamService.stop(context) },
            onRetryCapture = startAudioCapture,
            onOpenBatterySettings = openBatterySettings,
            onDismiss = { showAudioSheet = false },
        )
    }

    if (showFirmwareDialog) {
        FirmwareUpdateDialog(
            state = firmwareState,
            onStartUpdate = { firmwareViewModel.startUpdate(device) },
            onRetry = {
                if (firmwareState.release == null) {
                    firmwareViewModel.check(device)
                } else {
                    firmwareViewModel.startUpdate(device)
                }
            },
            onDismiss = {
                firmwareViewModel.reset()
                showFirmwareDialog = false
            },
        )
    }

    if (showAppUpdateDialog) {
        AppUpdateDialog(
            state = appUpdateState,
            onStartUpdate = { appUpdateViewModel.startDownload() },
            onInstall = { appUpdateViewModel.launchInstall() },
            onRetry = {
                if (appUpdateState.release == null) {
                    appUpdateViewModel.check()
                } else {
                    appUpdateViewModel.startDownload()
                }
            },
            onDismiss = {
                appUpdateViewModel.reset()
                showAppUpdateDialog = false
            },
        )
    }

    if (showRenameDialog && device != null) {
        RenameDeviceDialog(
            initialName = device.device.customName,
            model = device.stateInfo?.info?.product?.takeIf { it.isNotBlank() }
                ?: device.device.originalName,
            onDismiss = { showRenameDialog = false },
            onConfirm = { name ->
                deviceEditViewModel.updateCustomName(device.device, name)
                showRenameDialog = false
            },
        )
    }

    if (showMatterDialog) {
        MatterInfoDialog(onDismiss = { showMatterDialog = false })
    }

    if (showAlexaDialog) {
        AlexaSettingsSheet(
            state = ecosystemState,
            onDismiss = { showAlexaDialog = false },
            onToggle = ecosystemViewModel::updateAlexaEnabled,
            onNameChange = ecosystemViewModel::updateAlexaName,
            onSave = ecosystemViewModel::saveAlexa,
        )
    }

    if (showApSheet) {
        ApPasswordSheet(
            state = ecosystemState,
            onDismiss = { showApSheet = false },
            onPasswordChange = ecosystemViewModel::updateApPassword,
            onSave = ecosystemViewModel::saveApPassword,
        )
    }

    if (showTimeSheet) {
        TimeScheduleSheet(
            state = ecosystemState,
            onDismiss = { showTimeSheet = false },
            onNtpToggle = ecosystemViewModel::updateNtpEnabled,
            onNtpHostChange = ecosystemViewModel::updateNtpHost,
            onUtcOffsetChange = ecosystemViewModel::updateUtcOffsetHours,
            onSaveNtp = ecosystemViewModel::saveNtp,
            onTimersChange = ecosystemViewModel::updateTimers,
            onSaveTimers = ecosystemViewModel::saveTimers,
        )
    }

    if (showFactoryResetDialog) {
        AlertDialog(
            onDismissRequest = { showFactoryResetDialog = false },
            title = { Text(stringResource(R.string.isle_factory_reset)) },
            text = { Text(stringResource(R.string.isle_factory_reset_body)) },
            confirmButton = {
                TextButton(onClick = {
                    showFactoryResetDialog = false
                    ecosystemViewModel.factoryReset()
                }) { Text(stringResource(R.string.isle_factory_reset_confirm)) }
            },
            dismissButton = {
                TextButton(onClick = { showFactoryResetDialog = false }) {
                    Text(stringResource(R.string.cancel))
                }
            },
        )
    }

    if (showMqttSheet) {
        MqttSettingsSheet(
            state = ecosystemState,
            onDismiss = { showMqttSheet = false },
            onToggle = ecosystemViewModel::updateMqttEnabled,
            onBrokerChange = ecosystemViewModel::updateMqttBroker,
            onPortChange = ecosystemViewModel::updateMqttPort,
            onUserChange = ecosystemViewModel::updateMqttUser,
            onPasswordChange = ecosystemViewModel::updateMqttPassword,
            onSave = ecosystemViewModel::saveMqtt,
        )
    }

    if (showHueSheet) {
        HueSettingsSheet(
            state = ecosystemState,
            onDismiss = { showHueSheet = false },
            onToggle = ecosystemViewModel::updateHueEnabled,
            onBridgeIpChange = ecosystemViewModel::updateHueBridgeIp,
            onLightIdChange = ecosystemViewModel::updateHueLightId,
            onIntervalChange = ecosystemViewModel::updateHueInterval,
            onSave = ecosystemViewModel::saveHue,
        )
    }

    if (showBootPicker && device != null) {
        BootEffectPickerSheet(
            favorites = favorites,
            onDismiss = { showBootPicker = false },
            onPick = { effectId, favorite ->
                viewModel.setBootEffect(device, effectId, favorite)
                showBootPicker = false
            },
        )
    }
}

private const val BOOT_EFFECT_PREFS = "isle_boot_effect"

/** 日程星期位掩码的默认值：127 = 每天（bit0=周日 … bit6=周六）。 */
private const val ALL_DAYS_DOW = 127

/** 本地固件写入的最大尝试次数，与 EcosystemSettingsViewModel 的重试上限一致。 */
private const val LOCAL_FIRMWARE_MAX_ATTEMPTS = 3

private fun saveBootEffectName(context: Context, macAddress: String, name: String) {
    context.getSharedPreferences(BOOT_EFFECT_PREFS, Context.MODE_PRIVATE)
        .edit()
        .putString(macAddress, name)
        .apply()
}

private fun bootEffectName(context: Context, macAddress: String): String? =
    context.getSharedPreferences(BOOT_EFFECT_PREFS, Context.MODE_PRIVATE)
        .getString(macAddress, null)

@Composable
@Suppress("LongMethod") // 设备摘要卡片单一布局，拆分只会打散阅读顺序
private fun DeviceSummaryCard(
    name: String,
    model: String?,
    online: Boolean,
    version: String?,
    onEditName: () -> Unit,
) {
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .background(
                Brush.linearGradient(listOf(IsleColors.SurfaceHigh, IsleColors.Sheet)),
                RoundedCornerShape(24.dp),
            )
            .border(1.dp, IsleColors.Stroke, RoundedCornerShape(24.dp)),
    ) {
        // 卡片右侧留一角给灯管，作为"这是哪台灯"的视觉锚点
        DeviceTube(
            colors = emptyList(),
            isOn = online,
            brightness = 0.85f,
            modifier = Modifier
                .align(Alignment.CenterEnd)
                .padding(end = 6.dp)
                .size(width = 96.dp, height = 96.dp),
        )
        Column(modifier = Modifier.padding(16.dp)) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.padding(end = 80.dp),
            ) {
                Text(
                    text = name,
                    color = IsleColors.TextPrimary,
                    fontSize = 17.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                // 笔形按钮：点击改自定义名称，避免多盏同型号灯无法区分
                Box(
                    modifier = Modifier
                        .padding(start = 6.dp)
                        .size(28.dp)
                        .background(IsleColors.SurfaceTint, CircleShape)
                        .border(1.dp, IsleColors.Stroke, CircleShape)
                        .clickable(onClick = onEditName),
                    contentAlignment = Alignment.Center,
                ) {
                    GlyphIcon(glyph = Glyph.Edit, size = 14.dp, tint = IsleColors.TextSecondary)
                }
            }
            if (!model.isNullOrBlank() && !model.equals(name, ignoreCase = true)) {
                Text(
                    text = model,
                    color = IsleColors.TextMuted,
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(top = 2.dp),
                )
            }
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(top = 4.dp)) {
                Box(
                    modifier = Modifier
                        .size(6.dp)
                        .background(if (online) IsleColors.Online else IsleColors.TextMuted, CircleShape),
                )
                Spacer(Modifier.width(6.dp))
                Text(
                    text = stringResource(
                        if (online) R.string.isle_status_connected else R.string.isle_status_offline,
                    ),
                    color = IsleColors.TextSecondary,
                    fontSize = 11.5.sp,
                )
            }
            if (!version.isNullOrBlank()) {
                Text(
                    text = version,
                    color = IsleColors.TextMuted,
                    fontSize = 11.sp,
                    modifier = Modifier.padding(top = 10.dp),
                )
            }
        }
    }
}

@Composable
private fun RenameDeviceDialog(
    initialName: String,
    model: String,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit,
) {
    var name by remember { mutableStateOf(initialName) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.isle_rename_device)) },
        text = {
            Column {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    singleLine = true,
                    label = { Text(stringResource(R.string.custom_name)) },
                    modifier = Modifier.fillMaxWidth(),
                )
                Text(
                    text = stringResource(R.string.isle_rename_hint, model),
                    color = IsleColors.TextMuted,
                    fontSize = 11.sp,
                    modifier = Modifier.padding(top = 6.dp),
                )
            }
        },
        confirmButton = {
            TextButton(onClick = { onConfirm(name.trim()) }) {
                Text(stringResource(R.string.isle_save))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) }
        },
    )
}

@Composable
private fun MatterInfoDialog(onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.isle_matter_dialog_title)) },
        text = {
            Column {
                Text(
                    text = stringResource(R.string.isle_matter_dialog_body),
                    color = IsleColors.TextSecondary,
                    fontSize = 13.sp,
                )
                Text(
                    text = stringResource(R.string.isle_matter_dialog_steps),
                    color = IsleColors.TextMuted,
                    fontSize = 12.sp,
                    modifier = Modifier.padding(top = 10.dp),
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) { Text(stringResource(R.string.isle_matter_dialog_close)) }
        },
    )
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
@Suppress("LongMethod", "LongParameterList") // 表单弹层布局与参数即调用方配置面
private fun MqttSettingsSheet(
    state: EcosystemSettingsViewModel.UiState,
    onDismiss: () -> Unit,
    onToggle: (Boolean) -> Unit,
    onBrokerChange: (String) -> Unit,
    onPortChange: (String) -> Unit,
    onUserChange: (String) -> Unit,
    onPasswordChange: (String) -> Unit,
    onSave: () -> Unit,
) {
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(max = 560.dp)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_mqtt_sheet_title),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = stringResource(R.string.isle_enable),
                    color = IsleColors.TextSecondary,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                Switch(checked = state.mqttEnabled, onCheckedChange = onToggle)
            }
            EcosystemField(
                label = stringResource(R.string.isle_mqtt_broker),
                value = state.mqttBroker,
                onValueChange = onBrokerChange,
                placeholder = "192.168.1.10",
            )
            Row(modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
                EcosystemField(
                    label = stringResource(R.string.isle_mqtt_port),
                    value = state.mqttPort,
                    onValueChange = onPortChange,
                    keyboardType = KeyboardType.Number,
                    modifier = Modifier.weight(1f),
                )
                Spacer(Modifier.width(10.dp))
                EcosystemField(
                    label = stringResource(R.string.isle_mqtt_user),
                    value = state.mqttUser,
                    onValueChange = onUserChange,
                    modifier = Modifier.weight(1f),
                )
            }
            EcosystemField(
                label = stringResource(R.string.isle_mqtt_password),
                value = state.mqttPassword,
                onValueChange = onPasswordChange,
                isPassword = true,
            )
            Text(
                text = stringResource(R.string.isle_mqtt_password_hint),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 6.dp),
            )
            Button(
                onClick = onSave,
                enabled = !state.mqttSaving && !state.loading,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 16.dp),
            ) {
                Text(stringResource(R.string.isle_save))
            }
            SaveResultText(state.mqttSaveResult)
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
@Suppress("LongMethod", "LongParameterList") // 表单弹层布局与参数即调用方配置面
private fun HueSettingsSheet(
    state: EcosystemSettingsViewModel.UiState,
    onDismiss: () -> Unit,
    onToggle: (Boolean) -> Unit,
    onBridgeIpChange: (String) -> Unit,
    onLightIdChange: (String) -> Unit,
    onIntervalChange: (String) -> Unit,
    onSave: () -> Unit,
) {
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(max = 560.dp)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_hue_sheet_title),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = stringResource(R.string.isle_enable),
                    color = IsleColors.TextSecondary,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                Switch(checked = state.hueEnabled, onCheckedChange = onToggle)
            }
            EcosystemField(
                label = stringResource(R.string.isle_hue_bridge_ip),
                value = state.hueBridgeIp,
                onValueChange = onBridgeIpChange,
                placeholder = "192.168.1.20",
                keyboardType = KeyboardType.Number,
            )
            Row(modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
                EcosystemField(
                    label = stringResource(R.string.isle_hue_light_id),
                    value = state.hueLightId,
                    onValueChange = onLightIdChange,
                    keyboardType = KeyboardType.Number,
                    modifier = Modifier.weight(1f),
                )
                Spacer(Modifier.width(10.dp))
                EcosystemField(
                    label = stringResource(R.string.isle_hue_interval),
                    value = state.hueIntervalSec,
                    onValueChange = onIntervalChange,
                    keyboardType = KeyboardType.Decimal,
                    modifier = Modifier.weight(1f),
                )
            }
            Text(
                text = stringResource(R.string.isle_hue_interval_hint),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 6.dp),
            )
            Button(
                onClick = onSave,
                enabled = !state.hueSaving && !state.loading,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 16.dp),
            ) {
                Text(stringResource(R.string.isle_save))
            }
            SaveResultText(state.hueSaveResult)
        }
    }
}

@Composable
@Suppress("LongParameterList") // Compose 组件参数即调用方配置面
private fun EcosystemField(
    label: String,
    value: String,
    onValueChange: (String) -> Unit,
    modifier: Modifier = Modifier,
    placeholder: String? = null,
    keyboardType: KeyboardType = KeyboardType.Text,
    isPassword: Boolean = false,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        label = { Text(label) },
        placeholder = { if (placeholder != null) Text(placeholder) },
        singleLine = true,
        visualTransformation = if (isPassword) PasswordVisualTransformation() else VisualTransformation.None,
        keyboardOptions = KeyboardOptions(keyboardType = keyboardType),
        modifier = modifier
            .fillMaxWidth()
            .padding(top = 10.dp),
    )
}

@Composable
private fun SaveResultText(result: Boolean?) {
    if (result == null) return
    Text(
        text = stringResource(if (result) R.string.isle_saved else R.string.isle_save_failed),
        color = if (result) IsleColors.Online else IsleColors.Error,
        fontSize = 12.sp,
        modifier = Modifier.padding(top = 10.dp),
    )
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
@Suppress("LongMethod") // 选择弹层单一列表布局，拆分只会打散阅读顺序
private fun BootEffectPickerSheet(
    favorites: List<ca.cgagnier.wlednativeandroid.model.FavoriteEffect>,
    onDismiss: () -> Unit,
    onPick: (Int, ca.cgagnier.wlednativeandroid.model.FavoriteEffect?) -> Unit,
) {
    var showFavorites by remember { mutableStateOf(true) }
    val entries = remember(favorites, showFavorites) {
        if (showFavorites) {
            favorites.mapNotNull { fav -> EffectCatalog.find(fav.effectId)?.let { it to fav } }
        } else {
            EffectCatalog.all.filter { !it.hidden }.map { it to null }
        }
    }
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_boot_pick_title),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            Row(modifier = Modifier.padding(top = 12.dp, bottom = 8.dp)) {
                BootPickTab(
                    label = stringResource(R.string.isle_boot_pick_favorites),
                    selected = showFavorites,
                    onClick = { showFavorites = true },
                )
                Spacer(Modifier.width(8.dp))
                BootPickTab(
                    label = stringResource(R.string.isle_boot_pick_library),
                    selected = !showFavorites,
                    onClick = { showFavorites = false },
                )
            }
            if (entries.isEmpty()) {
                Text(
                    text = stringResource(R.string.isle_boot_pick_empty),
                    color = IsleColors.TextMuted,
                    fontSize = 12.5.sp,
                    modifier = Modifier.padding(vertical = 12.dp),
                )
            } else {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(max = 420.dp)
                        .verticalScroll(rememberScrollState()),
                ) {
                    entries.forEach { (effect, favorite) ->
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable { onPick(effect.id, favorite) }
                                .padding(vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = effect.nameZh,
                                    color = IsleColors.TextPrimary,
                                    fontSize = 14.sp,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                                if (effect.hasChineseName) {
                                    Text(
                                        text = effect.name,
                                        color = IsleColors.TextMuted,
                                        fontSize = 11.sp,
                                        modifier = Modifier.padding(top = 2.dp),
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun BootPickTab(label: String, selected: Boolean, onClick: () -> Unit) {
    Box(
        modifier = Modifier
            .background(
                if (selected) IsleColors.AccentSoft else IsleColors.SurfaceTint,
                RoundedCornerShape(999.dp),
            )
            .border(1.dp, if (selected) IsleColors.AccentStroke else IsleColors.Stroke, RoundedCornerShape(999.dp))
            .clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 7.dp),
    ) {
        Text(
            text = label,
            color = if (selected) IsleColors.Cyan else IsleColors.TextSecondary,
            fontSize = 12.sp,
        )
    }
}

@Composable
private fun SettingsGroup(title: String, content: @Composable () -> Unit) {
    Text(
        text = title,
        color = IsleColors.TextSecondary,
        fontSize = 13.sp,
        fontWeight = FontWeight.Medium,
        modifier = Modifier.padding(top = 20.dp, bottom = 8.dp, start = 4.dp),
    )
    GlassCard(modifier = Modifier.fillMaxWidth(), cornerRadius = 22.dp, padding = 6.dp) {
        content()
    }
}

@Composable
@Suppress("LongParameterList") // Compose 组件参数即调用方配置面
private fun SettingsRow(
    glyph: Glyph,
    iconTint: Color,
    label: String,
    onClick: () -> Unit,
    value: String? = null,
    valueTint: Color = IsleColors.TextMuted,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(horizontal = 10.dp, vertical = 13.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        GlyphIcon(glyph = glyph, size = 18.dp, tint = iconTint)
        Text(
            text = label,
            color = IsleColors.TextPrimary,
            fontSize = 14.sp,
            modifier = Modifier
                .weight(1f)
                .padding(start = 12.dp),
        )
        value?.let {
            Text(
                text = it,
                color = valueTint,
                fontSize = 12.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.padding(end = 6.dp),
            )
        }
        GlyphIcon(glyph = Glyph.ChevronRight, size = 14.dp, tint = IsleColors.TextMuted)
    }
}

@Composable
private fun AudioGainSliderRow(gain: Int, onGainChange: (Int) -> Unit, onGainChangeFinished: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 10.dp, vertical = 13.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        GlyphIcon(glyph = Glyph.Mic, size = 18.dp, tint = IsleColors.Pink)
        Column(
            modifier = Modifier
                .weight(1f)
                .padding(start = 12.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(R.string.isle_mic),
                    color = IsleColors.TextPrimary,
                    fontSize = 14.sp,
                    modifier = Modifier.weight(1f),
                )
                Text(gain.toString(), color = IsleColors.TextMuted, fontSize = 12.sp)
            }
            Slider(
                value = gain.toFloat(),
                onValueChange = { onGainChange(it.toInt()) },
                onValueChangeFinished = onGainChangeFinished,
                valueRange = 0f..255f,
            )
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun LanguageSheet(
    current: AppLanguage,
    followingSystem: Boolean,
    onFollowSystem: () -> Unit,
    onSelect: (AppLanguage) -> Unit,
    onDismiss: () -> Unit,
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = IsleColors.Sheet,
        contentColor = IsleColors.TextPrimary,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 20.dp)
                .padding(bottom = 28.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_language),
                fontSize = 18.sp,
                fontWeight = FontWeight.Medium,
                modifier = Modifier.padding(bottom = 6.dp),
            )
            LanguageRow(
                label = stringResource(R.string.isle_follow_system),
                selected = followingSystem,
                onClick = onFollowSystem,
            )
            AppLanguage.entries.forEach { language ->
                LanguageRow(
                    label = language.nativeName,
                    selected = !followingSystem && language == current,
                    onClick = { onSelect(language) },
                )
            }
        }
    }
}

@Composable
private fun LanguageRow(label: String, selected: Boolean, onClick: () -> Unit) {
    GlassCard(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick),
        cornerRadius = 16.dp,
        padding = 14.dp,
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(
                text = label,
                color = if (selected) IsleColors.Cyan else IsleColors.TextPrimary,
                fontSize = 14.sp,
                modifier = Modifier.weight(1f),
            )
            if (selected) {
                GlyphIcon(glyph = Glyph.Check, size = 16.dp, tint = IsleColors.Cyan)
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun AlexaSettingsSheet(
    state: EcosystemSettingsViewModel.UiState,
    onDismiss: () -> Unit,
    onToggle: (Boolean) -> Unit,
    onNameChange: (String) -> Unit,
    onSave: () -> Unit,
) {
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_alexa_dialog_title),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            Row(
                modifier = Modifier.fillMaxWidth().padding(top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = stringResource(R.string.isle_enable),
                    color = IsleColors.TextSecondary,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                Switch(checked = state.alexaEnabled, onCheckedChange = onToggle)
            }
            EcosystemField(
                label = stringResource(R.string.isle_alexa_name),
                value = state.alexaName,
                onValueChange = onNameChange,
                placeholder = "Lumi Isle",
            )
            Text(
                text = stringResource(R.string.isle_alexa_dialog_steps),
                color = IsleColors.TextMuted,
                fontSize = 12.sp,
                modifier = Modifier.padding(top = 10.dp),
            )
            Button(
                onClick = onSave,
                enabled = !state.alexaSaving && !state.loading,
                modifier = Modifier.fillMaxWidth().padding(top = 16.dp),
            ) { Text(stringResource(R.string.isle_save)) }
            SaveResultText(state.alexaSaveResult)
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ApPasswordSheet(
    state: EcosystemSettingsViewModel.UiState,
    onDismiss: () -> Unit,
    onPasswordChange: (String) -> Unit,
    onSave: () -> Unit,
) {
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_ap_password),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            EcosystemField(
                label = stringResource(R.string.isle_ap_password_new),
                value = state.apPassword,
                onValueChange = onPasswordChange,
                isPassword = true,
            )
            Text(
                text = stringResource(R.string.isle_ap_password_hint),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 6.dp),
            )
            Button(
                onClick = onSave,
                enabled = !state.apSaving,
                modifier = Modifier.fillMaxWidth().padding(top = 16.dp),
            ) { Text(stringResource(R.string.isle_save)) }
            SaveResultText(state.apSaveResult)
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
@Suppress("LongMethod", "LongParameterList") // 表单弹层布局与参数即调用方配置面
private fun TimeScheduleSheet(
    state: EcosystemSettingsViewModel.UiState,
    onDismiss: () -> Unit,
    onNtpToggle: (Boolean) -> Unit,
    onNtpHostChange: (String) -> Unit,
    onUtcOffsetChange: (String) -> Unit,
    onSaveNtp: () -> Unit,
    onTimersChange: (List<TimerEntry>) -> Unit,
    onSaveTimers: () -> Unit,
) {
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = IsleColors.SheetSurface,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(max = 640.dp)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 20.dp)
                .padding(bottom = 32.dp),
        ) {
            Text(
                text = stringResource(R.string.isle_time_schedule),
                color = IsleColors.TextPrimary,
                fontSize = 17.sp,
                fontWeight = FontWeight.Medium,
            )
            Row(
                modifier = Modifier.fillMaxWidth().padding(top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = stringResource(R.string.isle_ntp_enable),
                    color = IsleColors.TextSecondary,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                Switch(checked = state.ntpEnabled, onCheckedChange = onNtpToggle)
            }
            EcosystemField(
                label = stringResource(R.string.isle_ntp_host),
                value = state.ntpHost,
                onValueChange = onNtpHostChange,
                placeholder = "pool.ntp.org",
            )
            EcosystemField(
                label = stringResource(R.string.isle_utc_offset),
                value = state.utcOffsetHours,
                onValueChange = onUtcOffsetChange,
                keyboardType = KeyboardType.Decimal,
            )
            Button(
                onClick = onSaveNtp,
                enabled = !state.ntpSaving && !state.loading,
                modifier = Modifier.fillMaxWidth().padding(top = 16.dp),
            ) { Text(stringResource(R.string.isle_save)) }
            SaveResultText(state.ntpSaveResult)

            Text(
                text = stringResource(R.string.isle_schedule_title),
                color = IsleColors.TextPrimary,
                fontSize = 15.sp,
                fontWeight = FontWeight.Medium,
                modifier = Modifier.padding(top = 24.dp),
            )
            Text(
                text = stringResource(R.string.isle_schedule_hint),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 6.dp),
            )
            state.timers.forEachIndexed { index, timer ->
                TimerEntryRow(
                    timer = timer,
                    onChange = { updated ->
                        onTimersChange(state.timers.toMutableList().also { it[index] = updated })
                    },
                    onDelete = {
                        onTimersChange(state.timers.toMutableList().also { it.removeAt(index) })
                    },
                )
            }
            TextButton(
                onClick = {
                    onTimersChange(
                        state.timers + TimerEntry(enabled = 1, hour = 19, min = 0, macro = 1, dow = 127),
                    )
                },
                modifier = Modifier.padding(top = 8.dp),
            ) { Text(stringResource(R.string.isle_schedule_add)) }
            Button(
                onClick = onSaveTimers,
                enabled = !state.timersSaving && !state.loading,
                modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
            ) { Text(stringResource(R.string.isle_save)) }
            SaveResultText(state.timersSaveResult)
        }
    }
}

@Composable
@Suppress("LongMethod", "CyclomaticComplexMethod") // 日程行表单布局一体，分支即字段校验
private fun TimerEntryRow(timer: TimerEntry, onChange: (TimerEntry) -> Unit, onDelete: () -> Unit) {
    Column(modifier = Modifier.fillMaxWidth().padding(top = 12.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Switch(
                checked = (timer.enabled ?: 1) != 0,
                onCheckedChange = { onChange(timer.copy(enabled = if (it) 1 else 0)) },
            )
            Spacer(Modifier.width(8.dp))
            EcosystemField(
                label = stringResource(R.string.isle_schedule_hour),
                value = (timer.hour ?: 0).toString(),
                onValueChange = { onChange(timer.copy(hour = it.filter(Char::isDigit).toIntOrNull() ?: 0)) },
                keyboardType = KeyboardType.Number,
                modifier = Modifier.weight(1f),
            )
            Spacer(Modifier.width(8.dp))
            EcosystemField(
                label = stringResource(R.string.isle_schedule_minute),
                value = (timer.min ?: 0).toString(),
                onValueChange = { onChange(timer.copy(min = it.filter(Char::isDigit).toIntOrNull() ?: 0)) },
                keyboardType = KeyboardType.Number,
                modifier = Modifier.weight(1f),
            )
            Spacer(Modifier.width(8.dp))
            EcosystemField(
                label = stringResource(R.string.isle_schedule_preset),
                value = (timer.macro ?: 0).toString(),
                onValueChange = { onChange(timer.copy(macro = it.filter(Char::isDigit).toIntOrNull() ?: 0)) },
                keyboardType = KeyboardType.Number,
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = onDelete) { Text(stringResource(R.string.isle_schedule_delete)) }
        }
        Row(modifier = Modifier.padding(top = 6.dp)) {
            // dow bit0=周日 … bit6=周六
            val dayLabels = listOf(
                R.string.isle_day_sun,
                R.string.isle_day_mon,
                R.string.isle_day_tue,
                R.string.isle_day_wed,
                R.string.isle_day_thu,
                R.string.isle_day_fri,
                R.string.isle_day_sat,
            )
            dayLabels.forEachIndexed { bit, labelRes ->
                val selected = ((timer.dow ?: ALL_DAYS_DOW) shr bit) and 1 == 1
                Box(
                    modifier = Modifier
                        .padding(end = 6.dp)
                        .background(
                            if (selected) IsleColors.AccentSoft else IsleColors.SurfaceTint,
                            RoundedCornerShape(999.dp),
                        )
                        .border(
                            1.dp,
                            if (selected) IsleColors.AccentStroke else IsleColors.Stroke,
                            RoundedCornerShape(999.dp),
                        )
                        .clickable {
                            val dow = timer.dow ?: ALL_DAYS_DOW
                            onChange(timer.copy(dow = if (selected) dow and (1 shl bit).inv() else dow or (1 shl bit)))
                        }
                        .padding(horizontal = 8.dp, vertical = 4.dp),
                ) {
                    Text(
                        text = stringResource(labelRes),
                        color = if (selected) IsleColors.Cyan else IsleColors.TextMuted,
                        fontSize = 11.sp,
                    )
                }
            }
        }
    }
}
