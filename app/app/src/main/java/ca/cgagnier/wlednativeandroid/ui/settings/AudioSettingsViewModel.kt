package ca.cgagnier.wlednativeandroid.ui.settings

import android.content.Context
import android.os.Build
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.audio.BleAudioSyncSender
import ca.cgagnier.wlednativeandroid.model.wledapi.AnalogMicConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.AudioReactiveConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.AudioSyncConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.DigitalMicConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.UserModsConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.WledConfig
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/** 灯带的音频来源。DEVICE 写在设备 cfg 里，BLE 与 PLAYBACK 的区分只能记在本地。 */
enum class DeviceAudioSource {
    DEVICE,
    BLE,
    PLAYBACK,
}

/** 音频配置读/写失败的具体原因，界面按此显示本地化提示，不透传设备英文原文。 */
enum class AudioConfigIssue {
    /** 设备设置了 PIN 且未解锁，固件对 /json/cfg 返回 401/403。 */
    PinLocked,

    /** 能读到设备信息但音频配置缺失/不完整（旧固件或 cfg 损坏）。 */
    Incomplete,

    /** 设备无应答。 */
    Unreachable,

    /** 其他写入失败。 */
    Generic,
}

/**
 * 设备页「音频来源」。
 *
 * 设备端配置：
 * - 设备麦克风：`sync.mode = 1`（本机麦克风并向同步组广播）+
 *   C01 `digitalmic.type = 4`（ES7210）；G01 模拟麦 `type = 0` + `analogmic.pin = 4`
 * - 蓝牙 / 直通：`sync.mode = 2`（只收网络音频，手机当音源）
 *
 * 后两者在固件里完全相同，具体走 BLE 还是 UDP 由界面选择并持久化在本地。
 * 热切换：固件开机即按机型初始化麦克风与 UDP 接收，切换只改
 * `sync.mode` 处理路径（接收模式不跑麦克风 FFT），不需要断电重启。
 */
