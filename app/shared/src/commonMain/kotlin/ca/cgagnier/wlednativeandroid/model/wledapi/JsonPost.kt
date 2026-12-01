package ca.cgagnier.wlednativeandroid.model.wledapi

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

@Serializable
data class JsonPost(
    @SerialName("on") val isOn: Boolean? = null,
    @SerialName("bri") val brightness: Int? = null,

    // "psave" 把当前状态保存成指定编号的预设；"n" 是预设名称。
    // 仅在需要把当前灯效固化成开机预设时使用。
    @SerialName("psave") val savePresetId: Int? = null,
    @SerialName("n") val presetName: String? = null,

    // "v" will make the post request return the current state of the device
    // So we can also update the UI while setting values
    @SerialName("v") val verbose: Boolean = true,
)
