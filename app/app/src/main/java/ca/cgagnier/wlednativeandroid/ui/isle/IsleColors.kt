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
    val Background = Color(0xFF07080B)
    val BackgroundTop = Color(0xFF0C0E14)
    val Surface = Color(0xFF14161D)
    val SurfaceHigh = Color(0xFF1A1D25)
    val Stroke = Color(0x1FFFFFFF)
    val StrokeStrong = Color(0x33FFFFFF)
    val TextPrimary = Color(0xFFF3F5FA)
    val TextSecondary = Color(0xFF9AA2B1)
    val TextMuted = Color(0xFF6A7284)
    val Online = Color(0xFF3EE08F)
    val Cyan = Color(0xFF5FE3E4)
    val Violet = Color(0xFF8C7BFF)
    val Pink = Color(0xFFFF7AD0)
    val Amber = Color(0xFFFFC46B)
    val Error = Color(0xFFFF6B6B)

    /** 弹层底色（取色/音频等 bottom sheet）。 */
    val Sheet = Color(0xFF12141A)

    /** 设置类弹层底色，比 [Sheet] 略亮一档。 */
    val SheetSurface = Color(0xFF14161C)

    /** 白色 8% 的弱填充（未选中胶囊、圆形图标底）。 */
    val SurfaceTint = Color(0x14FFFFFF)

    /** 选中态青色弱填充与描边。 */
    val AccentSoft = Color(0x335FE3E4)
    val AccentStroke = Color(0x805FE3E4)

    /** 胶囊选中渐变的半透明青/紫端点。 */
    val CapsuleGradientCyan = Color(0x2E5FE3E4)
    val CapsuleGradientViolet = Color(0x2E8C7BFF)

    /** 胶囊未选中渐变的玻璃微光端点。 */
    val CapsuleGlassStart = Color(0x0FFFFFFF)
    val CapsuleGlassEnd = Color(0x0AFFFFFF)

    /** 圆形柔光按钮激活态的近白底。 */
    val GlowButtonActive = Color(0xFFF3F6FF)

    /** 星标按钮的深色圆底与未收藏星标色。 */
    val StarButtonBackground = Color(0xB3080910)
    val StarIdle = Color(0xFFB9C0CC)

    /** 滑条圆头本体与外发光。 */
    val SliderThumb = Color(0xFFF7FAFF)
    val SliderThumbGlow = Color(0x665FE3E4)

    /** 灯管示意：管体深色亚克力、地面阴影、管壁高光与顶部掠射光。 */
    val TubeGlass = Color(0xFF0A0B10)
    val TubeShadow = Color(0x99000000)
    val TubeHighlightSoft = Color(0x1AFFFFFF)
    val TubeHighlightFaint = Color(0x0DFFFFFF)
    val TubeSheenStrong = Color(0x2BFFFFFF)
    val TubeSheenMid = Color(0x08FFFFFF)
    val SheenTransparent = Color(0x00FFFFFF)

    /** 灯管金属底座的纵向渐变与描边、高光、指示灯。 */
    val BaseMetalLight = Color(0xFF8A9099)
    val BaseMetalMid = Color(0xFF4A4F58)
    val BaseMetalDark = Color(0xFF23262C)
    val BaseStroke = Color(0x22FFFFFF)
    val BaseSheenCenter = Color(0x66FFFFFF)
    val IndicatorOn = Color(0xFF9FF5D2)

    /** 玻璃面上的次级说明文字。 */
    val CaptionOnGlass = Color(0xCCFFFFFF)

    /** 全屏背景三团柔光的颜色。 */
    val BackdropGlowTeal = Color(0x2E3FD5C8)
    val BackdropGlowViolet = Color(0x2A6C4BE0)
    val BackdropGlowBlue = Color(0x1F2A7BD0)

    /** 选中态统一的青紫渐变。 */
    val Accent = listOf(Cyan, Violet)

    /** 卡片底：上亮下暗，模拟玻璃的掠射光。 */
    val CardBrush = Brush.verticalGradient(
        listOf(Color(0xF21A1D25), Color(0xF2101218)),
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
