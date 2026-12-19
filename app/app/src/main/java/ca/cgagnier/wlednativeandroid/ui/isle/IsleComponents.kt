package ca.cgagnier.wlednativeandroid.ui.isle

import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Star
import androidx.compose.material.icons.outlined.Star
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.ui.components.EffectPreviewGif
import ca.cgagnier.wlednativeandroid.ui.effects.EffectInfo
import kotlin.math.cos
import kotlin.math.sin

/** 玻璃卡片：半透明底 + 1dp 描边 + 24dp 圆角。 */
@Composable
fun GlassCard(
    modifier: Modifier = Modifier,
    cornerRadius: Dp = 24.dp,
    padding: Dp = 16.dp,
    content: @Composable ColumnScope.() -> Unit,
) {
    val shape = RoundedCornerShape(cornerRadius)
    Column(
        modifier = modifier
            .clip(shape)
            .background(IsleColors.CardBrush)
            .border(1.dp, IsleColors.Stroke, shape)
            .padding(padding),
        content = content,
    )
}

/** 小组标题：13sp、字距略松，和正文拉开层次。 */
@Composable
fun SectionLabel(text: String, modifier: Modifier = Modifier, trailing: (@Composable RowScope.() -> Unit)? = null) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .padding(bottom = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = text,
            style = TextStyle(
                fontSize = 13.sp,
                fontWeight = FontWeight.Medium,
                letterSpacing = 0.6.sp,
                color = IsleColors.TextSecondary,
            ),
            modifier = Modifier.weight(1f),
        )
        trailing?.invoke(this)
    }
}

