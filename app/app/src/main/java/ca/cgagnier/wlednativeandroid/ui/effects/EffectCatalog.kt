// 由 tools/gen_effect_catalog.py 自动生成，请勿手工编辑。
// 数据源: firmware/effects_enabled.json（idx 即 WLED 运行时 fx 值）
package ca.cgagnier.wlednativeandroid.ui.effects

/** 灯效分类。1D 与 2D 由固件效果类型决定，「字画」是能直接显示用户内容的效果子集。 */
enum class EffectCategory { ONE_D, TWO_D, ART }

/**
 * 律动模式：App 侧的产品分类，对应设备页的律动胶囊与灯效库的 Tab。
 *
 * 固件没有这个概念，分类由 [EffectCatalog] 的 id 白名单决定。
 */
enum class EffectMood { AURORA, MUSIC, TEXT }

/**
 * 一个固件灯效。
 *
 * @property id 运行时 fx 值，可直接写入 `seg.fx`。
 * @property name 固件提供的英文名称（`/json/effects` 同一份数据，此处固化以便离线展示）。
 * @property nameZh 中文显示名；未收录时与 [name] 相同。
 * @property category 见 [EffectCategory]。
 * @property mood 律动胶囊的分组，见 [EffectMood]。
 * @property isPopular 是否列入「常用」。
 * @property preview 预览 GIF 的资源名（assets/effect_previews/<preview>.webp），即效果 id。
 * @property defaultSpeed 点选该灯效时下发的默认速度（0..255）。
 * @property defaultIntensity 点选该灯效时下发的默认强度（0..255）。
 * @property defaultPalette 默认调色板的固件名，运行时经 [PaletteCatalog] 反查 id。
 * @property defaultColors 默认的三个颜色槽，`0xRRGGBB`。
 * @property hidden 为 true 时仅保留 id 映射，不出现在灯效库、筛选与快捷卡片中。
 */
data class EffectInfo(
    val id: Int,
    val name: String,
    val nameZh: String,
    val category: EffectCategory,
    val mood: EffectMood,
    val defaultSpeed: Int,
    val defaultIntensity: Int,
    val defaultPalette: String,
    val defaultColors: List<Int>,
    val isPopular: Boolean,
    val preview: String?,
    val hidden: Boolean = false,
) {
    val hasPreview: Boolean get() = preview != null

    /** 有中文名时优先显示中文，英文名作为副标题。 */
    val hasChineseName: Boolean get() = nameZh != name
}

