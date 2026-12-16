package ca.cgagnier.wlednativeandroid.model.wledapi

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

/**
 * `GET/POST /json/cfg` 中 App 会用到的片段。
 *
 * 固件把 POST 上来的 JSON 合并进 cfg.json（只覆盖请求里出现的键），所以这里只声明
 * 需要读写的那几段，其余字段交给 `ignoreUnknownKeys` 忽略，不会误删设备上的其它配置。
 */
@Serializable
data class WledConfig(
    val id: IdentityConfig? = null,
    val nw: NetworkConfig? = null,
    val ap: ApConfig? = null,
    val timers: TimersConfig? = null,
    val def: BootConfig? = null,
    val um: UserModsConfig? = null,
    /** `cfg.if`：Alexa / MQTT / Hue 等对外接口配置。 */
    @SerialName("if")
    val interfaces: InterfacesConfig? = null,
    /** 只写字段：true 表示保存后立刻重启，WiFi 变更需要它才会生效。 */
    val rb: Boolean? = null,
)

@Serializable
data class IdentityConfig(
    /** Alexa 调用名（`cfg.id.inv`）。 */
    @SerialName("inv")
    val alexaName: String? = null,
)

@Serializable
data class NetworkConfig(
    /** 固件保存的客户端网络列表，`ins[0]` 是当前生效的那一条。 */
    val ins: List<WifiEntry>? = null,
    /** ESP-NOW 通道开关（`cfg.nw.espnow`）。 */
    val espnow: Boolean? = null,
)

/** `cfg.ap`：只开放热点密码修改，其余 AP 参数写死固件默认值。 */
@Serializable
data class ApConfig(
    /** 写入时用 `psk`；回读只给 `pskl`（长度），不回传明文。 */
    @SerialName("psk")
    val password: String? = null,
    @SerialName("pskl")
    val passwordLength: Int? = null,
)

/** `cfg.timers`：日程（时间控制预设/宏）。 */
@Serializable
data class TimersConfig(
    val ins: List<TimerEntry>? = null,
)

@Serializable
data class TimerEntry(
    @SerialName("en")
    val enabled: Int? = null,
    val hour: Int? = null,
    val min: Int? = null,
    /** 到点执行的预设/宏编号。 */
    val macro: Int? = null,
    /** 星期掩码：bit0=周日 … bit6=周六，127=每天。 */
    val dow: Int? = null,
    val start: TimerDate? = null,
    val end: TimerDate? = null,
)

@Serializable
data class TimerDate(
    val mon: Int? = null,
    val day: Int? = null,
)

@Serializable
data class WifiEntry(
    val ssid: String? = null,
    val psk: String? = null,
    val bssid: String? = null,
)

@Serializable
data class BootConfig(
    /** 开机加载的预设编号，0 表示不加载预设（走编译期默认灯效）。 */
    @SerialName("ps")
    val presetId: Int? = null,
    /** 上电后是否自动开灯。 */
    @SerialName("on")
    val isOn: Boolean? = null,
    /** 上电后的亮度 0-255。 */
    @SerialName("bri")
    val brightness: Int? = null,
)

/** `cfg.um` 里 App 需要读写的 usermod 片段，其余 usermod 由固件保留。 */
@Serializable
data class UserModsConfig(
    @SerialName("AudioReactive")
    val audioReactive: AudioReactiveConfig? = null,
)

/**
 * 音频反应 usermod 的配置。
 *
 * 来源由两项共同决定：
 * - `sync.mode` 的 bit1 置位 => 只收网络音频（手机 APP 当音源）
 * - `digitalmic.type = 4` => C01 板载 ES7210 麦克风；G01 为模拟麦 `type = 0` + `analogmic.pin = 4`
 */
@Serializable
data class AudioReactiveConfig(
    val enabled: Boolean? = null,
    val digitalmic: DigitalMicConfig? = null,
    val analogmic: AnalogMicConfig? = null,
    val sync: AudioSyncConfig? = null,
    val config: AudioGainConfig? = null,
)

/** 音频反应灵敏度：`cfg.um.AudioReactive.config.gain/squelch`，均为 0-255。 */
@Serializable
data class AudioGainConfig(
    val gain: Int? = null,
    val squelch: Int? = null,
)

@Serializable
@Serializable
data class AnalogMicConfig(
    val pin: Int? = null,
)

@Serializable
data class DigitalMicConfig(
    val type: Int? = null,
    val pin: List<Int>? = null,
)

@Serializable
data class AudioSyncConfig(
    val port: Int? = null,
    val mode: Int? = null,
) {
    val isReceiveMode: Boolean
        get() = (mode ?: 0).and(RECEIVE_MODE_BIT) != 0

    companion object {
        const val RECEIVE_MODE_BIT = 0x02
    }
}

/** `cfg.if`：设备对外接口。字段名沿用固件的短键。 */
@Serializable
data class InterfacesConfig(
    val mqtt: MqttConfig? = null,
    val hue: HueConfig? = null,
    @SerialName("va")
    val voiceAssistant: AlexaConfig? = null,
    val ntp: NtpConfig? = null,
)

/** `cfg.if.ntp`：网络授时与时区，日程依赖它。 */
@Serializable
data class NtpConfig(
    @SerialName("en")
    val enabled: Boolean? = null,
    val host: String? = null,
    /** 固件时区表索引；App 以 UTC 偏移为主，索引原样保留。 */
    val tz: Int? = null,
    /** UTC 偏移秒数（东八区 28800）。 */
    val offset: Int? = null,
)

@Serializable
data class MqttConfig(
    @SerialName("en")
    val enabled: Boolean? = null,
    val broker: String? = null,
    val port: Int? = null,
    val user: String? = null,
    /** 固件读取时使用 `psk`，回读配置时只返回 `pskl`（密码长度），不会回传明文。 */
    @SerialName("psk")
    val password: String? = null,
    @SerialName("cid")
    val clientId: String? = null,
    @SerialName("rtn")
    val retain: Boolean? = null,
)

@Serializable
data class HueConfig(
    @SerialName("en")
    val enabled: Boolean? = null,
    /** 要同步的 Hue 灯 ID。 */
    val id: Int? = null,
    /** 轮询间隔，单位为 100ms；固件要求 >= 2。 */
    val iv: Int? = null,
    /** Bridge IPv4，固件以 4 字节数组保存。 */
    val ip: List<Int>? = null,
)

@Serializable
data class AlexaConfig(
    @SerialName("alexa")
    val enabled: Boolean? = null,
    @SerialName("p")
    val presetCount: Int? = null,
)