/** 胶囊按钮。选中时描边渐变、内部透出微光。 */
@Composable
fun IsleCapsule(
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    contentPadding: Dp = 12.dp,
    content: @Composable RowScope.() -> Unit,
) {
    val radius = 999.dp
    val shape = RoundedCornerShape(radius)
    Row(
        modifier = modifier
            .clip(shape)
            .background(
                if (selected) {
                    Brush.linearGradient(listOf(IsleColors.CapsuleGradientCyan, IsleColors.CapsuleGradientViolet))
                } else {
                    Brush.linearGradient(listOf(IsleColors.CapsuleGlassStart, IsleColors.CapsuleGlassEnd))
                },
            )
            .drawBehind {
                if (selected) {
                    drawRoundRect(
                        brush = Brush.linearGradient(IsleColors.Accent),
                        cornerRadius = CornerRadius(size.height / 2f, size.height / 2f),
                        style = Stroke(width = 1.4.dp.toPx()),
                    )
                }
            }
            .border(if (selected) 0.dp else 1.dp, IsleColors.Stroke, shape)
            .clickable(onClick = onClick)
            .padding(horizontal = contentPadding, vertical = 9.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        content = content,
    )
}

/** 圆形柔光按钮（电源、工具）。 */
@Composable
@Suppress("LongParameterList") // Compose 组件参数即调用方配置面，收拢成参数对象只会增加调用负担
fun GlowCircleButton(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    size: Dp = 44.dp,
    active: Boolean = false,
    glow: List<Color> = IsleColors.Accent,
    content: @Composable () -> Unit,
) {
    Box(
        modifier = modifier
            .size(size)
            .drawBehind {
                drawCircle(
                    brush = Brush.radialGradient(
                        colors = listOf(
                            (if (active) glow.first() else Color.White).copy(alpha = if (active) 0.35f else 0.10f),
                            Color.Transparent,
                        ),
                        center = center,
                        radius = this.size.minDimension * 0.95f,
                    ),
                    radius = this.size.minDimension * 0.95f,
                )
            }
            .clip(CircleShape)
            .background(if (active) IsleColors.GlowButtonActive else IsleColors.SurfaceTint)
            .border(1.dp, if (active) Color.Transparent else IsleColors.StrokeStrong, CircleShape)
            .clickable(onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        content()
    }
}

/** 收藏星标：垫一层半透明圆底，压在亮色封面上也看得清。 */
@Composable
fun StarButton(selected: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier, size: Dp = 26.dp) {
    Box(
        modifier = modifier
            .size(size)
            .clip(CircleShape)
            .background(IsleColors.StarButtonBackground)
            .border(1.dp, IsleColors.Stroke, CircleShape)
            .clickable(onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Icon(
            imageVector = if (selected) Icons.Filled.Star else Icons.Outlined.Star,
            contentDescription = stringResource(
                if (selected) R.string.isle_favorite_remove else R.string.isle_favorite_add,
            ),
            tint = if (selected) IsleColors.Cyan else IsleColors.StarIdle,
            modifier = Modifier.size(size * STAR_ICON_RATIO),
        )
    }
}

/**
 * 亮度/参数滑条。
 *
 * 拖动过程中只回调 [onValueChange]（改本地值），松手才 [onValueChangeFinished]，
 * 避免一路拖一路下发把设备打满。
 */
@Composable
@Suppress("LongMethod", "LongParameterList") // 滑条手势与绘制一体，参数即调用方配置面
fun IsleSlider(
    value: Float,
    onValueChange: (Float) -> Unit,
    onValueChangeFinished: () -> Unit,
    modifier: Modifier = Modifier,
    accent: List<Color> = IsleColors.Accent,
    trackBrush: Brush? = null,
) {
    // pointerInput(Unit) 的协程以 key 为重启依据，key 恒为 Unit 时它永不重启，
    // 会永久捕获「首次组合」那一刻的回调。上层若用 remember(key) 持有本地状态，
    // 设备回写让 key 变化后 state 对象会被重建，而这里的回调还在往旧对象里写 ——
    // 表现为「圆头纹丝不动、后台数值却在跳」。
    // 用 rememberUpdatedState 让手势协程始终拿到最新回调。
    val currentOnValueChange by rememberUpdatedState(onValueChange)
    val currentOnValueChangeFinished by rememberUpdatedState(onValueChangeFinished)
    Box(
        modifier = modifier
            .height(30.dp)
            .pointerInput(Unit) {
                detectTapGestures { offset ->
                    currentOnValueChange((offset.x / size.width).coerceIn(0f, 1f))
                    currentOnValueChangeFinished()
                }
            }
            .pointerInput(Unit) {
                detectDragGestures(
                    onDragEnd = { currentOnValueChangeFinished() },
                    onDragCancel = { currentOnValueChangeFinished() },
                ) { change, _ ->
                    change.consume()
                    currentOnValueChange((change.position.x / size.width).coerceIn(0f, 1f))
                }
            },
        contentAlignment = Alignment.CenterStart,
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val trackHeight = 4.dp.toPx()
            val cy = size.height / 2f
            val radius = trackHeight / 2f
            val filled = size.width * value.coerceIn(0f, 1f)
            if (trackBrush != null) {
                // 取色滑条：整条轨道直接显示目标渐变，圆头只表示当前取值。
                drawRoundRect(
                    brush = trackBrush,
                    topLeft = Offset(0f, cy - radius),
                    size = Size(size.width, trackHeight),
                    cornerRadius = CornerRadius(radius, radius),
                )
            } else {
                drawRoundRect(
                    color = IsleColors.Stroke,
                    topLeft = Offset(0f, cy - radius),
                    size = Size(size.width, trackHeight),
                    cornerRadius = CornerRadius(radius, radius),
                )
                if (filled > 0f) {
                    drawRoundRect(
                        brush = Brush.horizontalGradient(accent),
                        topLeft = Offset(0f, cy - radius),
                        size = Size(filled, trackHeight),
                        cornerRadius = CornerRadius(radius, radius),
                    )
                }
            }
            val thumbRadius = 8.dp.toPx()
            val thumbCenter = Offset(filled.coerceIn(thumbRadius, size.width - thumbRadius), cy)
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(IsleColors.SliderThumbGlow, Color.Transparent),
                    center = thumbCenter,
                    radius = thumbRadius * 3.1f,
                ),
                radius = thumbRadius * 3.1f,
                center = thumbCenter,
            )
            drawCircle(color = IsleColors.SliderThumb, radius = thumbRadius, center = thumbCenter)
            drawCircle(
                color = IsleColors.StrokeStrong,
                radius = thumbRadius + 2.dp.toPx(),
                center = thumbCenter,
                style = Stroke(width = 1.dp.toPx()),
            )
        }
    }
}

