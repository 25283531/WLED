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
 * @property preview 预览 GIF 的资源名（assets/effect_previews/<preview>.gif），即效果 id。
 * @property hidden 为 true 时仅保留 id 映射，不出现在灯效库、筛选与快捷卡片中。
 */
data class EffectInfo(
    val id: Int,
    val name: String,
    val nameZh: String,
    val category: EffectCategory,
    val mood: EffectMood,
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
        EffectInfo(0, "Solid", "纯色", EffectCategory.ONE_D, EffectMood.AURORA, false, "0"),
        EffectInfo(1, "Blink", "明灭", EffectCategory.ONE_D, EffectMood.AURORA, true, "1"),
        EffectInfo(2, "Breathe", "呼吸", EffectCategory.ONE_D, EffectMood.AURORA, true, "2"),
        EffectInfo(3, "Colorloop", "循环彩", EffectCategory.ONE_D, EffectMood.AURORA, true, "3"),
        EffectInfo(4, "Rainbow", "七彩流光", EffectCategory.ONE_D, EffectMood.AURORA, true, "4"),
        EffectInfo(5, "Theater", "跑马灯", EffectCategory.ONE_D, EffectMood.AURORA, false, "5"),
        EffectInfo(6, "Running", "跑马灯 2", EffectCategory.ONE_D, EffectMood.AURORA, false, "6"),
        EffectInfo(7, "Dissolve", "溶解", EffectCategory.ONE_D, EffectMood.AURORA, false, "7"),
        EffectInfo(8, "Strobe Mega", "疾速频闪", EffectCategory.ONE_D, EffectMood.AURORA, false, "8"),
        EffectInfo(9, "Chase", "追逐", EffectCategory.ONE_D, EffectMood.AURORA, true, "9"),
        EffectInfo(10, "Chase Flash Rnd", "乱序追闪", EffectCategory.ONE_D, EffectMood.AURORA, false, "10"),
        EffectInfo(11, "Colorful", "缤纷", EffectCategory.ONE_D, EffectMood.AURORA, false, "11"),
        EffectInfo(12, "Fireworks", "焰火", EffectCategory.ONE_D, EffectMood.AURORA, true, "12"),
        EffectInfo(13, "Gradient", "渐变", EffectCategory.ONE_D, EffectMood.AURORA, false, "13"),
        EffectInfo(14, "Rolling Balls", "逐光者", EffectCategory.ONE_D, EffectMood.AURORA, false, "14"),
        EffectInfo(15, "Fairy", "绿野迷踪", EffectCategory.ONE_D, EffectMood.AURORA, false, "15"),
        EffectInfo(16, "Image", "自定义图片", EffectCategory.ART, EffectMood.TEXT, true, "16", hidden = true),
        EffectInfo(17, "Juggle", "抛球", EffectCategory.ONE_D, EffectMood.AURORA, false, "17"),
        EffectInfo(18, "Colorwaves", "色浪", EffectCategory.ONE_D, EffectMood.AURORA, false, "18"),
        EffectInfo(19, "Noise 4", "噪声 IV", EffectCategory.ONE_D, EffectMood.AURORA, false, "19"),
        EffectInfo(20, "Colortwinkles", "彩屑闪烁", EffectCategory.ONE_D, EffectMood.AURORA, false, "20"),
        EffectInfo(21, "Meteor", "流星", EffectCategory.ONE_D, EffectMood.AURORA, true, "21"),
        EffectInfo(22, "Railway", "平行线", EffectCategory.ONE_D, EffectMood.AURORA, false, "22"),
        EffectInfo(23, "Ripple", "涟漪", EffectCategory.ONE_D, EffectMood.AURORA, true, "23"),
        EffectInfo(24, "Glitter", "碎钻", EffectCategory.ONE_D, EffectMood.AURORA, false, "24"),
        EffectInfo(25, "Fireworks Starburst", "逐光", EffectCategory.ONE_D, EffectMood.AURORA, false, "25"),
        EffectInfo(26, "Sunrise", "光影之舞", EffectCategory.ONE_D, EffectMood.AURORA, false, "26"),
        EffectInfo(27, "Crazy Bees", "疯狂蜜蜂", EffectCategory.TWO_D, EffectMood.AURORA, false, "27"),
        EffectInfo(28, "Ghost Rider", "恶灵骑士", EffectCategory.TWO_D, EffectMood.AURORA, false, "28"),
        EffectInfo(29, "Blobs", "团块", EffectCategory.TWO_D, EffectMood.AURORA, false, "29"),
        EffectInfo(30, "Scrolling Text", "动态字幕", EffectCategory.ART, EffectMood.AURORA, true, "30", hidden = true),
        EffectInfo(31, "Distortion Waves", "扭曲波", EffectCategory.TWO_D, EffectMood.AURORA, false, "31"),
        EffectInfo(32, "Soap", "皂泡", EffectCategory.TWO_D, EffectMood.AURORA, false, "32"),
        EffectInfo(33, "Octopus", "章鱼", EffectCategory.TWO_D, EffectMood.AURORA, false, "33"),
        EffectInfo(34, "Waving Cell", "波动细胞", EffectCategory.TWO_D, EffectMood.AURORA, false, "34"),
        EffectInfo(35, "Pixelwave", "像素波", EffectCategory.ONE_D, EffectMood.MUSIC, false, "35"),
        EffectInfo(36, "Juggles", "流光飞舞", EffectCategory.ONE_D, EffectMood.MUSIC, false, "36"),
        EffectInfo(37, "Matripix", "矩阵像素", EffectCategory.ONE_D, EffectMood.MUSIC, false, "37"),
        EffectInfo(38, "Gravimeter", "重力表", EffectCategory.ONE_D, EffectMood.MUSIC, false, "38"),
        EffectInfo(39, "Plasmoid", "等离子团", EffectCategory.ONE_D, EffectMood.MUSIC, false, "39"),
        EffectInfo(40, "Puddles", "水洼", EffectCategory.ONE_D, EffectMood.MUSIC, false, "40"),
        EffectInfo(41, "Waterfall", "瀑布", EffectCategory.ONE_D, EffectMood.MUSIC, false, "41"),
        EffectInfo(42, "Freqpixels", "频谱像素", EffectCategory.ONE_D, EffectMood.MUSIC, false, "42"),
        EffectInfo(43, "Noisefire", "噪声之火", EffectCategory.ONE_D, EffectMood.MUSIC, false, "43"),
        EffectInfo(44, "Noisemove", "噪声游移", EffectCategory.ONE_D, EffectMood.MUSIC, false, "44"),
        EffectInfo(45, "Noise2D", "二维噪声", EffectCategory.TWO_D, EffectMood.AURORA, false, "45"),
        EffectInfo(46, "DNA", "基因链", EffectCategory.TWO_D, EffectMood.AURORA, false, "46"),
        EffectInfo(47, "Matrix", "数字雨", EffectCategory.TWO_D, EffectMood.AURORA, true, "47"),
        EffectInfo(48, "Metaballs", "融球", EffectCategory.TWO_D, EffectMood.AURORA, false, "48"),
        EffectInfo(49, "Gravcenter", "重力中心", EffectCategory.ONE_D, EffectMood.MUSIC, false, "49"),
        EffectInfo(50, "Funky Plank", "律动板", EffectCategory.TWO_D, EffectMood.MUSIC, false, "50"),
        EffectInfo(51, "Pulser", "脉冲", EffectCategory.TWO_D, EffectMood.AURORA, false, "51"),
        EffectInfo(52, "Blurz", "模糊", EffectCategory.ONE_D, EffectMood.MUSIC, false, "52"),
        EffectInfo(53, "Drift", "漂移", EffectCategory.TWO_D, EffectMood.AURORA, false, "53"),
        EffectInfo(54, "Waverly", "波涌", EffectCategory.TWO_D, EffectMood.MUSIC, false, "54"),
        EffectInfo(55, "Sun Radiation", "日冕", EffectCategory.TWO_D, EffectMood.AURORA, false, "55"),
        EffectInfo(56, "Colored Bursts", "彩爆", EffectCategory.TWO_D, EffectMood.AURORA, false, "56"),
        EffectInfo(57, "Julia", "朱莉娅集", EffectCategory.TWO_D, EffectMood.AURORA, false, "57"),
        EffectInfo(58, "Game Of Life", "生命游戏", EffectCategory.TWO_D, EffectMood.AURORA, false, "58"),
        EffectInfo(59, "Tartan", "格纹", EffectCategory.TWO_D, EffectMood.AURORA, false, "59"),
        EffectInfo(60, "Polar Lights", "极地之光", EffectCategory.TWO_D, EffectMood.AURORA, false, "60"),
        EffectInfo(61, "Swirl", "漩涡", EffectCategory.TWO_D, EffectMood.MUSIC, false, "61"),
        EffectInfo(62, "Lissajous", "李萨如", EffectCategory.TWO_D, EffectMood.AURORA, false, "62"),
        EffectInfo(63, "Frizzles", "蜷曲", EffectCategory.TWO_D, EffectMood.AURORA, false, "63"),
        EffectInfo(64, "Flow Stripe", "流光条纹", EffectCategory.ONE_D, EffectMood.AURORA, false, "64"),
        EffectInfo(65, "Hiphotic", "催眠", EffectCategory.TWO_D, EffectMood.AURORA, false, "65"),
        EffectInfo(66, "Sindots", "正弦点", EffectCategory.TWO_D, EffectMood.AURORA, false, "66"),
        EffectInfo(67, "DNA Spiral", "基因螺旋", EffectCategory.TWO_D, EffectMood.AURORA, false, "67"),
        EffectInfo(68, "Black Hole", "黑洞", EffectCategory.TWO_D, EffectMood.AURORA, false, "68"),
        EffectInfo(69, "Rocktaves", "摇滚波", EffectCategory.ONE_D, EffectMood.MUSIC, false, "69"),
        EffectInfo(70, "PS Fuzzy Noise", "朦胧噪声", EffectCategory.TWO_D, EffectMood.AURORA, false, "70"),
        EffectInfo(71, "PS Box", "盒子", EffectCategory.TWO_D, EffectMood.AURORA, false, "71"),
        EffectInfo(72, "PS Attractor", "吸引子", EffectCategory.TWO_D, EffectMood.MUSIC, false, "72"),
        EffectInfo(73, "PS GEQ 1D", "线型频谱", EffectCategory.TWO_D, EffectMood.MUSIC, false, "73"),
        EffectInfo(74, "Color Clouds", "彩云", EffectCategory.ONE_D, EffectMood.AURORA, false, "74"),
        EffectInfo(75, "极光之舞", "极光之舞", EffectCategory.TWO_D, EffectMood.AURORA, true, "75"),
        EffectInfo(76, "Lumi Forest", "林间萤光", EffectCategory.TWO_D, EffectMood.AURORA, false, "76"),
        EffectInfo(77, "Lumi Caustics", "深海波光", EffectCategory.TWO_D, EffectMood.AURORA, false, "77"),
        EffectInfo(78, "Stage Light", "舞台灯", EffectCategory.ONE_D, EffectMood.MUSIC, false, "78"),
        EffectInfo(79, "Tri-band Breath", "三频呼吸", EffectCategory.ONE_D, EffectMood.MUSIC, false, "79"),
        EffectInfo(80, "Audio Spiral", "音频螺旋", EffectCategory.ONE_D, EffectMood.MUSIC, false, "80"),
        EffectInfo(81, "Sonic Pulse", "声波脉冲", EffectCategory.ONE_D, EffectMood.MUSIC, false, "81"),
        EffectInfo(82, "Bass Lava", "低频熔岩", EffectCategory.ONE_D, EffectMood.MUSIC, false, "82"),
        EffectInfo(83, "Spectrum Lamp", "频谱灯", EffectCategory.ONE_D, EffectMood.MUSIC, false, "83"),
        EffectInfo(84, "Audio Solution", "音律溶液", EffectCategory.ONE_D, EffectMood.MUSIC, false, "84"),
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
