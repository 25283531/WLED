package ca.cgagnier.wlednativeandroid.ui.isle

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color

/**
 * 光屿的视觉基调：深空底色 + 玻璃卡片 + 冷调渐变。
 *
 * 刻意不做浅色主题 —— 这是一个控制灯具的 App，界面本身越暗，灯效预览越准；
 * 深色也让「发光」这件事在视觉上成立。原来的浅色/深色切换因此收起。
 */
object IsleColors {
    val Background = Color(BACKGROUND_ARGB)
    val BackgroundTop = Color(BACKGROUND_TOP_ARGB)
    val Surface = Color(SURFACE_ARGB)
    val SurfaceHigh = Color(SURFACE_HIGH_ARGB)
    val Stroke = Color(STROKE_ARGB)
    val StrokeStrong = Color(STROKE_STRONG_ARGB)
    val TextPrimary = Color(TEXT_PRIMARY_ARGB)
    val TextSecondary = Color(TEXT_SECONDARY_ARGB)
    val TextMuted = Color(TEXT_MUTED_ARGB)
    val Online = Color(ONLINE_ARGB)
    val Cyan = Color(CYAN_ARGB)
    val Violet = Color(VIOLET_ARGB)
    val Pink = Color(PINK_ARGB)
    val Amber = Color(AMBER_ARGB)
    val Error = Color(ERROR_ARGB)

    /** 弹层底色（取色/音频等 bottom sheet）。 */
    val Sheet = Color(SHEET_ARGB)

    /** 设置类弹层底色，比 [Sheet] 略亮一档。 */
    val SheetSurface = Color(SHEET_SURFACE_ARGB)

    /** 白色 8% 的弱填充（未选中胶囊、圆形图标底）。 */
    val SurfaceTint = Color(SURFACE_TINT_ARGB)

    /** 选中态青色弱填充与描边。 */
    val AccentSoft = Color(ACCENT_SOFT_ARGB)
    val AccentStroke = Color(ACCENT_STROKE_ARGB)

    /** 胶囊选中渐变的半透明青/紫端点。 */
    val CapsuleGradientCyan = Color(CAPSULE_GRADIENT_CYAN_ARGB)
    val CapsuleGradientViolet = Color(CAPSULE_GRADIENT_VIOLET_ARGB)

    /** 胶囊未选中渐变的玻璃微光端点。 */
    val CapsuleGlassStart = Color(CAPSULE_GLASS_START_ARGB)
    val CapsuleGlassEnd = Color(CAPSULE_GLASS_END_ARGB)

    /** 圆形柔光按钮激活态的近白底。 */
    val GlowButtonActive = Color(GLOW_BUTTON_ACTIVE_ARGB)

    /** 星标按钮的深色圆底与未收藏星标色。 */
    val StarButtonBackground = Color(STAR_BUTTON_BACKGROUND_ARGB)
    val StarIdle = Color(STAR_IDLE_ARGB)

    /** 滑条圆头本体与外发光。 */
    val SliderThumb = Color(SLIDER_THUMB_ARGB)
    val SliderThumbGlow = Color(SLIDER_THUMB_GLOW_ARGB)

    /** 灯管示意：管体深色亚克力、地面阴影、管壁高光与顶部掠射光。 */
    val TubeGlass = Color(TUBE_GLASS_ARGB)
    val TubeShadow = Color(TUBE_SHADOW_ARGB)
    val TubeHighlightSoft = Color(TUBE_HIGHLIGHT_SOFT_ARGB)
    val TubeHighlightFaint = Color(TUBE_HIGHLIGHT_FAINT_ARGB)
    val TubeSheenStrong = Color(TUBE_SHEEN_STRONG_ARGB)
    val TubeSheenMid = Color(TUBE_SHEEN_MID_ARGB)
    val SheenTransparent = Color(SHEEN_TRANSPARENT_ARGB)