object EffectCatalog {
    val all: List<EffectInfo> = listOf(
        EffectInfo(0, "Solid", "静谧纯色", EffectCategory.ONE_D, EffectMood.AURORA, 0, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "0"),
        EffectInfo(1, "Blink", "明灭之间", EffectCategory.ONE_D, EffectMood.AURORA, 128, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "1"),
        EffectInfo(2, "Breathe", "暖阳呼吸", EffectCategory.ONE_D, EffectMood.AURORA, 45, 60, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "2"),
        EffectInfo(3, "Colorloop", "流光循环", EffectCategory.ONE_D, EffectMood.AURORA, 100, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "3"),
        EffectInfo(4, "Rainbow", "七彩长虹", EffectCategory.ONE_D, EffectMood.AURORA, 120, 200, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "4"),
        EffectInfo(5, "Theater", "跑马灯", EffectCategory.ONE_D, EffectMood.AURORA, 150, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "5", hidden = true),
        EffectInfo(6, "Running", "追光而跑", EffectCategory.ONE_D, EffectMood.AURORA, 150, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "6"),
        EffectInfo(7, "Dissolve", "星尘溶解", EffectCategory.ONE_D, EffectMood.AURORA, 120, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "7"),
        EffectInfo(8, "Strobe Mega", "疾速频闪", EffectCategory.ONE_D, EffectMood.AURORA, 200, 200, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "8", hidden = true),
        EffectInfo(9, "Chase", "流光追逐", EffectCategory.ONE_D, EffectMood.AURORA, 150, 180, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "9"),
        EffectInfo(10, "Chase Flash Rnd", "乱序惊鸿", EffectCategory.ONE_D, EffectMood.AURORA, 150, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "10", hidden = true),
        EffectInfo(11, "Colorful", "缤纷万象", EffectCategory.ONE_D, EffectMood.AURORA, 120, 180, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "11"),
        EffectInfo(12, "Fireworks", "烟火人间", EffectCategory.ONE_D, EffectMood.AURORA, 160, 200, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "12"),
        EffectInfo(13, "Gradient", "渐变流光", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "13"),
        EffectInfo(14, "Rolling Balls", "滚珠逐光", EffectCategory.ONE_D, EffectMood.AURORA, 120, 128, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "14"),
        EffectInfo(15, "Fairy", "绿野迷踪", EffectCategory.ONE_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "15"),
        EffectInfo(16, "Image", "自定义图片", EffectCategory.ART, EffectMood.TEXT, 0, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "16", hidden = true),
        EffectInfo(17, "Juggle", "抛光弄影", EffectCategory.ONE_D, EffectMood.AURORA, 120, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "17"),
        EffectInfo(18, "Colorwaves", "彩浪翻涌", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "18"),
        EffectInfo(19, "Noise 4", "雾海浮光", EffectCategory.ONE_D, EffectMood.AURORA, 90, 150, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "19", hidden = true),
        EffectInfo(20, "Colortwinkles", "彩屑星闪", EffectCategory.ONE_D, EffectMood.AURORA, 100, 150, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "20", hidden = true),
        EffectInfo(21, "Meteor", "流星赶月", EffectCategory.ONE_D, EffectMood.AURORA, 150, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "21"),
        EffectInfo(22, "Railway", "铁轨流光", EffectCategory.ONE_D, EffectMood.AURORA, 130, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "22"),
        EffectInfo(23, "Ripple", "涟漪轻漾", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "23"),
        EffectInfo(24, "Glitter", "碎钻微光", EffectCategory.ONE_D, EffectMood.AURORA, 140, 180, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "24"),
        EffectInfo(25, "Fireworks Starburst", "星芒逐夜", EffectCategory.ONE_D, EffectMood.AURORA, 160, 200, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "25", hidden = true),
        EffectInfo(26, "Sunrise", "晨曦初露", EffectCategory.ONE_D, EffectMood.AURORA, 80, 150, "Sunset", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "26", hidden = true),
        EffectInfo(27, "Crazy Bees", "疯狂蜜蜂", EffectCategory.TWO_D, EffectMood.AURORA, 130, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "27"),
        EffectInfo(28, "Ghost Rider", "幽影骑士", EffectCategory.TWO_D, EffectMood.AURORA, 120, 170, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "28"),
        EffectInfo(29, "Blobs", "灵团浮游", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "29", hidden = true),
        EffectInfo(30, "Scrolling Text", "动态字幕", EffectCategory.ART, EffectMood.AURORA, 120, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "30", hidden = true),
        EffectInfo(31, "Distortion Waves", "扭曲波纹", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "31"),
        EffectInfo(32, "Soap", "皂泡幻影", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "32"),
        EffectInfo(33, "Octopus", "八爪流光", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "33"),
        EffectInfo(34, "Waving Cell", "波动细胞", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "34"),
        EffectInfo(35, "Pixelwave", "像素涟漪", EffectCategory.ONE_D, EffectMood.AURORA, 130, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "35"),
        EffectInfo(36, "Juggles", "流光飞舞", EffectCategory.ONE_D, EffectMood.AURORA, 120, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "36", hidden = true),
        EffectInfo(37, "Matripix", "像素星河", EffectCategory.ONE_D, EffectMood.AURORA, 140, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "37", hidden = true),
        EffectInfo(38, "Gravimeter", "声压浮标", EffectCategory.ONE_D, EffectMood.MUSIC, 150, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "38", hidden = true),
        EffectInfo(39, "Plasmoid", "等离子团", EffectCategory.ONE_D, EffectMood.AURORA, 120, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "39"),
        EffectInfo(40, "Puddles", "声波水洼", EffectCategory.ONE_D, EffectMood.MUSIC, 110, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "40"),
        EffectInfo(41, "Waterfall", "声瀑流泉", EffectCategory.ONE_D, EffectMood.MUSIC, 150, 180, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "41"),
        EffectInfo(42, "Freqpixels", "频谱像素", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 180, "Default", listOf(0x00F5FF, 0x1E78FF, 0xAF28FF), false, "42"),
        EffectInfo(43, "Noisefire", "噪声之火", EffectCategory.ONE_D, EffectMood.MUSIC, 120, 180, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "43"),
        EffectInfo(44, "Noisemove", "声随影动", EffectCategory.ONE_D, EffectMood.MUSIC, 110, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "44", hidden = true),
        EffectInfo(45, "Noise2D", "二维噪声", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "45"),
        EffectInfo(46, "DNA", "基因链", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "46", hidden = true),
        EffectInfo(47, "Matrix", "数字雨", EffectCategory.TWO_D, EffectMood.AURORA, 130, 170, "Forest", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "47"),
        EffectInfo(48, "Metaballs", "融球幻境", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Lava", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "48"),
        EffectInfo(49, "Gravcenter", "声压重心", EffectCategory.ONE_D, EffectMood.MUSIC, 150, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "49"),
        EffectInfo(50, "Funky Plank", "律动光板", EffectCategory.TWO_D, EffectMood.MUSIC, 140, 180, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "50"),
        EffectInfo(51, "Pulser", "脉冲心跳", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "51"),
        EffectInfo(52, "Blurz", "朦胧幻影", EffectCategory.ONE_D, EffectMood.MUSIC, 120, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "52"),
        EffectInfo(53, "Drift", "星云漂移", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "53"),
        EffectInfo(54, "Waverly", "声之波纹", EffectCategory.TWO_D, EffectMood.MUSIC, 110, 160, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "54"),
        EffectInfo(55, "Sun Radiation", "日冕辐射", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "55"),
        EffectInfo(56, "Colored Bursts", "彩光迸发", EffectCategory.TWO_D, EffectMood.AURORA, 140, 190, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "56"),
        EffectInfo(57, "Julia", "朱莉娅集", EffectCategory.TWO_D, EffectMood.AURORA, 90, 160, "Magenta", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "57"),
        EffectInfo(58, "Game Of Life", "生命游戏", EffectCategory.TWO_D, EffectMood.AURORA, 120, 150, "Forest", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "58", hidden = true),
        EffectInfo(59, "Tartan", "格纹呢喃", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "59", hidden = true),
        EffectInfo(60, "Polar Lights", "极地漫游", EffectCategory.TWO_D, EffectMood.AURORA, 95, 150, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "60", hidden = true),
        EffectInfo(61, "Swirl", "流光旋涡", EffectCategory.TWO_D, EffectMood.AURORA, 120, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "61"),
        EffectInfo(62, "Lissajous", "李萨如曲线", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "62", hidden = true),
        EffectInfo(63, "Frizzles", "蜷曲星火", EffectCategory.TWO_D, EffectMood.AURORA, 150, 190, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "63"),
        EffectInfo(64, "Flow Stripe", "流光条纹", EffectCategory.ONE_D, EffectMood.AURORA, 140, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "64"),
        EffectInfo(65, "Hiphotic", "催眠漩涡", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "65", hidden = true),
        EffectInfo(66, "Sindots", "正弦光点", EffectCategory.TWO_D, EffectMood.AURORA, 120, 150, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "66", hidden = true),
        EffectInfo(67, "DNA Spiral", "基因螺旋", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "67"),
        EffectInfo(68, "Black Hole", "黑洞引力", EffectCategory.TWO_D, EffectMood.AURORA, 90, 170, "Magenta", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "68"),
        EffectInfo(69, "Rocktaves", "摇滚音阶", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 180, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "69"),
        EffectInfo(70, "PS Fuzzy Noise", "朦胧噪声", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "70", hidden = true),
        EffectInfo(71, "PS Box", "光盒", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "71", hidden = true),
        EffectInfo(72, "PS Attractor", "粒子吸引子", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "72", hidden = true),
        EffectInfo(73, "PS GEQ 1D", "线型频谱", EffectCategory.TWO_D, EffectMood.MUSIC, 128, 190, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "73", hidden = true),
        EffectInfo(74, "Color Clouds", "彩云", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "74"),
        EffectInfo(75, "极光之舞", "极光之舞", EffectCategory.TWO_D, EffectMood.AURORA, 115, 140, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "75"),
        EffectInfo(76, "Lumi Forest", "林间萤光", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Forest", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "76"),
        EffectInfo(77, "Lumi Caustics", "深海波光", EffectCategory.TWO_D, EffectMood.AURORA, 90, 150, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "77"),
        EffectInfo(78, "Stage Light", "舞台灯", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 192, "Colors Only", listOf(0xFFFFFF, 0xFFFFFF, 0xFFFFFF), false, "78"),
        EffectInfo(79, "Tri-band Breath", "三频呼吸", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 160, "Colors Only", listOf(0xFF7020, 0x30FF90, 0x5080FF), false, "79"),
        EffectInfo(80, "Audio Spiral", "音律螺旋", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 150, "Colors Only", listOf(0xF56E0F, 0x1491FF, 0xFFFFFF), false, "80"),
        EffectInfo(81, "Sonic Pulse", "声波脉冲", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 160, "Colors Only", listOf(0x2060FF, 0x00E5FF, 0x66FFFF), false, "81"),
        EffectInfo(82, "Bass Lava", "低频熔岩", EffectCategory.ONE_D, EffectMood.MUSIC, 100, 160, "Colors Only", listOf(0xFFA523, 0xA50E1C, 0x1A083A), false, "82"),
        EffectInfo(83, "Spectrum Lamp", "频谱灯", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 170, "Colors Only", listOf(0xFF4020, 0x20FF80, 0x4060FF), false, "83"),
        EffectInfo(84, "Audio Solution", "音律溶液", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 160, "Colors Only", listOf(0x00F5FF, 0xF5A623, 0x1A083A), false, "84"),
        EffectInfo(85, "Cyl Neon Vortex", "霓虹流光旋涡", EffectCategory.TWO_D, EffectMood.AURORA, 110, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(86, "Cyl Lava Lamp", "日落熔岩灯", EffectCategory.TWO_D, EffectMood.AURORA, 70, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(87, "Cyl Cyber Rings", "赛博脉冲光环", EffectCategory.TWO_D, EffectMood.AURORA, 120, 130, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(88, "Cyl Sunrise Halo", "晨曦破晓渐变", EffectCategory.TWO_D, EffectMood.AURORA, 50, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(89, "Cyl Ocean Wave", "海浪极光幕", EffectCategory.TWO_D, EffectMood.AURORA, 90, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(90, "Cyl Double Helix", "双螺旋星轨", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(91, "Cyl Hourglass", "沙漏流金", EffectCategory.TWO_D, EffectMood.AURORA, 90, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(92, "Cyl Lighthouse", "灯塔探照扫光", EffectCategory.TWO_D, EffectMood.AURORA, 85, 110, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(93, "Cyl Neon Rain", "霓虹雨瀑", EffectCategory.TWO_D, EffectMood.AURORA, 130, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
        EffectInfo(94, "Cyl Sonic Tornado", "音波能量柱", EffectCategory.TWO_D, EffectMood.MUSIC, 110, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, null),
    )

    private val byId: Map<Int, EffectInfo> = all.associateBy { it.id }

    fun find(id: Int?): EffectInfo? = id?.let { byId[it] }

    fun nameOf(id: Int?): String? = find(id)?.name

    /** 按固件英文名反查灯效。业务代码不写死 id —— 固件插入新效果后 id 会整体前移。 */
    fun byName(name: String): EffectInfo? = all.firstOrNull { it.name == name.trim() }

    /** 灯效库、筛选与快捷卡片只展示可见项；hidden 仅用于按名反查 id。 */
    val visible: List<EffectInfo> = all.filter { !it.hidden }

    val popular: List<EffectInfo> = visible.filter { it.isPopular }

    fun byCategory(category: EffectCategory): List<EffectInfo> = visible.filter { it.category == category }

    fun byMood(mood: EffectMood): List<EffectInfo> = visible.filter { it.mood == mood }
}
