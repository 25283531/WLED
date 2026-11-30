package ca.cgagnier.wlednativeandroid.ui.effects

import ca.cgagnier.wlednativeandroid.model.wledapi.Segment

/**
 * 灯效库的筛选项。
 *
 * 扁平的一维筛选：任选其一即生效，不做多维交叉。
 * 灯效库只保留四个分组：全部 / 收藏 / 幻彩 / 音乐律动。
 */
enum class EffectFilter {
    ALL,
    FAVORITE,
    AURORA,
    MUSIC,
}

/**
 * 把固件灯效目录与筛选条件组合起来。
 *
 * 抽成纯函数，方便单测，也让界面只关心「给我当前该显示哪些灯效」。
 *
 * @param favoriteIds 已收藏的灯效 id，用于 [EffectFilter.FAVORITE]。
 */
fun filterEffects(
    effects: List<EffectInfo>,
    filter: EffectFilter,
    query: String,
    favoriteIds: Set<Int> = emptySet(),
): List<EffectInfo> {
    val trimmed = query.trim()
    val byFilter = when (filter) {
        EffectFilter.ALL -> effects
        EffectFilter.FAVORITE -> effects.filter { it.id in favoriteIds }
        EffectFilter.AURORA -> effects.filter { it.mood == EffectMood.AURORA }
        EffectFilter.MUSIC -> effects.filter { it.mood == EffectMood.MUSIC }
    }
    if (trimmed.isEmpty()) return byFilter
    return byFilter.filter {
        it.name.contains(trimmed, ignoreCase = true) ||
            it.nameZh.contains(trimmed, ignoreCase = true)
    }
}

/** RGB 分量列表（WLED `col` 的一项）压缩成 `0xRRGGBB`。 */
fun List<Int>.packRgb(): Int? {
    if (size < RGB_COMPONENT_COUNT) return null
    return packRgb(this[0], this[1], this[2])
}

/** 三个分量压缩成 `0xRRGGBB`。 */
fun packRgb(red: Int, green: Int, blue: Int): Int =
    (red.coerceIn(0, 255) shl 16) or (green.coerceIn(0, 255) shl 8) or blue.coerceIn(0, 255)

/** `0xRRGGBB` 拆回 WLED `col` 需要的 `[r, g, b]`。 */
fun Int.unpackRgb(): List<Int> =
    listOf((this shr 16) and 0xFF, (this shr 8) and 0xFF, this and 0xFF)

/** 该段落当前是否正在使用 [effectId]。 */
fun Segment.isUsingEffect(effectId: Int): Boolean = effect == effectId

private const val RGB_COMPONENT_COUNT = 3
