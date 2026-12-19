package ca.cgagnier.wlednativeandroid.ui.effects

import ca.cgagnier.wlednativeandroid.R

/**
 * 三频呼吸配色模板数据表（默认色 + 三色模板）。
 *
 * 本文件只放模板数据（颜色值本身就是数据），取色/匹配逻辑在 [TriBreath]，
 * 逻辑文件不受 MagicNumber 豁免。
 *
 * 默认色为固件未收到颜色时的回落色：暖橙 / 薄荷 / 亮蓝。
 */
internal val TriBreathDefaultColors = listOf(0xFF7020, 0x30FF90, 0x5080FF)

internal val TriBreathPalettes: List<TriColorPalette> = listOf(
    TriColorPalette(
        R.string.isle_freq_palette_aurora,
        listOf(0x00F5FF, 0x1E78FF, 0xAF28FF),
    ),
    TriColorPalette(
        R.string.isle_freq_palette_lava,
        listOf(0xFF2D00, 0xFF7A00, 0xFFC300),
    ),
    TriColorPalette(
        R.string.isle_freq_palette_ocean,
        listOf(0x003C78, 0x0074B7, 0x9BE7FF),
    ),
    TriColorPalette(
        R.string.isle_freq_palette_neon,
        listOf(0xFF2E88, 0xFFD400, 0x00F5A0),
    ),
    TriColorPalette(
        R.string.isle_freq_palette_sunset,
        listOf(0x3A0CA3, 0xF72585, 0xFFD166),
    ),
    TriColorPalette(
        R.string.isle_freq_palette_forest,
        listOf(0x0B3D2E, 0x1F7A4D, 0xE2FFB3),
    ),
)