    /** 灯管金属底座的纵向渐变与描边、高光、指示灯。 */
    val BaseMetalLight = Color(BASE_METAL_LIGHT_ARGB)
    val BaseMetalMid = Color(BASE_METAL_MID_ARGB)
    val BaseMetalDark = Color(BASE_METAL_DARK_ARGB)
    val BaseStroke = Color(BASE_STROKE_ARGB)
    val BaseSheenCenter = Color(BASE_SHEEN_CENTER_ARGB)
    val IndicatorOn = Color(INDICATOR_ON_ARGB)

    /** 玻璃面上的次级说明文字。 */
    val CaptionOnGlass = Color(CAPTION_ON_GLASS_ARGB)

    /** 全屏背景三团柔光的颜色。 */
    val BackdropGlowTeal = Color(BACKDROP_GLOW_TEAL_ARGB)
    val BackdropGlowViolet = Color(BACKDROP_GLOW_VIOLET_ARGB)
    val BackdropGlowBlue = Color(BACKDROP_GLOW_BLUE_ARGB)

    /** 选中态统一的青紫渐变。 */
    val Accent = listOf(Cyan, Violet)

    /** 卡片底：上亮下暗，模拟玻璃的掠射光。 */
    val CardBrush = Brush.verticalGradient(
        listOf(Color(CARD_BRUSH_TOP_ARGB), Color(CARD_BRUSH_BOTTOM_ARGB)),
    )
}

/** 全屏背景：底色 + 顶部青、底部紫的两团柔光。 */
@Composable
fun IsleBackdrop(modifier: Modifier = Modifier, content: @Composable BoxScope.() -> Unit) {
    Box(
        modifier = modifier
            .fillMaxSize()
            .background(IsleColors.Background),
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            drawRect(
                brush = Brush.verticalGradient(
                    listOf(IsleColors.BackgroundTop, IsleColors.Background),
                ),
            )
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(IsleColors.BackdropGlowTeal, Color.Transparent),
                    center = Offset(size.width * BACKDROP_TEAL_CENTER_X, -size.height * BACKDROP_TEAL_CENTER_Y),
                    radius = size.width * BACKDROP_TEAL_RADIUS,
                ),
                radius = size.width * BACKDROP_TEAL_RADIUS,
                center = Offset(size.width * BACKDROP_TEAL_CENTER_X, -size.height * BACKDROP_TEAL_CENTER_Y),
            )
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(IsleColors.BackdropGlowViolet, Color.Transparent),
                    center = Offset(size.width * BACKDROP_VIOLET_CENTER_X, size.height * BACKDROP_VIOLET_CENTER_Y),
                    radius = size.width * BACKDROP_VIOLET_RADIUS,
                ),
                radius = size.width * BACKDROP_VIOLET_RADIUS,
                center = Offset(size.width * BACKDROP_VIOLET_CENTER_X, size.height * BACKDROP_VIOLET_CENTER_Y),
            )
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(IsleColors.BackdropGlowBlue, Color.Transparent),
                    center = Offset(size.width * BACKDROP_BLUE_CENTER_X, size.height * BACKDROP_BLUE_CENTER_Y),
                    radius = size.width * BACKDROP_BLUE_RADIUS,
                ),
                radius = size.width * BACKDROP_BLUE_RADIUS,
                center = Offset(size.width * BACKDROP_BLUE_CENTER_X, size.height * BACKDROP_BLUE_CENTER_Y),
            )
        }
        content()
    }
}

// 背景柔光的圆心与半径（相对屏幕宽高的比例）：青光在左上、紫光在右中、蓝光在左下。
private const val BACKDROP_TEAL_CENTER_X = 0.18f
private const val BACKDROP_TEAL_CENTER_Y = 0.02f
private const val BACKDROP_TEAL_RADIUS = 0.95f
private const val BACKDROP_VIOLET_CENTER_X = 0.92f
private const val BACKDROP_VIOLET_CENTER_Y = 0.30f
private const val BACKDROP_VIOLET_RADIUS = 0.85f
private const val BACKDROP_BLUE_CENTER_X = 0.05f
private const val BACKDROP_BLUE_CENTER_Y = 0.92f
private const val BACKDROP_BLUE_RADIUS = 0.8f

