package ca.cgagnier.wlednativeandroid.ui.effects

/**
 * 精选灯效配方声明数据表。
 *
 * 本文件只放配方数据（速度/强度/渐变色本身就是数据），运行时反查与解析逻辑在
 * [CuratedEffects]，逻辑文件不受 MagicNumber 豁免。
 *
 * 配方声明用固件的**英文名**指定灯效与调色板，运行时反查 id。
 */
internal val CuratedEffectSpecs: List<CuratedEffectSpec> = listOf(
    // ── 幻彩极光 ──────────────────────────────────────────────
    CuratedEffectSpec(
        effectName = "Polar Lights",
        paletteName = "Aurora",
        speed = 95,
        intensity = 150,
        title = "极地漫游",
        tagline = "Arctic Tour",
        gradient = listOf(0x1DE9B6, 0x651FFF),
    ),

    // 光屿的招牌灯效：固件自带的「极光之舞」（按英文名反查，槽位变化自动跟随）。
    // 调色板给 Aurora 只是因为它自带完整渐变、不依赖调色板，留一个不冲突的默认值。
    CuratedEffectSpec(
        effectName = "极光之舞",
        paletteName = "Aurora",
        speed = 115,
        intensity = 140,
        title = "极光之舞",
        tagline = "Aurora Dance",
        gradient = listOf(0x00F5FF, 0xAF28FF),
    ),

    // ── 动态字幕 ──────────────────────────────────────────────
    CuratedEffectSpec(
        effectName = "Scrolling Text",
        paletteName = "Default",
        speed = 120,
        intensity = 128,
        title = "极客弹幕",
        tagline = "Scrolling Text",
        gradient = listOf(0x00E676, 0x00B0FF),
    ),

    // ── 温馨慢节奏 ────────────────────────────────────────────
    CuratedEffectSpec(
        effectName = "Breathe",
        paletteName = "Color 1",
        speed = 45,
        intensity = 60,
        title = "暖阳呼吸",
        tagline = "Warm Breath",
        gradient = listOf(0xFF8A65, 0x4E342E),
    ),
)