/**
 * 灯效封面。
 *
 * 直接播放打包在 assets 里的 GIF 动图（`assets/effect_previews/<effectId>.webp`），
 * 文件按**效果 id** 命名，与 `seg.fx` 一一对应，不存在"名字对、图不对"的可能。
 */
@Composable
fun EffectArtwork(effect: EffectInfo, modifier: Modifier = Modifier) {
    val preview = effect.preview
    if (preview != null) {
        EffectPreviewGif(
            assetName = preview,
            contentDescription = effect.nameZh,
            modifier = modifier,
        )
    } else {
        // 理论上不会走到：目录里每个效果都有预览图。留个兜底避免空白卡片。
        Box(modifier = modifier.background(Brush.linearGradient(listOf(IsleColors.SurfaceHigh, IsleColors.Surface))))
    }
}

/**
 * 灯管示意图。
 *
 * 用 Canvas 现画而不是放一张渲染图：灯管里的颜色要跟着当前灯效变，
 * 静态图做不到这件事，而且换产品形态（不同长径比）也不用重新出图。
 */
@Composable
@Suppress("LongMethod") // 灯管 Canvas 现画：几何与光影顺序一体，拆分会打散绘制次序
fun DeviceTube(modifier: Modifier = Modifier, colors: List<Color>, isOn: Boolean, brightness: Float) {
    val palette = if (colors.isEmpty()) listOf(IsleColors.Cyan, IsleColors.Violet, IsleColors.Pink) else colors
    val transition = rememberInfiniteTransition(label = "tube")
    val phase by transition.animateFloat(
        initialValue = 0f,
        targetValue = (Math.PI * 2).toFloat(),
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 9000),
            repeatMode = RepeatMode.Restart,
        ),
        label = "phase",
    )
    val intensity = if (isOn) TUBE_MIN_INTENSITY + TUBE_INTENSITY_RANGE * brightness.coerceIn(0f, 1f) else 0f

    Canvas(modifier = modifier) {
        val w = size.width
        val h = size.height
        val tubeWidth = w * TUBE_WIDTH_RATIO
        val left = (w - tubeWidth) / 2f
        val top = h * TUBE_TOP_RATIO
        val tubeHeight = h * TUBE_HEIGHT_RATIO
        val baseTop = top + tubeHeight - 2f
        val baseWidth = tubeWidth * TUBE_BASE_WIDTH_RATIO
        val baseLeft = (w - baseWidth) / 2f
        val baseHeight = h * TUBE_BASE_HEIGHT_RATIO
        val corner = tubeWidth * TUBE_CORNER_RATIO

        // 环境光：灯管在桌面上的溢光
        if (intensity > 0f) {
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(
                        palette[0].copy(alpha = 0.34f * intensity),
                        palette.getOrNull(1)?.copy(alpha = 0.16f * intensity) ?: Color.Transparent,
                        Color.Transparent,
                    ),
                    center = Offset(w / 2f, top + tubeHeight * TUBE_GLOW_CENTER_Y),
                    radius = w * 0.62f,
                ),
                radius = w * 0.62f,
                center = Offset(w / 2f, top + tubeHeight * TUBE_GLOW_CENTER_Y),
            )
        }

        // 地面接触阴影
        drawOval(
            brush = Brush.radialGradient(
                colors = listOf(IsleColors.TubeShadow, Color.Transparent),
                center = Offset(w / 2f, baseTop + baseHeight * TUBE_SHADOW_CENTER_Y),
                radius = baseWidth * 0.85f,
            ),
            topLeft = Offset(
                w / 2f - baseWidth * TUBE_SHADOW_HALF_WIDTH_RATIO,
                baseTop + baseHeight * TUBE_SHADOW_TOP_RATIO,
            ),
            size = Size(baseWidth * TUBE_SHADOW_WIDTH_RATIO, baseHeight * TUBE_SHADOW_HEIGHT_RATIO),
        )

        // 玻璃管：深色亚克力，内部透出光
        val tubePath = Path().apply {
            addRoundRect(
                RoundRect(
                    left = left,
                    top = top,
                    right = left + tubeWidth,
                    bottom = top + tubeHeight,
                    radiusX = corner,
                    radiusY = corner,
                ),
            )
        }
        drawPath(tubePath, IsleColors.TubeGlass)
        clipPath(tubePath) {
            if (intensity > 0f) {
                // 三团流动的光斑，用相位错开，看起来像混光腔里的流体
                for (index in 0 until 3) {
                    val hue = palette[index % palette.size]
                    val t = phase + index * TUBE_BLOB_PHASE_STEP
                    val cx =
                        left + tubeWidth * (CENTER_RATIO + TUBE_BLOB_X_AMPLITUDE * sin(t * TUBE_BLOB_X_SPEED + index))
                    val cy =
                        top +
                            tubeHeight *
                            (
                                CENTER_RATIO +
                                    TUBE_BLOB_Y_AMPLITUDE * cos(t * TUBE_BLOB_Y_SPEED + index * TUBE_BLOB_Y_PHASE)
                                )
                    val radius = tubeWidth * (TUBE_BLOB_RADIUS_RATIO + TUBE_BLOB_RADIUS_PULSE * sin(t))
                    drawCircle(
                        brush = Brush.radialGradient(
                            colors = listOf(hue.copy(alpha = 0.95f), hue.copy(alpha = 0.28f), Color.Transparent),
                            center = Offset(cx, cy),
                            radius = radius,
                        ),
                        radius = radius,
                        center = Offset(cx, cy),
                    )
                }
                // 纵向亮带：亚克力管壁的反射
                drawRect(
                    brush = Brush.horizontalGradient(
                        colors = listOf(
                            Color.Transparent,
                            IsleColors.TubeHighlightSoft,
                            IsleColors.StrokeStrong,
                            IsleColors.TubeHighlightFaint,
                            Color.Transparent,
                        ),
                        startX = left,
                        endX = left + tubeWidth,
                    ),
                    topLeft = Offset(left, top),
                    size = Size(tubeWidth, tubeHeight),
                )
            }
        }
        drawPath(tubePath, IsleColors.StrokeStrong, style = Stroke(width = 1.4f.dp.toPx()))
        // 管顶的掠射高光：渐变到全透明，避免出现一条生硬的横接缝
        val sheenPath = Path().apply {
            addRoundRect(
                RoundRect(
                    left = left,
                    top = top,
                    right = left + tubeWidth,
                    bottom = top + tubeHeight * TUBE_SHEEN_HEIGHT_RATIO,
                    radiusX = corner,
                    radiusY = corner,
                ),
            )
        }
        clipPath(sheenPath) {
            drawRect(
                brush = Brush.verticalGradient(
                    colors = listOf(IsleColors.TubeSheenStrong, IsleColors.TubeSheenMid, IsleColors.SheenTransparent),
                    startY = top,
                    endY = top + tubeHeight * TUBE_SHEEN_HEIGHT_RATIO,
                ),
                topLeft = Offset(left, top),
                size = Size(tubeWidth, tubeHeight * TUBE_SHEEN_HEIGHT_RATIO),
            )
        }

        // 金属底座
        val baseShape = Path().apply {
            addRoundRect(
                RoundRect(
                    left = baseLeft,
                    top = baseTop,
                    right = baseLeft + baseWidth,
                    bottom = baseTop + baseHeight,
                    radiusX = baseWidth * 0.14f,
                    radiusY = baseWidth * 0.14f,
                ),
            )
        }
        drawPath(
            baseShape,
            Brush.verticalGradient(
                colors = listOf(IsleColors.BaseMetalLight, IsleColors.BaseMetalMid, IsleColors.BaseMetalDark),
                startY = baseTop,
                endY = baseTop + baseHeight,
            ),
        )
        drawPath(baseShape, IsleColors.BaseStroke, style = Stroke(width = 1.dp.toPx()))
        // 底座顶面高光
        drawRoundRect(
            brush = Brush.horizontalGradient(
                listOf(IsleColors.SheenTransparent, IsleColors.BaseSheenCenter, IsleColors.SheenTransparent),
                startX = baseLeft,
                endX = baseLeft + baseWidth,
            ),
            topLeft = Offset(
                baseLeft + baseWidth * TUBE_BASE_SHEEN_LEFT_RATIO,
                baseTop + baseHeight * TUBE_BASE_SHEEN_TOP_RATIO,
            ),
            size = Size(baseWidth * TUBE_BASE_SHEEN_WIDTH_RATIO, 1.6f.dp.toPx()),
            cornerRadius = CornerRadius(1f, 1f),
        )
        // 指示灯
        drawCircle(
            color = if (isOn) IsleColors.IndicatorOn else IsleColors.StrokeStrong,
            radius = 1.6f.dp.toPx(),
            center = Offset(w / 2f, baseTop + baseHeight * TUBE_INDICATOR_Y_RATIO),
        )
    }
}

