package ca.cgagnier.wlednativeandroid.ui.effects

import ca.cgagnier.wlednativeandroid.R

/**
 * 频谱像素四色配色模板数据表。
 *
 * 本文件只放模板数据（颜色值本身就是数据），打包/匹配逻辑在 [FrequencyPixels]，
 * 逻辑文件不受 MagicNumber 豁免。
 */
internal val FrequencyPixelPalettes: List<FourColorPalette> = listOf(
    FourColorPalette(
        R.string.isle_freq_palette_aurora,
        listOf(0x00F5FF, 0x1E78FF, 0xAF28FF, 0x3CFFB0),
    ),
    FourColorPalette(
        R.string.isle_freq_palette_lava,
        listOf(0xFF2D00, 0xFF7A00, 0xFFC300, 0xFFF2B0),
    ),
    FourColorPalette(
        R.string.isle_freq_palette_ocean,
        listOf(0x003C78, 0x0074B7, 0x00B4D8, 0x9BE7FF),
    ),
    FourColorPalette(
        R.string.isle_freq_palette_neon,
        listOf(0xFF2E88, 0xFFD400, 0x00F5A0, 0x8A5CFF),
    ),
    FourColorPalette(
        R.string.isle_freq_palette_sunset,
        listOf(0x3A0CA3, 0xF72585, 0xFF7B00, 0xFFD166),
    ),
    FourColorPalette(
        R.string.isle_freq_palette_forest,
        listOf(0x0B3D2E, 0x1F7A4D, 0x5FD068, 0xE2FFB3),
    ),
)
