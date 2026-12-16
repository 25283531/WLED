package ca.cgagnier.wlednativeandroid.model.wledapi

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

@Serializable
data class JsonPost(
    @SerialName("on") val isOn: Boolean? = null,

    // "lumiProvision" 让 G01 固件重新打开蓝牙配网窗口（App 重新配网入口）。
    @SerialName("lumiProvision") val lumiProvision: Boolean? = null,
    @SerialName("bri") val brightness: Int? = null,

    // "psave" 把当前状态保存成指定编号的预设；"n" 是预设名称。
    // 仅在需要把当前灯效固化成开机预设时使用。
    @SerialName("psave") val savePresetId: Int? = null,
    @SerialName("n") val presetName: String? = null,

    // "o" + "win"：把 win 里的 URL 指令原样保存成预设，不改变灯当前状态。
    // 用于把 APP 收藏静默同步为设备预设（HA / Alexa 可直接调用）。
    @SerialName("o") val saveAsCommand: Boolean? = null,
    @SerialName("win") val command: String? = null,

    // "pdel" 删除指定编号的预设。
    @SerialName("pdel") val deletePresetId: Int? = null,

    // "v" will make the post request return the current state of the device
    // So we can also update the UI while setting values
    @SerialName("v") val verbose: Boolean = true,
)