/** 两行文字卡片标题：中文名 + 英文名。 */
@Composable
fun EffectTitle(effect: EffectInfo, modifier: Modifier = Modifier) {
    Column(modifier = modifier) {
        Text(
            text = effect.nameZh,
            color = Color.White,
            fontSize = 15.sp,
            fontWeight = FontWeight.Medium,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        if (effect.hasChineseName) {
            Text(
                text = effect.name,
                color = IsleColors.CaptionOnGlass.copy(alpha = CAPTION_ALPHA),
                fontSize = 11.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

/** 星标图标占按钮直径的比例。 */
private const val STAR_ICON_RATIO = 0.55f

/** 灯管示意：亮度映射到光强的下限与可调范围（关灯为 0）。 */
private const val TUBE_MIN_INTENSITY = 0.25f
private const val TUBE_INTENSITY_RANGE = 0.75f

/** 灯管示意的几何比例（相对画布宽高或管宽）。 */
private const val CENTER_RATIO = 0.5f
private const val TUBE_WIDTH_RATIO = 0.34f
private const val TUBE_TOP_RATIO = 0.06f
private const val TUBE_HEIGHT_RATIO = 0.60f
private const val TUBE_BASE_WIDTH_RATIO = 1.16f
private const val TUBE_BASE_HEIGHT_RATIO = 0.16f
private const val TUBE_CORNER_RATIO = 0.16f
private const val TUBE_GLOW_CENTER_Y = 0.45f
private const val TUBE_SHADOW_CENTER_Y = 0.92f
private const val TUBE_SHADOW_HALF_WIDTH_RATIO = 0.72f
private const val TUBE_SHADOW_TOP_RATIO = 0.62f
private const val TUBE_SHADOW_WIDTH_RATIO = 1.44f
private const val TUBE_SHADOW_HEIGHT_RATIO = 0.62f
private const val TUBE_SHEEN_HEIGHT_RATIO = 0.62f
private const val TUBE_BASE_SHEEN_LEFT_RATIO = 0.12f
private const val TUBE_BASE_SHEEN_TOP_RATIO = 0.06f
private const val TUBE_BASE_SHEEN_WIDTH_RATIO = 0.76f
private const val TUBE_INDICATOR_Y_RATIO = 0.74f

/** 灯管内三团流动光斑的相位错开、漂移幅度与半径脉动。 */
private const val TUBE_BLOB_PHASE_STEP = 2.1f
private const val TUBE_BLOB_X_AMPLITUDE = 0.26f
private const val TUBE_BLOB_X_SPEED = 0.7f
private const val TUBE_BLOB_Y_AMPLITUDE = 0.30f
private const val TUBE_BLOB_Y_SPEED = 0.9f
private const val TUBE_BLOB_Y_PHASE = 1.7f
private const val TUBE_BLOB_RADIUS_RATIO = 0.62f
private const val TUBE_BLOB_RADIUS_PULSE = 0.12f

/** 英文名说明文字的透明度。 */
private const val CAPTION_ALPHA = 0.62f
