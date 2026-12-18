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
        EffectInfo(6, "Running", "追光而跑", EffectCategory.ONE_D, EffectMood.AURORA, 150, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "6"),
        EffectInfo(7, "Dissolve", "星尘溶解", EffectCategory.ONE_D, EffectMood.AURORA, 120, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "7"),
        EffectInfo(9, "Chase", "流光追逐", EffectCategory.ONE_D, EffectMood.AURORA, 150, 180, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "9"),
        EffectInfo(11, "Colorful", "缤纷万象", EffectCategory.ONE_D, EffectMood.AURORA, 120, 180, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "11"),
        EffectInfo(12, "Fireworks", "烟火人间", EffectCategory.ONE_D, EffectMood.AURORA, 160, 200, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "12"),
        EffectInfo(13, "Gradient", "渐变流光", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "13"),
        EffectInfo(14, "Rolling Balls", "滚珠逐光", EffectCategory.ONE_D, EffectMood.AURORA, 120, 128, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "14"),
        EffectInfo(15, "Fairy", "绿野迷踪", EffectCategory.ONE_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "15"),
        EffectInfo(16, "Image", "自定义图片", EffectCategory.ART, EffectMood.TEXT, 0, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, null, hidden = true),
        EffectInfo(17, "Juggle", "抛光弄影", EffectCategory.ONE_D, EffectMood.AURORA, 120, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "17"),
        EffectInfo(18, "Colorwaves", "彩浪翻涌", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "18"),
        EffectInfo(21, "Meteor", "流星赶月", EffectCategory.ONE_D, EffectMood.AURORA, 150, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "21"),
        EffectInfo(22, "Railway", "铁轨流光", EffectCategory.ONE_D, EffectMood.AURORA, 130, 128, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "22"),
        EffectInfo(23, "Ripple", "涟漪轻漾", EffectCategory.ONE_D, EffectMood.AURORA, 100, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, "23"),
        EffectInfo(24, "Glitter", "碎钻微光", EffectCategory.ONE_D, EffectMood.AURORA, 140, 180, "Color 1", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "24"),
        EffectInfo(27, "Crazy Bees", "疯狂蜜蜂", EffectCategory.TWO_D, EffectMood.AURORA, 130, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "27"),
        EffectInfo(28, "Ghost Rider", "幽影骑士", EffectCategory.TWO_D, EffectMood.AURORA, 120, 170, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "28"),
        EffectInfo(30, "Scrolling Text", "动态字幕", EffectCategory.ART, EffectMood.AURORA, 120, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), true, null, hidden = true),
        EffectInfo(31, "Distortion Waves", "扭曲波纹", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "31"),
        EffectInfo(32, "Soap", "皂泡幻影", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "32"),
        EffectInfo(33, "Octopus", "八爪流光", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "33"),
        EffectInfo(34, "Waving Cell", "波动细胞", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "34"),
        EffectInfo(35, "Pixelwave", "像素涟漪", EffectCategory.ONE_D, EffectMood.AURORA, 130, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "35"),
        EffectInfo(39, "Plasmoid", "等离子团", EffectCategory.ONE_D, EffectMood.AURORA, 120, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "39"),
        EffectInfo(40, "Puddles", "声波水洼", EffectCategory.ONE_D, EffectMood.MUSIC, 110, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "40"),
        EffectInfo(41, "Waterfall", "声瀑流泉", EffectCategory.ONE_D, EffectMood.MUSIC, 150, 180, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "41"),
        EffectInfo(42, "Freqpixels", "频谱像素", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 180, "Default", listOf(0x00F5FF, 0x1E78FF, 0xAF28FF), false, "42"),
        EffectInfo(43, "Noisefire", "噪声之火", EffectCategory.ONE_D, EffectMood.MUSIC, 120, 180, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "43"),
        EffectInfo(45, "Noise2D", "二维噪声", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "45"),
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
        EffectInfo(61, "Swirl", "流光旋涡", EffectCategory.TWO_D, EffectMood.AURORA, 120, 160, "Ocean", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "61"),
        EffectInfo(63, "Frizzles", "蜷曲星火", EffectCategory.TWO_D, EffectMood.AURORA, 150, 190, "Fire", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "63"),
        EffectInfo(64, "Flow Stripe", "流光条纹", EffectCategory.ONE_D, EffectMood.AURORA, 140, 160, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "64"),
        EffectInfo(67, "DNA Spiral", "基因螺旋", EffectCategory.TWO_D, EffectMood.AURORA, 100, 160, "Aurora", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "67"),
        EffectInfo(68, "Black Hole", "黑洞引力", EffectCategory.TWO_D, EffectMood.AURORA, 90, 170, "Magenta", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "68"),
        EffectInfo(69, "Rocktaves", "摇滚音阶", EffectCategory.ONE_D, EffectMood.MUSIC, 128, 180, "Rainbow", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "69"),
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
        EffectInfo(85, "Cyl Neon Vortex", "霓虹流光旋涡", EffectCategory.TWO_D, EffectMood.AURORA, 110, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "85"),
        EffectInfo(86, "Cyl Lava Lamp", "日落熔岩灯", EffectCategory.TWO_D, EffectMood.AURORA, 70, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "86"),
        EffectInfo(87, "Cyl Cyber Rings", "赛博脉冲光环", EffectCategory.TWO_D, EffectMood.AURORA, 120, 130, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "87"),
        EffectInfo(88, "Cyl Sunrise Halo", "晨曦破晓渐变", EffectCategory.TWO_D, EffectMood.AURORA, 50, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "88"),
        EffectInfo(89, "Cyl Ocean Wave", "海浪极光幕", EffectCategory.TWO_D, EffectMood.AURORA, 90, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "89"),
        EffectInfo(90, "Cyl Double Helix", "双螺旋星轨", EffectCategory.TWO_D, EffectMood.AURORA, 100, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "90"),
        EffectInfo(91, "Cyl Hourglass", "沙漏流金", EffectCategory.TWO_D, EffectMood.AURORA, 90, 128, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "91"),
        EffectInfo(92, "Cyl Lighthouse", "灯塔探照扫光", EffectCategory.TWO_D, EffectMood.AURORA, 85, 110, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "92"),
        EffectInfo(93, "Cyl Neon Rain", "霓虹雨瀑", EffectCategory.TWO_D, EffectMood.AURORA, 130, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "93"),
        EffectInfo(94, "Cyl Sonic Tornado", "音波能量柱", EffectCategory.TWO_D, EffectMood.MUSIC, 110, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "94"),
        EffectInfo(95, "Cyl Boba Parade", "啵啵奶茶派对", EffectCategory.TWO_D, EffectMood.AURORA, 100, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "95"),
        EffectInfo(96, "Cyl Cloud Pet", "云朵小萌宠", EffectCategory.TWO_D, EffectMood.AURORA, 90, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "96"),
        EffectInfo(97, "Cyl Quantum Lattice", "量子晶格场", EffectCategory.TWO_D, EffectMood.AURORA, 110, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "97"),
        EffectInfo(98, "Cyl Neural Pulse", "神经网络突触", EffectCategory.TWO_D, EffectMood.AURORA, 125, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "98"),
        EffectInfo(99, "Cyl Prism Glass", "液态全息棱镜", EffectCategory.TWO_D, EffectMood.AURORA, 85, 190, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "99"),
        EffectInfo(100, "Cyl Jelly Bounce", "果冻蹦蹦糖", EffectCategory.TWO_D, EffectMood.MUSIC, 130, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "100"),
        EffectInfo(101, "Cyl Cat Ears EQ", "猫耳音浪舞", EffectCategory.TWO_D, EffectMood.MUSIC, 110, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "101"),
        EffectInfo(102, "Cyl Warp Drive", "曲率跃迁引擎", EffectCategory.TWO_D, EffectMood.MUSIC, 125, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "102"),
        EffectInfo(103, "Cyl Holo HUD", "全息雷达扫描", EffectCategory.TWO_D, EffectMood.MUSIC, 115, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "103"),
        EffectInfo(104, "Cyl Cyber Equator", "超导赤道共振", EffectCategory.TWO_D, EffectMood.MUSIC, 120, 185, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "104"),
        EffectInfo(105, "Cyl Turing Coral", "反应扩散珊瑚", EffectCategory.TWO_D, EffectMood.AURORA, 128, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "105"),
        EffectInfo(106, "Cyl Fluid Smoke", "旋涡星云流体", EffectCategory.TWO_D, EffectMood.AURORA, 120, 170, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "106"),
        EffectInfo(107, "Cyl 3D Mobius", "3D 莫比乌斯星环", EffectCategory.TWO_D, EffectMood.AURORA, 105, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "107"),
        EffectInfo(108, "Cyl Wave PDE", "实时波动方程涟漪", EffectCategory.TWO_D, EffectMood.MUSIC, 120, 185, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "108"),
        EffectInfo(109, "Cyl Ferrofluid", "音频磁流体尖峰", EffectCategory.TWO_D, EffectMood.MUSIC, 115, 185, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "109"),
        EffectInfo(110, "Cyl Gravity Well", "星际引力井轨道", EffectCategory.TWO_D, EffectMood.MUSIC, 120, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "110"),
        EffectInfo(111, "Cyl Firefly Sync", "仲夏萤火虫同步", EffectCategory.TWO_D, EffectMood.AURORA, 90, 185, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "111"),
        EffectInfo(112, "Cyl Petal Snow", "樱吹雪·暴风积雪", EffectCategory.TWO_D, EffectMood.AURORA, 110, 150, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "112"),
        EffectInfo(113, "Cyl Jellyfish", "深海发光水母", EffectCategory.TWO_D, EffectMood.AURORA, 85, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "113"),
        EffectInfo(114, "Cyl Hoarfrost", "冰霜结晶与融化", EffectCategory.TWO_D, EffectMood.AURORA, 110, 160, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "114"),
        EffectInfo(115, "Cyl Opal Sunbeam", "欧泊珠光·暖阳壁炉", EffectCategory.TWO_D, EffectMood.AURORA, 55, 170, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "115"),
        EffectInfo(116, "Cyl Champagne", "香槟气泡塔", EffectCategory.TWO_D, EffectMood.AURORA, 115, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "116"),
        EffectInfo(117, "Cyl Paint Pour", "流体颜料倾倒", EffectCategory.TWO_D, EffectMood.AURORA, 110, 170, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "117"),
        EffectInfo(118, "Cyl Tetris 360", "360° 自动俄罗斯方块", EffectCategory.TWO_D, EffectMood.AURORA, 145, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "118"),
        EffectInfo(119, "Cyl Storm Lightning", "柱面分叉闪电风暴", EffectCategory.TWO_D, EffectMood.MUSIC, 125, 180, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "119"),
        EffectInfo(120, "Cyl Dandelion", "蒲公英音浪", EffectCategory.TWO_D, EffectMood.MUSIC, 105, 185, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "120"),
        EffectInfo(121, "Cyl Sound Paint", "声控颜料泼溅", EffectCategory.TWO_D, EffectMood.MUSIC, 125, 190, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "121"),
        EffectInfo(122, "Cyl Wall Wash", "靠墙双面洗墙模式", EffectCategory.TWO_D, EffectMood.AURORA, 75, 140, "Default", listOf(0xFFD9A0, 0x7FE7FF, 0xFF7AC8), false, "122"),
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