class AudioSettingsViewModel(
    private val deviceApiFactory: DeviceApiFactory,
    context: Context,
    private val sourcePreferences: AudioSourcePreferenceStore,
) : ViewModel() {

    data class UiState(
        val address: String? = null,
        val source: DeviceAudioSource? = null,
        val deviceAudioStatus: String? = null,
        val switching: Boolean = false,
        val switchFailure: AudioConfigIssue? = null,
        val configIssue: AudioConfigIssue? = null,
        /** 配置已写入、设备正在重启。 */
        val rebootPending: Boolean = false,
        val bleSupported: Boolean = false,
        val playbackSupported: Boolean = false,
    )

    private val playbackSupported = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
    private val bleSupported = playbackSupported && BleAudioSyncSender.isSupported(context)

    private val _uiState = MutableStateFlow(
        UiState(bleSupported = bleSupported, playbackSupported = playbackSupported),
    )
    val uiState: StateFlow<UiState> = _uiState.asStateFlow()

    private var loadJob: Job? = null

    /** 设备当前是否处于「接收网络音频」模式；null 表示还没读到配置。 */
    private var receivesNetworkAudio: Boolean? = null
    private var product: String? = null
    private var currentDmType: Int? = null

    /** 打开页面或下拉刷新时重新读设备状态。 */
    fun load(address: String) {
        if (_uiState.value.address == address && loadJob?.isActive == true) return
        loadJob?.cancel()
        _uiState.update {
            it.copy(
                address = address,
                source = null,
                deviceAudioStatus = null,
                switching = false,
                switchFailure = null,
                configIssue = null,
                rebootPending = false,
            )
        }
        loadJob = viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            val configResponse = runCatching { api.getConfig() }.getOrNull()
            val config = configResponse?.body
            val info = runCatching { api.getInfo().body }.getOrNull()
            val configIssue = when {
                configResponse?.code == HTTP_UNAUTHORIZED || configResponse?.code == HTTP_FORBIDDEN ->
                    AudioConfigIssue.PinLocked
                config == null && info == null -> AudioConfigIssue.Unreachable
                config?.um?.audioReactive == null -> AudioConfigIssue.Incomplete
                else -> null
            }
            val sync = config?.um?.audioReactive?.sync
            val receives = sync?.isReceiveMode
            receivesNetworkAudio = receives
            product = info?.product
            currentDmType = config?.um?.audioReactive?.digitalmic?.type
            val stored = sourcePreferences.sourceFor(address)
            _uiState.update {
                it.copy(
                    configIssue = configIssue,
                    source = when {
                        config == null -> null
                        receives != true -> DeviceAudioSource.DEVICE
                        stored == DeviceAudioSource.BLE -> DeviceAudioSource.BLE
                        else -> DeviceAudioSource.PLAYBACK
                    },
                    deviceAudioStatus = info?.userMods?.let { mods ->
                        listOfNotNull(mods.audioSourceText, mods.soundProcessingText)
                            .joinToString(" · ")
                            .takeIf { text -> text.isNotBlank() }
                    },
                )
            }
        }
    }

    fun selectSource(source: DeviceAudioSource) {
        val address = _uiState.value.address ?: return
        if (_uiState.value.switching) return
        // 接收模式下 BLE / 直通共用同一份 cfg，不必为了换传输方式重启设备
        if (!needsConfigWrite(source)) {
            sourcePreferences.save(address, source)
            _uiState.update { it.copy(source = source, switchFailure = null) }
            return
        }
        _uiState.update { it.copy(switching = true, switchFailure = null) }
        viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            val responseCode = runCatching { api.postConfig(configFor(source)).code }.getOrNull()
            val accepted = responseCode != null && responseCode in 200..299
            val failure = when {
                accepted -> null
                responseCode == HTTP_UNAUTHORIZED || responseCode == HTTP_FORBIDDEN ->
                    AudioConfigIssue.PinLocked
                responseCode == null -> AudioConfigIssue.Unreachable
                else -> AudioConfigIssue.Generic
            }
            if (accepted) {
                sourcePreferences.save(address, source)
                receivesNetworkAudio = source != DeviceAudioSource.DEVICE
                if (source == DeviceAudioSource.DEVICE) currentDmType = deviceDmType()
            }
            _uiState.update {
                it.copy(
                    switching = false,
                    switchFailure = failure,
                    // 写入完整音频配置成功后，之前的配置不完整提示随之消失
                    configIssue = if (accepted) null else it.configIssue,
                    rebootPending = false,
                    source = if (accepted) source else it.source,
                )
            }
        }
    }

    private fun needsConfigWrite(source: DeviceAudioSource): Boolean = when (source) {
        DeviceAudioSource.DEVICE -> receivesNetworkAudio != false || currentDmType != deviceDmType()
        DeviceAudioSource.BLE, DeviceAudioSource.PLAYBACK -> receivesNetworkAudio != true
    }

    private fun deviceDmType(): Int = if (product == PRODUCT_G01) DM_TYPE_ANALOG else DM_TYPE_ES7210

    private fun configFor(source: DeviceAudioSource): WledConfig {
        val audio = if (source == DeviceAudioSource.DEVICE) {
            AudioReactiveConfig(
                enabled = true,
                digitalmic = DigitalMicConfig(type = deviceDmType()),
                analogmic = if (product == PRODUCT_G01) AnalogMicConfig(pin = G01_MIC_PIN) else null,
                sync = AudioSyncConfig(port = AUDIO_SYNC_PORT, mode = SYNC_MODE_SEND),
            )
        } else {
            AudioReactiveConfig(
                enabled = true,
                sync = AudioSyncConfig(port = AUDIO_SYNC_PORT, mode = SYNC_MODE_RECEIVE),
            )
        }
        return WledConfig(um = UserModsConfig(audioReactive = audio), rb = false)
    }

    private companion object {
        const val AUDIO_SYNC_PORT = 11_988
        const val SYNC_MODE_RECEIVE = 2
        const val SYNC_MODE_SEND = 1
        const val DM_TYPE_ANALOG = 0
        const val DM_TYPE_ES7210 = 4
        const val PRODUCT_G01 = "G01"
        const val G01_MIC_PIN = 4
        const val HTTP_UNAUTHORIZED = 401
        const val HTTP_FORBIDDEN = 403
    }
}
