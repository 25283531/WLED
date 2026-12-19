package ca.cgagnier.wlednativeandroid.ui.settings

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.model.FavoriteEffect
import ca.cgagnier.wlednativeandroid.model.wledapi.AlexaConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.ApConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.AudioGainConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.AudioReactiveConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.HueConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.IdentityConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.InterfacesConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.JsonPost
import ca.cgagnier.wlednativeandroid.model.wledapi.MqttConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.NetworkConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.NtpConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.TimerDate
import ca.cgagnier.wlednativeandroid.model.wledapi.TimerEntry
import ca.cgagnier.wlednativeandroid.model.wledapi.TimersConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.UserModsConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.WledConfig
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

/**
 * 设置页「智能生态」里 MQTT / Philips Hue 的配置。
 *
 * 读写都走固件的 `GET/POST /json/cfg`，只提交 `if.mqtt` / `if.hue` 片段，
 * 其余配置由固件原样保留。MQTT 密码不会回读（固件只返回长度），留空即保持原密码。
 */
class EcosystemSettingsViewModel(
    private val deviceApiFactory: DeviceApiFactory,
    private val favoritePresetSyncStore: FavoritePresetSyncStore,
) : ViewModel() {

    data class UiState(
        val address: String? = null,
        val loading: Boolean = false,
        val loadFailed: Boolean = false,
        val mqttEnabled: Boolean = false,
        val mqttBroker: String = "",
        val mqttPort: String = "1883",
        val mqttUser: String = "",
        val mqttPassword: String = "",
        val mqttSaving: Boolean = false,
        /** null 未保存过，true 成功，false 失败。 */
        val mqttSaveResult: Boolean? = null,
        val hueEnabled: Boolean = false,
        val hueBridgeIp: String = "",
        val hueLightId: String = "1",
        val hueIntervalSec: String = "2.5",
        val hueSaving: Boolean = false,
        val hueSaveResult: Boolean? = null,
        /** 收藏同步为设备预设：同步中 / 本次同步数量 / 是否失败。 */
        val alexaEnabled: Boolean = false,
        val alexaName: String = "",
        val alexaSaving: Boolean = false,
        val alexaSaveResult: Boolean? = null,
        val apPassword: String = "",
        val apSaving: Boolean = false,
        val apSaveResult: Boolean? = null,
        val espNowEnabled: Boolean = false,
        val espNowSaving: Boolean = false,
        val espNowSaveResult: Boolean? = null,
        val ntpEnabled: Boolean = true,
        val ntpHost: String = "",
        val utcOffsetHours: String = "8",
        val ntpSaving: Boolean = false,
        val ntpSaveResult: Boolean? = null,
        val timers: List<TimerEntry> = emptyList(),
        val timersSaving: Boolean = false,
        val timersSaveResult: Boolean? = null,
        /** 音频灵敏度（gain）0-255。 */
        val audioGain: Int = 60,
        val audioGainSaving: Boolean = false,
        val audioGainSaveResult: Boolean? = null,
        /** 备份/恢复/出厂/本地固件等一次性操作状态。 */
        val maintenanceBusy: Boolean = false,
        val maintenanceResult: Boolean? = null,
        /** 本地固件写入进度百分比；null 表示当前操作没有可测进度。 */
        val maintenanceProgress: Int? = null,
        /** 本地固件写入第几次尝试（1 起），共 3 次。 */
        val maintenanceAttempt: Int = 0,
        /** 本地固件已写入、正在等设备重启上线。 */
        val maintenanceRestarting: Boolean = false,
        val presetSyncing: Boolean = false,
        val presetSyncCount: Int? = null,
        val presetSyncFailed: Boolean = false,
    )

    private val _uiState = MutableStateFlow(UiState())
    val uiState: StateFlow<UiState> = _uiState.asStateFlow()

    private var loadJob: Job? = null

    /** 读取设备当前的 MQTT / Hue 配置；地址变化或手动刷新时调用。 */
    fun load(address: String, force: Boolean = false) {
        if (!force && _uiState.value.address == address && !_uiState.value.loadFailed) return
        loadJob?.cancel()
        _uiState.update { it.copy(address = address, loading = true, loadFailed = false) }
        loadJob = viewModelScope.launch {
            val config = runCatching { deviceApiFactory.create(address).getConfig().body }.getOrNull()
            val mqtt = config?.interfaces?.mqtt
            val hue = config?.interfaces?.hue
            val alexa = config?.interfaces?.voiceAssistant
            val ntp = config?.interfaces?.ntp
            _uiState.update {
                it.copy(
                    loading = false,
                    loadFailed = config == null,
                    mqttSaveResult = null,
                    hueSaveResult = null,
                    mqttEnabled = mqtt?.enabled ?: it.mqttEnabled,
                    mqttBroker = mqtt?.broker ?: it.mqttBroker,
                    mqttPort = (mqtt?.port ?: it.mqttPort.toIntOrNull() ?: 1883).toString(),
                    mqttUser = mqtt?.user ?: it.mqttUser,
                    hueEnabled = hue?.enabled ?: it.hueEnabled,
                    hueBridgeIp = hue?.ip?.toIpText() ?: it.hueBridgeIp,
                    hueLightId = (hue?.id ?: it.hueLightId.toIntOrNull() ?: 1).toString(),
                    hueIntervalSec = hue?.iv?.let { formatSeconds(it) } ?: it.hueIntervalSec,
                    alexaEnabled = alexa?.enabled ?: it.alexaEnabled,
                    alexaName = config?.id?.alexaName ?: it.alexaName,
                    espNowEnabled = config?.nw?.espnow ?: it.espNowEnabled,
                    ntpEnabled = ntp?.enabled ?: it.ntpEnabled,
                    ntpHost = ntp?.host ?: it.ntpHost,
                    utcOffsetHours = ntp?.offset?.let { offset ->
                        formatSeconds(offset / 360)
                    } ?: it.utcOffsetHours,
                    timers = config?.timers?.ins ?: it.timers,
                    audioGain = config?.um?.audioReactive?.config?.gain ?: it.audioGain,
                )
            }
        }
    }

    fun updateMqttEnabled(enabled: Boolean) {
        _uiState.update { it.copy(mqttEnabled = enabled, mqttSaveResult = null) }
    }

    fun updateMqttBroker(value: String) {
        _uiState.update { it.copy(mqttBroker = value, mqttSaveResult = null) }
    }

    fun updateMqttPort(value: String) {
        _uiState.update { it.copy(mqttPort = value.filter(Char::isDigit), mqttSaveResult = null) }
    }

    fun updateMqttUser(value: String) {
        _uiState.update { it.copy(mqttUser = value, mqttSaveResult = null) }
    }

    fun updateMqttPassword(value: String) {
        _uiState.update { it.copy(mqttPassword = value, mqttSaveResult = null) }
    }

    fun updateHueEnabled(enabled: Boolean) {
        _uiState.update { it.copy(hueEnabled = enabled, hueSaveResult = null) }
    }

    fun updateHueBridgeIp(value: String) {
        _uiState.update { it.copy(hueBridgeIp = value, hueSaveResult = null) }
    }

    fun updateHueLightId(value: String) {
        _uiState.update { it.copy(hueLightId = value.filter(Char::isDigit), hueSaveResult = null) }
    }

    fun updateHueInterval(value: String) {
        val filtered = value.filter { it.isDigit() || it == '.' }
        _uiState.update { it.copy(hueIntervalSec = filtered, hueSaveResult = null) }
    }

    fun saveMqtt() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.mqttSaving) return
        val broker = state.mqttBroker.trim()
        val port = state.mqttPort.toIntOrNull()
        if (state.mqttEnabled && broker.isEmpty()) {
            _uiState.update { it.copy(mqttSaveResult = false) }
            return
        }
        if (port != null && port !in 1..65535) {
            _uiState.update { it.copy(mqttSaveResult = false) }
            return
        }
        _uiState.update { it.copy(mqttSaving = true, mqttSaveResult = null) }
        viewModelScope.launch {
            val mqtt = MqttConfig(
                enabled = state.mqttEnabled,
                broker = broker.ifBlank { null },
                port = port,
                user = state.mqttUser.trim().ifBlank { null },
                password = state.mqttPassword.ifBlank { null },
            )
            val ok = runCatching {
                deviceApiFactory.create(address)
                    .postConfig(WledConfig(interfaces = InterfacesConfig(mqtt = mqtt)))
                    .code in 200..299
            }.getOrDefault(false)
            _uiState.update {
                it.copy(
                    mqttSaving = false,
                    mqttSaveResult = ok,
                    mqttPassword = if (ok) "" else it.mqttPassword,
                )
            }
        }
    }

    fun saveHue() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.hueSaving) return
        val ipText = state.hueBridgeIp.trim()
        val ip = parseIp(ipText)
        // 关闭同步时允许清空桥 IP，只写 enabled=false
        if (state.hueEnabled && ip == null) {
            _uiState.update { it.copy(hueSaveResult = false) }
            return
        }
        val lightId = state.hueLightId.toIntOrNull()?.takeIf { it > 0 } ?: 1
        val seconds = state.hueIntervalSec.toDoubleOrNull()?.takeIf { it > 0 } ?: 2.5
        val interval = (seconds * 10).roundToInt().coerceAtLeast(2)
        _uiState.update { it.copy(hueSaving = true, hueSaveResult = null) }
        viewModelScope.launch {
            val hue = HueConfig(
                enabled = state.hueEnabled,
                id = lightId,
                iv = interval,
                ip = ip,
            )
            val ok = runCatching {
                deviceApiFactory.create(address)
                    .postConfig(WledConfig(interfaces = InterfacesConfig(hue = hue)))
                    .code in 200..299
            }.getOrDefault(false)
            _uiState.update {
                it.copy(hueSaving = false, hueSaveResult = ok, hueIntervalSec = formatSeconds(interval))
            }
        }
    }

    fun updateAlexaEnabled(enabled: Boolean) {
        _uiState.update { it.copy(alexaEnabled = enabled, alexaSaveResult = null) }
    }

    fun updateAlexaName(value: String) {
        _uiState.update { it.copy(alexaName = value, alexaSaveResult = null) }
    }

    fun saveAlexa() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.alexaSaving) return
        val name = state.alexaName.trim()
        if (state.alexaEnabled && name.isEmpty()) {
            _uiState.update { it.copy(alexaSaveResult = false) }
            return
        }
        _uiState.update { it.copy(alexaSaving = true, alexaSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(
                        id = IdentityConfig(alexaName = name.ifBlank { null }),
                        interfaces = InterfacesConfig(
                            voiceAssistant = AlexaConfig(enabled = state.alexaEnabled),
                        ),
                        rb = true,
                    ),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update { it.copy(alexaSaving = false, alexaSaveResult = ok) }
        }
    }

    fun updateApPassword(value: String) {
        _uiState.update { it.copy(apPassword = value, apSaveResult = null) }
    }

    /** 只改热点密码；保存后重启生效，旧密码连接的手机需重新连接。 */
    fun saveApPassword() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.apSaving) return
        val password = state.apPassword
        if (password.length < 8) {
            _uiState.update { it.copy(apSaveResult = false) }
            return
        }
        _uiState.update { it.copy(apSaving = true, apSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(ap = ApConfig(password = password), rb = true),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update {
                it.copy(apSaving = false, apSaveResult = ok, apPassword = if (ok) "" else it.apPassword)
            }
        }
    }

    fun setEspNowEnabled(enabled: Boolean) {
        val address = _uiState.value.address ?: return
        if (_uiState.value.espNowSaving) return
        _uiState.update { it.copy(espNowEnabled = enabled, espNowSaving = true, espNowSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(nw = NetworkConfig(espnow = enabled), rb = true),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update {
                it.copy(
                    espNowSaving = false,
                    espNowSaveResult = ok,
                    espNowEnabled = if (ok) enabled else !enabled,
                )
            }
        }
    }

    fun updateNtpEnabled(enabled: Boolean) {
        _uiState.update { it.copy(ntpEnabled = enabled, ntpSaveResult = null) }
    }

    fun updateNtpHost(value: String) {
        _uiState.update { it.copy(ntpHost = value, ntpSaveResult = null) }
    }

    fun updateUtcOffsetHours(value: String) {
        val filtered = value.filter { it.isDigit() || it == '.' || it == '-' }
        _uiState.update { it.copy(utcOffsetHours = filtered, ntpSaveResult = null) }
    }

    fun saveNtp() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.ntpSaving) return
        val hours = state.utcOffsetHours.toDoubleOrNull()
        if (hours == null || hours !in -12.0..14.0) {
            _uiState.update { it.copy(ntpSaveResult = false) }
            return
        }
        _uiState.update { it.copy(ntpSaving = true, ntpSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(
                        interfaces = InterfacesConfig(
                            ntp = NtpConfig(
                                enabled = state.ntpEnabled,
                                host = state.ntpHost.trim().ifBlank { null },
                                offset = (hours * 3600).roundToInt(),
                            ),
                        ),
                    ),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update { it.copy(ntpSaving = false, ntpSaveResult = ok) }
        }
    }

    fun updateTimers(timers: List<TimerEntry>) {
        _uiState.update { it.copy(timers = timers, timersSaveResult = null) }
    }

    /** 保存日程（时间控制预设/宏）：整表写入 cfg.timers.ins。 */
    fun saveTimers() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.timersSaving) return
        val entries = state.timers.map { timer ->
            TimerEntry(
                enabled = timer.enabled ?: 1,
                hour = (timer.hour ?: 0).coerceIn(0, 23),
                min = (timer.min ?: 0).coerceIn(0, 59),
                macro = (timer.macro ?: 0).coerceIn(0, 250),
                dow = (timer.dow ?: 127).coerceIn(0, 127),
                start = timer.start ?: TimerDate(mon = 1, day = 1),
                end = timer.end ?: TimerDate(mon = 12, day = 31),
            )
        }
        _uiState.update { it.copy(timersSaving = true, timersSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(timers = TimersConfig(ins = entries)),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update { it.copy(timersSaving = false, timersSaveResult = ok, timers = entries) }
        }
    }

    fun updateAudioGain(gain: Int) {
        _uiState.update { it.copy(audioGain = gain.coerceIn(0, 255), audioGainSaveResult = null) }
    }

    /** 音频灵敏度滑杆松手时保存（gain 0-255）。 */
    fun saveAudioGain() {
        val address = _uiState.value.address ?: return
        val state = _uiState.value
        if (state.audioGainSaving) return
        _uiState.update { it.copy(audioGainSaving = true, audioGainSaveResult = null) }
        viewModelScope.launch {
            val ok = runCatching {
                deviceApiFactory.create(address).postConfig(
                    WledConfig(
                        um = UserModsConfig(
                            audioReactive = AudioReactiveConfig(
                                config = AudioGainConfig(gain = state.audioGain),
                            ),
                        ),
                    ),
                ).code in 200..299
            }.getOrDefault(false)
            _uiState.update { it.copy(audioGainSaving = false, audioGainSaveResult = ok) }
        }
    }

    /**
     * 导出备份包：cfg.json + presets.json 打成一个 JSON 文件交给调用方保存。
     * 回调在主线程触发，bytes 为 null 表示失败。
     */
    fun exportBackup(onResult: (ByteArray?) -> Unit) {
        val address = _uiState.value.address ?: run {
            onResult(null)
            return
        }
        if (_uiState.value.maintenanceBusy) return
        _uiState.update { it.copy(maintenanceBusy = true, maintenanceResult = null) }
        viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            val cfg = runCatching { api.downloadFile("cfg.json") }.getOrNull()
            val presets = runCatching { api.downloadFile("presets.json") }.getOrNull()
            val cfgBody = cfg?.body
            val bundle = if (cfgBody != null) {
                val cfgText = cfgBody.decodeToString()
                val presetsText = presets?.body?.decodeToString() ?: "{}"
                "{\"app\":\"LumiIsle\",\"cfg\":$cfgText,\"presets\":$presetsText}"
                    .encodeToByteArray()
            } else {
                null
            }
            _uiState.update { it.copy(maintenanceBusy = false, maintenanceResult = bundle != null) }
            onResult(bundle)
        }
    }

    /**
     * 从备份包恢复：先写 presets.json，再写 cfg.json（写 cfg 会触发设备重启）。
     * 也接受单独的 cfg.json / presets.json 文件内容。
     */
    fun importBackup(bytes: ByteArray) {
        val address = _uiState.value.address ?: return
        if (_uiState.value.maintenanceBusy) return
        _uiState.update { it.copy(maintenanceBusy = true, maintenanceResult = null) }
        viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            val text = bytes.decodeToString()
            val cfgText = extractJsonObject(text, "cfg")
            val presetsText = extractJsonObject(text, "presets")
            var ok = true
            if (presetsText != null) {
                val code = runCatching {
                    api.uploadFile(presetsText.encodeToByteArray(), "presets.json")
                }.getOrNull()?.code
                if (code == null || code !in 200..299) ok = false
            }
            val cfgToWrite = cfgText ?: if (presetsText == null) text else null
            if (cfgToWrite != null) {
                val code = runCatching {
                    api.uploadFile(cfgToWrite.encodeToByteArray(), "cfg.json")
                }.getOrNull()?.code
                if (code == null || code !in 200..299) ok = false
            }
            if (cfgToWrite == null && presetsText == null) ok = false
            _uiState.update { it.copy(maintenanceBusy = false, maintenanceResult = ok) }
        }
    }

    /** 恢复出厂：清空预设与配置后重启，设备回到热点配网状态。 */
    fun factoryReset() {
        val address = _uiState.value.address ?: return
        if (_uiState.value.maintenanceBusy) return
        _uiState.update { it.copy(maintenanceBusy = true, maintenanceResult = null) }
        viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            runCatching { api.uploadFile("{}".encodeToByteArray(), "presets.json") }
            val code = runCatching {
                api.uploadFile("{}".encodeToByteArray(), "cfg.json")
            }.getOrNull()?.code
            val ok = code != null && code in 200..299
            if (ok) runCatching { api.reboot() }
            _uiState.update { it.copy(maintenanceBusy = false, maintenanceResult = ok) }
        }
    }

    /** 本地固件文件上传（离线 OTA 兜底），走固件 POST /update，带进度与重启等待。 */
    fun uploadLocalFirmware(bytes: ByteArray, fileName: String) {
        val address = _uiState.value.address ?: return
        if (_uiState.value.maintenanceBusy) return
        _uiState.update {
            it.copy(
                maintenanceBusy = true,
                maintenanceResult = null,
                maintenanceProgress = 0,
                maintenanceAttempt = 0,
                maintenanceRestarting = false,
            )
        }
        viewModelScope.launch {
            // Local OTA: long timeout + retries, weak links drop mid-upload
            // (the default 30 s client timeout always failed on G01).
            // 先记基线版本/uptime，写入后靠它区分「已重启新固件」与「旧固件还在线」。
            val baseline = deviceInfo(address)
            var written = false
            for (attempt in 1..3) {
                _uiState.update {
                    it.copy(maintenanceProgress = 0, maintenanceAttempt = attempt)
                }
                val code = runCatching {
                    deviceApiFactory.create(address, 180L).updateDevice(bytes, fileName) { sent, total ->
                        val percent = transferPercent(sent, total)
                        if (percent != _uiState.value.maintenanceProgress) {
                            _uiState.update { it.copy(maintenanceProgress = percent) }
                        }
                    }
                }.getOrNull()?.code
                if (code != null && code in 200..299) {
                    written = true
                    break
                }
                // 响应可能在设备重启时丢失：字节已全部发完时，先确认设备
                // 是否已重启（uptime 归零或 vid 变化），是就不要重复写入。
                if ((_uiState.value.maintenanceProgress ?: 0) >= 100 &&
                    hasDeviceRestarted(address, baseline)
                ) {
                    written = true
                    break
                }
                if (attempt < 3) kotlinx.coroutines.delay(3000L)
            }
            if (written) {
                _uiState.update {
                    it.copy(maintenanceProgress = 100, maintenanceRestarting = true)
                }
                // 等设备重启上线（最长 2 分钟）；本地文件版本未知，以能应答为准。
                var waitedMs = 0L
                var back = false
                var sawOffline = false
                while (waitedMs <= 120_000L) {
                    val info = deviceInfo(address)
                    if (info == null) {
                        sawOffline = true
                    } else if (sawOffline || hasDeviceRestarted(address, baseline)) {
                        // 掉线后重新应答，或 uptime/vid 证明已重启
                        back = true
                        break
                    }
                    kotlinx.coroutines.delay(3_000L)
                    waitedMs += 3_000L
                }
                written = back
            }
            _uiState.update {
                it.copy(
                    maintenanceBusy = false,
                    maintenanceResult = written,
                    maintenanceProgress = null,
                    maintenanceAttempt = 0,
                    maintenanceRestarting = false,
                )
            }
        }
    }

    private suspend fun deviceInfo(address: String): ca.cgagnier.wlednativeandroid.model.wledapi.Info? = runCatching {
        deviceApiFactory.create(address, 5L).getInfo().body
    }.getOrNull()

    /** 设备已重启并应答：uptime 小于基线或 vid 变化；无基线时能应答即算回来。 */
    private suspend fun hasDeviceRestarted(
        address: String,
        baseline: ca.cgagnier.wlednativeandroid.model.wledapi.Info?,
    ): Boolean {
        val info = deviceInfo(address) ?: return false
        if (baseline == null) return true
        val uptimeReset = (info.uptime ?: Int.MAX_VALUE) < (baseline.uptime ?: 0)
        val buildChanged = info.buildId != null && baseline.buildId != null &&
            info.buildId != baseline.buildId
        return uptimeReset || buildChanged
    }

    /** 从备份包 JSON 中按括号配平抽取指定键的对象文本。 */
    private fun extractJsonObject(text: String, key: String): String? {
        val keyIndex = text.indexOf("\"$key\"")
        if (keyIndex < 0) return null
        val start = text.indexOf('{', keyIndex)
        if (start < 0) return null
        var depth = 0
        var inString = false
        var escaped = false
        for (i in start until text.length) {
            val c = text[i]
            when {
                escaped -> escaped = false

                c == '\\' && inString -> escaped = true

                c == '"' -> inString = !inString

                !inString && c == '{' -> depth++

                !inString && c == '}' -> {
                    depth--
                    if (depth == 0) return text.substring(start, i + 1)
                }
            }
        }
        return null
    }

    /**
     * 把 APP 收藏同步成设备的 1–9 号预设。
     *
     * 预设内容用固件的 URL 指令写法（`win`）保存，写入时不会改变灯当前状态；
     * HA 的 WLED 集成可以直接在预设下拉里调用，Alexa 也能在设备重启后把
     * 1–9 号预设识别为语音设备。
     */
    fun syncFavoritePresets(address: String, favorites: List<FavoriteEffect>) {
        if (_uiState.value.presetSyncing) return
        val items = favorites
            .sortedByDescending { it.createdAt }
            .take(MAX_FAVORITE_PRESETS)
        _uiState.update {
            it.copy(presetSyncing = true, presetSyncCount = null, presetSyncFailed = false)
        }
        viewModelScope.launch {
            val api = deviceApiFactory.create(address)
            val previousCount = favoritePresetSyncStore.lastCount(address)
            var ok = true

            // 收藏减少时，删除上一次同步多出来的编号；只碰自己写过的范围
            for (id in (items.size + 1)..previousCount) {
                val code = runCatching {
                    api.postJson(JsonPost(deletePresetId = id, verbose = false))
                }.getOrNull()?.code
                if (code != null && code !in 200..299) ok = false
            }

            items.forEachIndexed { index, favorite ->
                val response = runCatching {
                    api.postJson(
                        JsonPost(
                            savePresetId = index + 1,
                            presetName = favorite.effectName.take(32),
                            saveAsCommand = true,
                            command = buildPresetCommand(favorite),
                            verbose = false,
                        ),
                    )
                }.getOrNull()
                if (response == null || response.code !in 200..299) ok = false
            }

            if (ok) {
                favoritePresetSyncStore.setLastCount(address, items.size)
                // Alexa 预设数量在启动时读取，重启一次后即可语音切换这些收藏
                runCatching {
                    api.postConfig(
                        WledConfig(
                            interfaces = InterfacesConfig(
                                voiceAssistant = AlexaConfig(presetCount = items.size),
                            ),
                        ),
                    )
                }
            }

            _uiState.update {
                it.copy(
                    presetSyncing = false,
                    presetSyncCount = items.size,
                    presetSyncFailed = !ok,
                )
            }
        }
    }

    /** 生成 WLED URL 指令，含义：选中 0 号段、开灯（仅当关闭时）、灯效与收藏参数。 */
    private fun buildPresetCommand(favorite: FavoriteEffect): String {
        val params = mutableListOf("SS=0", "T=1", "FX=${favorite.effectId}")
        favorite.speed?.let { params += "SX=$it" }
        favorite.intensity?.let { params += "IX=$it" }
        favorite.palette?.let { params += "FP=$it" }
        favorite.color1?.let { params += "CL=h${it.toHexColor()}" }
        favorite.color2?.let { params += "C2=h${it.toHexColor()}" }
        favorite.color3?.let { params += "C3=h${it.toHexColor()}" }
        return params.joinToString("&")
    }

    private fun Int.toHexColor(): String = (this and 0xFFFFFF).toString(16).uppercase().padStart(6, '0')

    private fun formatSeconds(interval100ms: Int): String {
        val seconds = interval100ms / 10.0
        return if (seconds % 1.0 == 0.0) seconds.toInt().toString() else seconds.toString()
    }

    private fun parseIp(text: String): List<Int>? {
        if (text.isBlank()) return null
        val parts = text.split('.')
        if (parts.size != 4) return null
        val octets = ArrayList<Int>(4)
        for (part in parts) {
            val value = part.toIntOrNull() ?: return null
            if (value !in 0..255) return null
            octets.add(value)
        }
        return octets
    }

    private fun List<Int>.toIpText(): String? = if (size == 4 && all { it in 0..255 }) joinToString(".") else null

    private companion object {
        /** 1–9 号预设会同时暴露给 Alexa 语音，超出部分暂不同步。 */
        const val MAX_FAVORITE_PRESETS = 9
    }
}