/** 光屿色板的 ARGB 原始值（顺序与 [IsleColors] 中的定义一致）。 */
private const val BACKGROUND_ARGB = 0xFF07080B
private const val BACKGROUND_TOP_ARGB = 0xFF0C0E14
private const val SURFACE_ARGB = 0xFF14161D
private const val SURFACE_HIGH_ARGB = 0xFF1A1D25
private const val STROKE_ARGB = 0x1FFFFFFF
private const val STROKE_STRONG_ARGB = 0x33FFFFFF
private const val TEXT_PRIMARY_ARGB = 0xFFF3F5FA
private const val TEXT_SECONDARY_ARGB = 0xFF9AA2B1
private const val TEXT_MUTED_ARGB = 0xFF6A7284
private const val ONLINE_ARGB = 0xFF3EE08F
private const val CYAN_ARGB = 0xFF5FE3E4
private const val VIOLET_ARGB = 0xFF8C7BFF
private const val PINK_ARGB = 0xFFFF7AD0
private const val AMBER_ARGB = 0xFFFFC46B
private const val ERROR_ARGB = 0xFFFF6B6B
private const val SHEET_ARGB = 0xFF12141A
private const val SHEET_SURFACE_ARGB = 0xFF14161C
private const val SURFACE_TINT_ARGB = 0x14FFFFFF
private const val ACCENT_SOFT_ARGB = 0x335FE3E4
private const val ACCENT_STROKE_ARGB = 0x805FE3E4
private const val CAPSULE_GRADIENT_CYAN_ARGB = 0x2E5FE3E4
private const val CAPSULE_GRADIENT_VIOLET_ARGB = 0x2E8C7BFF
private const val CAPSULE_GLASS_START_ARGB = 0x0FFFFFFF
private const val CAPSULE_GLASS_END_ARGB = 0x0AFFFFFF
private const val GLOW_BUTTON_ACTIVE_ARGB = 0xFFF3F6FF
private const val STAR_BUTTON_BACKGROUND_ARGB = 0xB3080910
private const val STAR_IDLE_ARGB = 0xFFB9C0CC
private const val SLIDER_THUMB_ARGB = 0xFFF7FAFF
private const val SLIDER_THUMB_GLOW_ARGB = 0x665FE3E4
private const val TUBE_GLASS_ARGB = 0xFF0A0B10
private const val TUBE_SHADOW_ARGB = 0x99000000
private const val TUBE_HIGHLIGHT_SOFT_ARGB = 0x1AFFFFFF
private const val TUBE_HIGHLIGHT_FAINT_ARGB = 0x0DFFFFFF
private const val TUBE_SHEEN_STRONG_ARGB = 0x2BFFFFFF
private const val TUBE_SHEEN_MID_ARGB = 0x08FFFFFF
private const val SHEEN_TRANSPARENT_ARGB = 0x00FFFFFF
private const val BASE_METAL_LIGHT_ARGB = 0xFF8A9099
private const val BASE_METAL_MID_ARGB = 0xFF4A4F58
private const val BASE_METAL_DARK_ARGB = 0xFF23262C
private const val BASE_STROKE_ARGB = 0x22FFFFFF
private const val BASE_SHEEN_CENTER_ARGB = 0x66FFFFFF
private const val INDICATOR_ON_ARGB = 0xFF9FF5D2
private const val CAPTION_ON_GLASS_ARGB = 0xCCFFFFFF
private const val BACKDROP_GLOW_TEAL_ARGB = 0x2E3FD5C8
private const val BACKDROP_GLOW_VIOLET_ARGB = 0x2A6C4BE0
private const val BACKDROP_GLOW_BLUE_ARGB = 0x1F2A7BD0
private const val CARD_BRUSH_TOP_ARGB = 0xF21A1D25
private const val CARD_BRUSH_BOTTOM_ARGB = 0xF2101218
