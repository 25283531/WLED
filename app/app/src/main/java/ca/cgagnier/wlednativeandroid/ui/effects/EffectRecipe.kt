package ca.cgagnier.wlednativeandroid.ui.effects

import ca.cgagnier.wlednativeandroid.model.FavoriteEffect
import ca.cgagnier.wlednativeandroid.model.restoreFrom
import ca.cgagnier.wlednativeandroid.model.wledapi.Segment

/**
 * 组装「点一下灯效」要下发到设备的段落。
 *
 * 参数优先级，从高到低：
 *
 * 1. **收藏快照** —— 用户自己调过并存下来的那套参数，最权威。
 * 2. **精选配方** —— 该灯效在 [CuratedEffects] 里有推荐参数时套用。
 * 3. **灯效默认观感** —— [EffectCatalog] 为每个灯效固化的默认速度/强度/调色板/颜色。
 *
 * 关键点：**不再沿用设备当前值**。上一个灯效的速度、强度、颜色对敏感灯效影响极大，
 * 只差几个参数就可能完全变样；点选灯效时先落到该灯效的默认观感，用户再手动微调。
 *
 * 顺序不能反：先套默认/精选、再让收藏快照覆盖。这样「收藏过但当时没记下速度」的灯效，
 * 既保住了收藏时的观感（颜色/调色板），又不会把推荐的速度顶掉。
 *
 * 抽成函数是为了让首页快捷卡片和灯效库点卡片走同一套逻辑 —— 两处以前各写各的，
 * 很容易出现「首页能恢复参数、灯效库不能」这种不一致。
 */
fun buildEffectSegment(segment: Segment, effectId: Int, favorite: FavoriteEffect? = null): Segment {
    var result = segment.copy(effect = effectId)
    val stageLightId = StageLight.effectId
    // 舞台灯的频段掩码与配色存放在 c1 / col[0..2]，同一效果内的手动调整必须保留；
    // 只有从其它效果切过来时才重置为默认的「只关联低频 + 白色光」。
    val isStageLight = stageLightId != null && effectId == stageLightId
    val switchingToStageLight = isStageLight && segment.effect != stageLightId
    // 先落到该灯效的默认观感，彻底切断上一个灯效的参数残留。
    EffectCatalog.find(effectId)?.let { effect ->
        result = result.copy(
            effectSpeed = effect.defaultSpeed,
            effectIntensity = effect.defaultIntensity,
            palette = PaletteCatalog.byName(effect.defaultPalette)?.id ?: result.palette,
            colors = if (isStageLight) {
                result.colors
            } else {
                effect.defaultColors.map { rgb -> rgb.unpackRgb() }
            },
        )
    }
    if (switchingToStageLight) {
        result = result.copy(
            custom1 = StageLight.DEFAULT_MASK,
            custom2 = 0,
            custom3 = 0,
            colors = List(StageLight.BAND_COUNT) { listOf(CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX) },
        )
    }
    CuratedEffects.find(effectId)?.let { curated ->
        result = result.copy(
            effectSpeed = curated.speed,
            effectIntensity = curated.intensity,
            palette = curated.paletteId,
        )
    }
    // 最后再施加效果自身的约束（循环彩禁用单色），
    // 历史收藏里的旧参数不能把这个约束覆盖掉，否则又会出现「调了没反应」。
    return EffectTuningPolicy.adjust(result.restoreFrom(favorite), effectId)
}

/** 单通道最大值（8 位），白色光的每个分量。 */
private const val CHANNEL_MAX = 255
