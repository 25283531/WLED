package ca.cgagnier.wlednativeandroid.ui.effects

import androidx.annotation.StringRes
import ca.cgagnier.wlednativeandroid.model.wledapi.Segment
import kotlin.math.abs

/**
 * 频谱像素（固件灯效 `Freqpixels`）的四色配色模板。
 *
 * 只用于 App 侧：选中模板时把 4 个颜色写进设备，不依赖固件的调色板编号。
 * 这样既能让用户从「四色模板」里快速选一套配色，也能逐个调整每个频段的颜色。
 */
data class FourColorPalette(@StringRes val nameRes: Int, val colors: List<Int>)

/**
 * 频谱像素的 4 频段配色约定。
 *
 * WLED 每个 segment 只有 3 个颜色槽（`col`），第 4 色用 21bit RGB777
 * 打包进 `c1/c2/c3`（`c3` 固件侧只有 5bit）。固件按同样的位序解包，
 * 因此这里必须和固件 `mode_freqpixels()` 的解包方式保持一致。
 */
object FrequencyPixels {
    const val EFFECT_NAME = "Freqpixels"
    const val BAND_COUNT = 4

    private const val SEVEN_BIT_MAX = 127
    private const val MATCH_TOLERANCE = 3
    private const val CHANNEL_MAX = 255
    private const val CHANNEL_MASK = 0xFF
    private const val RED_SHIFT = 16
    private const val GREEN_SHIFT = 8
    private const val BYTE_SHIFT = 8
    private const val TWO_BYTE_SHIFT = 16
    private const val BAND4_RED_SHIFT = 14
    private const val BAND4_GREEN_SHIFT = 7
    private const val SEVEN_BIT_MASK = 0x7F
    private const val CUSTOM3_MASK = 0x1F
    private const val SEVEN_BIT_EXPAND_SHIFT = 6

    /** 固件效果 id 由灯效目录推导，不在业务代码里写死。 */
    val effectId: Int? get() = EffectCatalog.byName(EFFECT_NAME)?.id

    val palettes: List<FourColorPalette> get() = FrequencyPixelPalettes

    /** 当前 segment 的 4 个频段颜色，顺序为低 -> 高。 */
    fun currentColors(segment: Segment?): List<Int> {
        val slots = segment?.colors.orEmpty()
        return listOf(
            slots.getOrNull(0)?.packRgb() ?: 0,
            slots.getOrNull(1)?.packRgb() ?: 0,
            slots.getOrNull(2)?.packRgb() ?: 0,
            unpackBand4(segment?.custom1, segment?.custom2, segment?.custom3),
        )
    }

    /** 颜色接近某个模板时返回该模板，用于模板选择器的高亮。 */
    fun matchPalette(colors: List<Int>): FourColorPalette? = palettes.firstOrNull { palette ->
        palette.colors.indices.all { i ->
            val expected = palette.colors[i]
            val actual = colors.getOrElse(i) { 0 }
            channelNear(expected, actual, RED_SHIFT) &&
                channelNear(expected, actual, GREEN_SHIFT) &&
                channelNear(expected, actual, 0)
        }
    }

    /** 第 4 色打包成 `c1/c2/c3`，位序与固件 `mode_freqpixels()` 一致。 */
    fun packBand4(packedRgb: Int): Triple<Int, Int, Int> {
        val value = (toSevenBit((packedRgb shr RED_SHIFT) and CHANNEL_MASK) shl BAND4_RED_SHIFT) or
            (toSevenBit((packedRgb shr GREEN_SHIFT) and CHANNEL_MASK) shl BAND4_GREEN_SHIFT) or
            toSevenBit(packedRgb and CHANNEL_MASK)
        return Triple(
            value and CHANNEL_MASK,
            (value shr BYTE_SHIFT) and CHANNEL_MASK,
            (value shr TWO_BYTE_SHIFT) and CUSTOM3_MASK,
        )
    }

    /** 从 `c1/c2/c3` 还原第 4 色。 */
    fun unpackBand4(custom1: Int?, custom2: Int?, custom3: Int?): Int {
        val value = (custom1 ?: 0) or
            ((custom2 ?: 0) shl BYTE_SHIFT) or
            (((custom3 ?: 0) and CUSTOM3_MASK) shl TWO_BYTE_SHIFT)
        val red = fromSevenBit((value shr BAND4_RED_SHIFT) and SEVEN_BIT_MASK)
        val green = fromSevenBit((value shr BAND4_GREEN_SHIFT) and SEVEN_BIT_MASK)
        val blue = fromSevenBit(value and SEVEN_BIT_MASK)
        return packRgb(red, green, blue)
    }

    private fun toSevenBit(channel: Int): Int =
        (channel.coerceIn(0, CHANNEL_MAX) * SEVEN_BIT_MAX + SEVEN_BIT_MAX) / CHANNEL_MAX

    private fun fromSevenBit(channel: Int): Int = (channel shl 1) or (channel shr SEVEN_BIT_EXPAND_SHIFT)

    private fun channelNear(expected: Int, actual: Int, shift: Int): Boolean {
        val expectedChannel = (expected shr shift) and CHANNEL_MASK
        val actualChannel = (actual shr shift) and CHANNEL_MASK
        return abs(expectedChannel - actualChannel) <= MATCH_TOLERANCE
    }
}
