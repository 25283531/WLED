package ca.cgagnier.wlednativeandroid.ui.settings

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.model.FavoriteEffect
import ca.cgagnier.wlednativeandroid.model.wledapi.AlexaConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.HueConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.InterfacesConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.JsonPost
import ca.cgagnier.wlednativeandroid.model.wledapi.MqttConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.WledConfig
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import kotlin.math.roundToInt
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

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

    private fun Int.toHexColor(): String =
        (this and 0xFFFFFF).toString(16).uppercase().padStart(6, '0')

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

    private fun List<Int>.toIpText(): String? =
        if (size == 4 && all { it in 0..255 }) joinToString(".") else null

    private companion object {
        /** 1–9 号预设会同时暴露给 Alexa 语音，超出部分暂不同步。 */
        const val MAX_FAVORITE_PRESETS = 9
    }
}
