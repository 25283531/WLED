package ca.cgagnier.wlednativeandroid.ui.create

import android.content.Context
import android.net.Uri
import android.widget.Toast
import androidx.activity.compose.ManagedActivityResultLauncher
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Star
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplate
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplateStore
import ca.cgagnier.wlednativeandroid.ui.effects.unpackRgb
import ca.cgagnier.wlednativeandroid.ui.isle.ColorPickerSheet
import ca.cgagnier.wlednativeandroid.ui.isle.GlassCard
import ca.cgagnier.wlednativeandroid.ui.isle.Glyph
import ca.cgagnier.wlednativeandroid.ui.isle.GlyphIcon
import ca.cgagnier.wlednativeandroid.ui.isle.IsleBackdrop
import ca.cgagnier.wlednativeandroid.ui.isle.IsleCapsule
import ca.cgagnier.wlednativeandroid.ui.isle.IsleColors
import ca.cgagnier.wlednativeandroid.ui.isle.IsleSlider
import ca.cgagnier.wlednativeandroid.ui.isle.packedToColor
import ca.cgagnier.wlednativeandroid.util.normalizedToPercent
import org.koin.androidx.compose.koinViewModel
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

private const val WHEEL_RING_DP = 26

/** 收藏按钮的半透明渐变与描边。 */
private const val SAVE_BUTTON_GRADIENT_START_ARGB = 0x335FE3E4
private const val SAVE_BUTTON_GRADIENT_END_ARGB = 0x338C7BFF
private const val SAVE_BUTTON_BORDER_ARGB = 0x595FE3E4
private val SaveButtonGradientStart = Color(SAVE_BUTTON_GRADIENT_START_ARGB)
private val SaveButtonGradientEnd = Color(SAVE_BUTTON_GRADIENT_END_ARGB)
private val SaveButtonBorder = Color(SAVE_BUTTON_BORDER_ARGB)

/** 主操作按钮的渐变与深色前景（文字/进度圈压在亮渐变上）。 */
private const val ACTION_GRADIENT_START_ARGB = 0xFF5FE3E4
private const val ACTION_GRADIENT_END_ARGB = 0xFF8C7BFF
private const val ACTION_PROGRESS_ARGB = 0xFF0A0C12
private val ActionGradientStart = Color(ACTION_GRADIENT_START_ARGB)
private val ActionGradientEnd = Color(ACTION_GRADIENT_END_ARGB)
private val ActionProgressColor = Color(ACTION_PROGRESS_ARGB)

/** 亮色选中态（主按钮文字、选中 chip）上的深色文字。 */
private const val ON_ACCENT_DARK_ARGB = 0xFF08090E
private val OnAccentDark = Color(ON_ACCENT_DARK_ARGB)

/** 玻璃卡片/芯片上的白色叠层，按强弱分档。 */
private const val WHITE_OVERLAY_FAINT_ARGB = 0x0FFFFFFF
private const val WHITE_OVERLAY_SOFT_ARGB = 0x14FFFFFF
private const val WHITE_OVERLAY_MEDIUM_ARGB = 0x33FFFFFF
private const val WHITE_OVERLAY_STRONG_ARGB = 0x66FFFFFF
private val WhiteOverlayFaint = Color(WHITE_OVERLAY_FAINT_ARGB)
private val WhiteOverlaySoft = Color(WHITE_OVERLAY_SOFT_ARGB)
private val WhiteOverlayMedium = Color(WHITE_OVERLAY_MEDIUM_ARGB)
private val WhiteOverlayStrong = Color(WHITE_OVERLAY_STRONG_ARGB)

/** 预览画布的深色底，色轮手柄外圈也用同一颜色与背景融合。 */
private const val PREVIEW_CANVAS_BACKGROUND_ARGB = 0xFF07080B
private val PreviewCanvasBackground = Color(PREVIEW_CANVAS_BACKGROUND_ARGB)

/** 预览网格里未点亮灯珠的暗格颜色。 */
private const val PIXEL_CELL_EMPTY_ARGB = 0x16FFFFFF
private val PixelCellEmpty = Color(PIXEL_CELL_EMPTY_ARGB)

/** 工具按钮选中态的底色与描边。 */
private const val TOOL_BUTTON_SELECTED_BACKGROUND_ARGB = 0x2E5FE3E4
private const val TOOL_BUTTON_SELECTED_BORDER_ARGB = 0x805FE3E4
private val ToolButtonSelectedBackground = Color(TOOL_BUTTON_SELECTED_BACKGROUND_ARGB)
private val ToolButtonSelectedBorder = Color(TOOL_BUTTON_SELECTED_BORDER_ARGB)

/** 文字渐变开关刚打开时的默认渐变终点色。 */
private const val DEFAULT_GRADIENT_END = 0x8C7BFF

/** 不透明 alpha，把 `0xRRGGBB` 打包色转成 Compose 颜色时拼上。 */
private val OpaqueAlpha = 0xFF000000.toInt()

private fun opaqueColor(packed: Int): Color = Color(OpaqueAlpha or packed)

/** 拖尾残影百分比上限，与 ViewModel 的钳制一致。 */
private const val TRAIL_MAX_PERCENT = 90

/** 暗部裁剪阈值上限（单通道最大值）。 */
private const val DARK_CUTOFF_MAX = 255

/** 百分比滑杆的取值上限。 */
private const val PERCENT_MAX = 100
private const val PERCENT_MAX_F = 100f

/** 图层文字长度上限，过长在灯珠矩阵上也滚不完。 */
private const val LAYER_TEXT_MAX_LENGTH = 40

/** 图层尺寸百分比下限。 */
private const val LAYER_SIZE_MIN_PERCENT = 10

/** 色轮渐变的色相采样段数（首尾同色闭合，所以采样点多一个）。 */
private const val HUE_WHEEL_SEGMENTS = 36

/** 色轮触摸有效环带：内径/外径相对半径的比例。 */
private const val WHEEL_INNER_TOUCH_RATIO = 0.42f
private const val WHEEL_OUTER_TOUCH_RATIO = 1.05f

/** 预览网格每格的内缩比例，格与格之间留缝。 */
private const val PIXEL_CELL_INSET_RATIO = 0.12f

/** 一圈的度数，HSV 色相换算用。 */
private const val HUE_DEGREES = 360f

/** 色轮取色的饱和度，略低于纯色避免过曝。 */
private const val WHEEL_SATURATION = 0.92f

/** HSV 三个分量（色相/饱和度/明度）的数组长度。 */
private const val HSV_COMPONENT_COUNT = 3

/** `0xRRGGBB` 的掩码，剥掉 alpha 只留颜色分量。 */
private const val RGB_MASK = 0xFFFFFF

/** 创作页一帧的全部界面状态，由 ViewModel 的流收集而来。 */
private data class CreateScreenState(
    val mode: CreateMode,
    val deviceOnline: Boolean,
    val primary: Int,
    val secondary: Int,
    val saturation: Float,
    val speed: Float,
    val layers: List<GraphicLayer>,
    val frameCount: Int,
    val grid: List<Int>,
    val cols: Int,
    val rows: Int,
    val busy: Boolean,
    val status: CreateStatus?,
    val templateColors: List<Int>,
    val paletteTemplates: List<PaletteTemplate>,
    val reverse: Boolean,
    val trailPercent: Int,
    val darkCutoff: Int,
    val background: Int,
)

/** 创作页的全部用户动作，界面只调用、不直接碰 ViewModel。 */
private data class CreateScreenActions(
    val onSelectMode: (CreateMode) -> Unit,
    val onSaveFavorite: () -> Unit,
    val onPickColor: (Boolean, Int) -> Unit,
    val onSaturation: (Float) -> Unit,
    val onSpeed: (Float) -> Unit,
    val onReverse: (Boolean) -> Unit,
    val onTrail: (Int) -> Unit,
    val onDarkCutoff: (Int) -> Unit,
    val onPickBackground: () -> Unit,
    val onAddLayer: (GraphicLayerType) -> Unit,
    val onUpdateLayer: (Long, (GraphicLayer) -> GraphicLayer) -> Unit,
    val onRemoveLayer: (Long) -> Unit,
    val onMoveLayer: (Long, Int) -> Unit,
    val onPickImageLayer: (Long) -> Unit,
    val onEditTemplateColor: (Int) -> Unit,
    val onAddTemplateColor: () -> Unit,
    val onRemoveTemplateColor: (Int) -> Unit,
    val onSaveTemplate: () -> Unit,
    val onDeleteTemplate: (String) -> Unit,
    val onPrimaryAction: () -> Unit,
)

/** 界面本地状态（弹层开关等）的回调，组装动作时注入。 */
private data class CreateScreenLocalCallbacks(
    val onPickImageLayer: (Long) -> Unit,
    val onEditTemplateColor: (Int) -> Unit,
    val onShowBackgroundPicker: () -> Unit,
)

/** 预览重栅格化的触发键，任一字段变化都要刷新预览。 */
private data class PreviewRefreshKey(
    val layers: List<GraphicLayer>,
    val cols: Int,
    val rows: Int,
    val speed: Float,
    val reverse: Boolean,
    val trailPercent: Int,
    val darkCutoff: Int,
    val background: Int,
)

/** 创作页副作用的输入：选中设备、外部打开请求、预览键与待弹提示。 */
private data class CreateScreenEffectsInput(
    val device: DeviceWithState?,
    val openComposerRequest: Int,
    val previewKey: PreviewRefreshKey,
    val status: CreateStatus?,
)

/** 取色弹层的状态与动作。 */
private data class CreateScreenSheetState(
    val templateColorIndex: Int,
    val templateColors: List<Int>,
    val showBackgroundPicker: Boolean,
    val background: Int,
)

private data class CreateScreenSheetActions(
    val onDismissTemplateColor: () -> Unit,
    val onPickTemplateColor: (Int) -> Unit,
    val onDismissBackground: () -> Unit,
    val onPickBackground: (Int) -> Unit,
)

/**
 * 创作工坊：色轮调色 + 自定义图文。
 *
 * 色轮取的两色会实时压到灯上；自定义图文把文字 / 时间 / 图片叠加后按灯珠矩阵
 * 栅格化成 GIF 上传，用 `Image` 效果显示，因此中文与 Emoji 也能正常出现在灯上。
 */
@Composable
fun CreateScreen(
    modifier: Modifier = Modifier,
    openComposerRequest: Int = 0,
    viewModel: CreateViewModel = koinViewModel(),
) {
    val context = LocalContext.current
    val (state, device) = rememberCreateScreenState(viewModel)
    var templateColorIndex by remember { mutableIntStateOf(-1) }
    var imageLayerId by remember { mutableStateOf<Long?>(null) }
    var showBackgroundPicker by remember { mutableStateOf(false) }

    val pickImage = rememberLayerImagePicker(viewModel, imageLayerId) { imageLayerId = null }

    CreateScreenEffects(
        input = CreateScreenEffectsInput(
            device = device,
            openComposerRequest = openComposerRequest,
            previewKey = state.previewRefreshKey(),
            status = state.status,
        ),
        viewModel = viewModel,
        context = context,
    )
    val actions = createScreenActions(
        viewModel = viewModel,
        context = context,
        device = device,
        mode = state.mode,
        local = CreateScreenLocalCallbacks(
            onPickImageLayer = { id ->
                imageLayerId = id
                pickImage.launch("image/*")
            },
            onEditTemplateColor = { templateColorIndex = it },
            onShowBackgroundPicker = { showBackgroundPicker = true },
        ),
    )

    IsleBackdrop(modifier = modifier) {
        CreateScreenBody(state = state, actions = actions)
        CreateScreenSheets(
            state = CreateScreenSheetState(
                templateColorIndex = templateColorIndex,
                templateColors = state.templateColors,
                showBackgroundPicker = showBackgroundPicker,
                background = state.background,
            ),
            actions = CreateScreenSheetActions(
                onDismissTemplateColor = { templateColorIndex = -1 },
                onPickTemplateColor = { viewModel.setTemplateColor(templateColorIndex, it) },
                onDismissBackground = { showBackgroundPicker = false },
                onPickBackground = { viewModel.setBackground(it) },
            ),
        )
    }
}

/** 图片图层的系统选图器，选中后把 Uri 写回对应图层。 */
@Composable
private fun rememberLayerImagePicker(
    viewModel: CreateViewModel,
    imageLayerId: Long?,
    onPickFinished: () -> Unit,
): ManagedActivityResultLauncher<String, Uri?> =
    rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        if (uri != null) {
            imageLayerId?.let { id ->
                viewModel.updateLayer(id) { it.copy(imageUri = uri.toString()) }
            }
        }
        onPickFinished()
    }

/** 收集 ViewModel 的全部流并算出选中设备，返回界面状态与设备。 */
@Composable
private fun rememberCreateScreenState(viewModel: CreateViewModel): Pair<CreateScreenState, DeviceWithState?> {
    val devices by viewModel.devices.collectAsStateWithLifecycle()
    val selectedMac by viewModel.selectedMacAddress.collectAsStateWithLifecycle()
    val mode by viewModel.mode.collectAsStateWithLifecycle()
    val primary by viewModel.primary.collectAsStateWithLifecycle()
    val secondary by viewModel.secondary.collectAsStateWithLifecycle()
    val saturation by viewModel.saturation.collectAsStateWithLifecycle()
    val speed by viewModel.speed.collectAsStateWithLifecycle()
    val layers by viewModel.layers.collectAsStateWithLifecycle()
    val frameCount by viewModel.frameCount.collectAsStateWithLifecycle()
    val grid by viewModel.grid.collectAsStateWithLifecycle()
    val cols by viewModel.gridCols.collectAsStateWithLifecycle()
    val rows by viewModel.gridRows.collectAsStateWithLifecycle()
    val busy by viewModel.busy.collectAsStateWithLifecycle()
    val status by viewModel.status.collectAsStateWithLifecycle()
    val templateColors by viewModel.templateColors.collectAsStateWithLifecycle()
    val paletteTemplates by viewModel.paletteTemplates.collectAsStateWithLifecycle()
    val reverse by viewModel.reverse.collectAsStateWithLifecycle()
    val trailPercent by viewModel.trailPercent.collectAsStateWithLifecycle()
    val darkCutoff by viewModel.darkCutoff.collectAsStateWithLifecycle()
    val background by viewModel.background.collectAsStateWithLifecycle()
    val device = devices.firstOrNull { it.device.macAddress == selectedMac }
    val state = CreateScreenState(
        mode = mode,
        deviceOnline = device?.isOnline == true,
        primary = primary,
        secondary = secondary,
        saturation = saturation,
        speed = speed,
        layers = layers,
        frameCount = frameCount,
        grid = grid,
        cols = cols,
        rows = rows,
        busy = busy,
        status = status,
        templateColors = templateColors,
        paletteTemplates = paletteTemplates,
        reverse = reverse,
        trailPercent = trailPercent,
        darkCutoff = darkCutoff,
        background = background,
    )
    return state to device
}

private fun CreateScreenState.previewRefreshKey(): PreviewRefreshKey = PreviewRefreshKey(
    layers = layers,
    cols = cols,
    rows = rows,
    speed = speed,
    reverse = reverse,
    trailPercent = trailPercent,
    darkCutoff = darkCutoff,
    background = background,
)

@Composable
private fun CreateScreenEffects(input: CreateScreenEffectsInput, viewModel: CreateViewModel, context: Context) {
    LaunchedEffect(input.device) { viewModel.configureGrid(input.device) }
    // 从设备页/灯效库选中「动态字幕」时，自动切到自定义图文分段
    LaunchedEffect(input.openComposerRequest) {
        if (input.openComposerRequest > 0) viewModel.selectMode(CreateMode.PIXEL)
    }
    // 图层或画布尺寸变化后重新栅格化预览
    LaunchedEffect(input.previewKey) {
        viewModel.refreshPreview(context)
    }
    LaunchedEffect(input.status) {
        input.status?.let {
            Toast.makeText(context, it.message, Toast.LENGTH_SHORT).show()
            viewModel.dismissStatus()
        }
    }
}

/** 把 ViewModel 方法与本地弹层回调组装成界面动作。 */
private fun createScreenActions(
    viewModel: CreateViewModel,
    context: Context,
    device: DeviceWithState?,
    mode: CreateMode,
    local: CreateScreenLocalCallbacks,
): CreateScreenActions = CreateScreenActions(
    onSelectMode = viewModel::selectMode,
    onSaveFavorite = { device?.let { viewModel.saveFavorite(it, context) } },
    onPickColor = { isPrimary, color ->
        if (isPrimary) viewModel.setPrimary(color) else viewModel.setSecondary(color)
    },
    onSaturation = viewModel::setSaturation,
    onSpeed = viewModel::setSpeed,
    onReverse = viewModel::setReverse,
    onTrail = viewModel::setTrailPercent,
    onDarkCutoff = viewModel::setDarkCutoff,
    onPickBackground = local.onShowBackgroundPicker,
    onAddLayer = viewModel::addLayer,
    onUpdateLayer = viewModel::updateLayer,
    onRemoveLayer = viewModel::removeLayer,
    onMoveLayer = viewModel::moveLayer,
    onPickImageLayer = local.onPickImageLayer,
    onEditTemplateColor = local.onEditTemplateColor,
    onAddTemplateColor = viewModel::addTemplateColor,
    onRemoveTemplateColor = viewModel::removeTemplateColor,
    onSaveTemplate = {
        if (viewModel.saveTemplate()) {
            Toast.makeText(
                context,
                context.getString(R.string.isle_palette_template_saved),
                Toast.LENGTH_SHORT,
            ).show()
        }
    },
    onDeleteTemplate = viewModel::deleteTemplate,
    onPrimaryAction = {
        val target = device
        if (target == null) {
            Toast.makeText(context, R.string.effects_no_device, Toast.LENGTH_SHORT).show()
        } else if (mode == CreateMode.COLOR) {
            viewModel.applyColors(target)
        } else {
            viewModel.uploadGraphic(target, context)
        }
    },
)

@Composable
private fun CreateScreenBody(state: CreateScreenState, actions: CreateScreenActions) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .statusBarsPadding()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 18.dp),
    ) {
        Text(
            text = stringResource(R.string.isle_create_title),
            style = TextStyle(fontSize = 28.sp, fontWeight = FontWeight.Light, letterSpacing = 1.sp),
            color = IsleColors.TextPrimary,
            modifier = Modifier.padding(top = 6.dp),
        )
        ModeCapsulesRow(mode = state.mode, onSelectMode = actions.onSelectMode)
        DeviceStatusRow(
            deviceOnline = state.deviceOnline,
            showSaveButton = state.mode != CreateMode.TEMPLATE,
            onSaveFavorite = actions.onSaveFavorite,
        )
        CreateModeContent(state = state, actions = actions)
        if (state.mode != CreateMode.TEMPLATE) {
            PrimaryActionRow(mode = state.mode, busy = state.busy, onPrimaryAction = actions.onPrimaryAction)
        }
        CreateHintText(mode = state.mode)
    }
}

@Composable
private fun ModeCapsulesRow(mode: CreateMode, onSelectMode: (CreateMode) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        ModeCapsule(R.string.isle_create_color, mode == CreateMode.COLOR) { onSelectMode(CreateMode.COLOR) }
        ModeCapsule(R.string.isle_create_pixel, mode == CreateMode.PIXEL) { onSelectMode(CreateMode.PIXEL) }
        ModeCapsule(R.string.isle_create_template, mode == CreateMode.TEMPLATE) { onSelectMode(CreateMode.TEMPLATE) }
    }
}

@Composable
private fun ModeCapsule(labelRes: Int, selected: Boolean, onClick: () -> Unit) {
    IsleCapsule(selected = selected, onClick = onClick, contentPadding = 11.dp) {
        Text(stringResource(labelRes), fontSize = 11.5.sp, color = IsleColors.TextPrimary)
    }
}

@Composable
private fun DeviceStatusRow(deviceOnline: Boolean, showSaveButton: Boolean, onSaveFavorite: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp, bottom = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            modifier = Modifier
                .size(7.dp)
                .background(
                    if (deviceOnline) IsleColors.Online else IsleColors.TextMuted,
                    CircleShape,
                ),
        )
        Spacer(Modifier.width(7.dp))
        Text(
            text = if (deviceOnline) {
                stringResource(R.string.isle_status_connected)
            } else {
                stringResource(R.string.isle_status_offline)
            },
            color = IsleColors.TextMuted,
            fontSize = 11.5.sp,
            modifier = Modifier.weight(1f),
        )
        // 色轮调色存入灯效收藏，自定义图文存入本地图文仓库（设备页「动态字幕」可调用）
        if (showSaveButton) {
            SaveButton(onClick = onSaveFavorite)
        }
    }
}

@Composable
private fun CreateModeContent(state: CreateScreenState, actions: CreateScreenActions) {
    when (state.mode) {
        CreateMode.COLOR -> ColorPanel(state = state.toColorPanelState(), actions = actions.toColorPanelActions())

        CreateMode.PIXEL -> GraphicPanel(state = state.toGraphicPanelState(), actions = actions.toGraphicPanelActions())

        CreateMode.TEMPLATE -> TemplatePanel(
            state = state.toTemplatePanelState(),
            actions = actions.toTemplatePanelActions(),
        )
    }
}

@Composable
private fun PrimaryActionRow(mode: CreateMode, busy: Boolean, onPrimaryAction: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        ActionButton(
            label = if (mode == CreateMode.COLOR) {
                stringResource(R.string.isle_apply_colors)
            } else {
                stringResource(R.string.isle_upload_art)
            },
            busy = busy,
            modifier = Modifier.weight(1f),
            onClick = onPrimaryAction,
        )
    }
}

@Composable
private fun CreateHintText(mode: CreateMode) {
    Text(
        text = stringResource(
            when (mode) {
                CreateMode.COLOR -> R.string.isle_color_hint
                CreateMode.PIXEL -> R.string.isle_pixel_hint
                CreateMode.TEMPLATE -> R.string.isle_create_template_hint
            },
        ),
        color = IsleColors.TextMuted,
        fontSize = 11.sp,
        modifier = Modifier.padding(top = 12.dp, bottom = 24.dp),
    )
}

@Composable
private fun CreateScreenSheets(state: CreateScreenSheetState, actions: CreateScreenSheetActions) {
    // 模板色标取色：松手才提交，拖动过程只在弹层里预览
    if (state.templateColorIndex in state.templateColors.indices) {
        ColorPickerSheet(
            title = stringResource(R.string.isle_template_color_title, state.templateColorIndex + 1),
            initial = state.templateColors[state.templateColorIndex],
            onDismiss = actions.onDismissTemplateColor,
            onPick = actions.onPickTemplateColor,
        )
    }
    if (state.showBackgroundPicker) {
        ColorPickerSheet(
            title = stringResource(R.string.isle_graphic_background),
            initial = state.background,
            onDismiss = actions.onDismissBackground,
            onPick = actions.onPickBackground,
        )
    }
}

@Composable
private fun SaveButton(onClick: () -> Unit) {
    Row(
        modifier = Modifier
            .background(
                Brush.linearGradient(listOf(SaveButtonGradientStart, SaveButtonGradientEnd)),
                RoundedCornerShape(999.dp),
            )
            .border(1.dp, SaveButtonBorder, RoundedCornerShape(999.dp))
            .clickable(onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(
            imageVector = Icons.Filled.Star,
            contentDescription = null,
            tint = IsleColors.Cyan,
            modifier = Modifier.size(13.dp),
        )
        Spacer(Modifier.width(5.dp))
        Text(stringResource(R.string.isle_save_favorite), color = IsleColors.TextPrimary, fontSize = 11.5.sp)
    }
}

@Composable
private fun ActionButton(label: String, busy: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Box(
        modifier = modifier
            .height(46.dp)
            .background(
                Brush.linearGradient(listOf(ActionGradientStart, ActionGradientEnd)),
                RoundedCornerShape(16.dp),
            )
            .clickable(enabled = !busy, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        if (busy) {
            CircularProgressIndicator(
                modifier = Modifier.size(18.dp),
                color = ActionProgressColor,
                strokeWidth = 2.dp,
            )
        } else {
            Text(label, color = OnAccentDark, fontSize = 13.5.sp, fontWeight = FontWeight.SemiBold)
        }
    }
}

/** 多色模板面板的状态与动作。 */
private data class TemplatePanelState(val colors: List<Int>, val templates: List<PaletteTemplate>)

private data class TemplatePanelActions(
    val onEditColor: (Int) -> Unit,
    val onAddColor: () -> Unit,
    val onRemoveColor: (Int) -> Unit,
    val onSave: () -> Unit,
    val onDelete: (String) -> Unit,
)

private fun CreateScreenState.toTemplatePanelState(): TemplatePanelState =
    TemplatePanelState(colors = templateColors, templates = paletteTemplates)

private fun CreateScreenActions.toTemplatePanelActions(): TemplatePanelActions = TemplatePanelActions(
    onEditColor = onEditTemplateColor,
    onAddColor = onAddTemplateColor,
    onRemoveColor = onRemoveTemplateColor,
    onSave = onSaveTemplate,
    onDelete = onDeleteTemplate,
)

@Composable
private fun TemplatePanel(state: TemplatePanelState, actions: TemplatePanelActions) {
    GlassCard(modifier = Modifier.fillMaxWidth(), cornerRadius = 26.dp, padding = 18.dp) {
        Text(
            text = stringResource(R.string.isle_palette_template_editor),
            color = IsleColors.TextPrimary,
            fontSize = 16.sp,
        )
        Text(
            text = stringResource(R.string.isle_palette_template_edit_hint),
            color = IsleColors.TextMuted,
            fontSize = 11.sp,
            modifier = Modifier.padding(top = 4.dp),
        )
        // 色标实时预览，与固件上传后的渐变方向一致（从左到右）
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .padding(top = 14.dp)
                .height(46.dp)
                .background(
                    Brush.horizontalGradient(state.colors.map { packedToColor(it) }),
                    RoundedCornerShape(14.dp),
                )
                .border(1.dp, IsleColors.StrokeStrong, RoundedCornerShape(14.dp)),
        )
        TemplateColorRow(colors = state.colors, actions = actions)
        ActionButton(
            label = stringResource(R.string.isle_palette_template_save),
            busy = false,
            modifier = Modifier
                .fillMaxWidth()
                .padding(top = 18.dp),
            onClick = actions.onSave,
        )
    }
    SavedTemplatesCard(templates = state.templates, onDelete = actions.onDelete)
}

@Composable
private fun TemplateColorRow(colors: List<Int>, actions: TemplatePanelActions) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 16.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        colors.forEachIndexed { index, packed ->
            TemplateColorDot(
                packed = packed,
                showRemove = colors.size > PaletteTemplateStore.MIN_COLORS,
                onEdit = { actions.onEditColor(index) },
                onRemove = { actions.onRemoveColor(index) },
            )
        }
        if (colors.size < PaletteTemplateStore.MAX_COLORS) {
            AddTemplateColorButton(onAddColor = actions.onAddColor)
        }
    }
}

@Composable
private fun TemplateColorDot(packed: Int, showRemove: Boolean, onEdit: () -> Unit, onRemove: () -> Unit) {
    Box(contentAlignment = Alignment.Center) {
        Box(
            modifier = Modifier
                .size(42.dp)
                .background(packedToColor(packed), CircleShape)
                .border(1.dp, IsleColors.StrokeStrong, CircleShape)
                .clickable(onClick = onEdit),
        )
        if (showRemove) {
            Box(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .size(16.dp)
                    .background(IsleColors.Surface, CircleShape)
                    .border(1.dp, IsleColors.StrokeStrong, CircleShape)
                    .clickable(onClick = onRemove),
                contentAlignment = Alignment.Center,
            ) {
                Text("×", color = IsleColors.TextSecondary, fontSize = 10.sp)
            }
        }
    }
}

@Composable
private fun AddTemplateColorButton(onAddColor: () -> Unit) {
    Box(
        modifier = Modifier
            .size(42.dp)
            .background(WhiteOverlaySoft, CircleShape)
            .border(1.dp, IsleColors.StrokeStrong, CircleShape)
            .clickable(onClick = onAddColor),
        contentAlignment = Alignment.Center,
    ) {
        GlyphIcon(glyph = Glyph.Plus, size = 16.dp, tint = IsleColors.TextSecondary)
    }
}

@Composable
private fun SavedTemplatesCard(templates: List<PaletteTemplate>, onDelete: (String) -> Unit) {
    GlassCard(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
        cornerRadius = 26.dp,
        padding = 18.dp,
    ) {
        Text(
            text = stringResource(R.string.isle_saved_templates),
            color = IsleColors.TextPrimary,
            fontSize = 16.sp,
        )
        if (templates.isEmpty()) {
            Text(
                text = stringResource(R.string.isle_saved_templates_empty),
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
                modifier = Modifier.padding(top = 6.dp),
            )
        } else {
            templates.forEach { template ->
                SavedTemplateRow(template = template, onDelete = { onDelete(template.id) })
            }
        }
    }
}

@Composable
private fun SavedTemplateRow(template: PaletteTemplate, onDelete: () -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
    ) {
        Box(
            modifier = Modifier
                .width(64.dp)
                .height(28.dp)
                .background(
                    Brush.horizontalGradient(template.colors.map { packedToColor(it) }),
                    RoundedCornerShape(8.dp),
                )
                .border(1.dp, IsleColors.Stroke, RoundedCornerShape(8.dp)),
        )
        Spacer(Modifier.width(10.dp))
        Text(
            text = template.name,
            color = IsleColors.TextPrimary,
            fontSize = 12.5.sp,
            modifier = Modifier.weight(1f),
        )
        Box(
            modifier = Modifier
                .size(32.dp)
                .clickable(onClick = onDelete),
            contentAlignment = Alignment.Center,
        ) {
            GlyphIcon(glyph = Glyph.Trash, size = 15.dp, tint = IsleColors.TextMuted)
        }
    }
}

/** 色轮调色面板的状态与动作。 */
private data class ColorPanelState(val primary: Int, val secondary: Int, val saturation: Float, val speed: Float)

private data class ColorPanelActions(
    val onPick: (Boolean, Int) -> Unit,
    val onSaturation: (Float) -> Unit,
    val onSpeed: (Float) -> Unit,
)

private fun CreateScreenState.toColorPanelState(): ColorPanelState = ColorPanelState(
    primary = primary,
    secondary = secondary,
    saturation = saturation,
    speed = speed,
)

private fun CreateScreenActions.toColorPanelActions(): ColorPanelActions = ColorPanelActions(
    onPick = onPickColor,
    onSaturation = onSaturation,
    onSpeed = onSpeed,
)

@Composable
private fun ColorPanel(state: ColorPanelState, actions: ColorPanelActions) {
    GlassCard(modifier = Modifier.fillMaxWidth(), cornerRadius = 26.dp, padding = 18.dp) {
        Text(
            text = stringResource(R.string.isle_color_tuning),
            color = IsleColors.TextPrimary,
            fontSize = 16.sp,
        )
        ColorWheel(
            primary = state.primary,
            secondary = state.secondary,
            onPick = actions.onPick,
            modifier = Modifier
                .fillMaxWidth()
                .padding(top = 6.dp, bottom = 10.dp)
                .height(236.dp),
        )
        LabeledSlider(
            label = stringResource(R.string.isle_flow_speed),
            glyph = Glyph.Aurora,
            value = state.speed,
            onChange = actions.onSpeed,
        )
        LabeledSlider(
            label = stringResource(R.string.isle_saturation),
            glyph = Glyph.Dropper,
            value = state.saturation,
            onChange = actions.onSaturation,
        )
    }
}

@Composable
private fun LabeledSlider(label: String, glyph: Glyph, value: Float, onChange: (Float) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        GlyphIcon(glyph = glyph, size = 15.dp, tint = IsleColors.TextMuted)
        Spacer(Modifier.width(8.dp))
        Text(label, color = IsleColors.TextSecondary, fontSize = 12.sp, modifier = Modifier.width(72.dp))
        IsleSlider(
            value = value,
            onValueChange = onChange,
            onValueChangeFinished = {},
            modifier = Modifier.weight(1f),
        )
        Text(
            text = "${normalizedToPercent(value)}%",
            color = IsleColors.TextPrimary,
            fontSize = 11.5.sp,
            modifier = Modifier.width(38.dp),
        )
    }
}

@Composable
private fun ColorWheel(primary: Int, secondary: Int, onPick: (Boolean, Int) -> Unit, modifier: Modifier = Modifier) {
    var dragging by remember { mutableIntStateOf(-1) }
    val hues = remember { List(HUE_WHEEL_SEGMENTS + 1) { index -> Color.hue(index / HUE_WHEEL_SEGMENTS.toFloat()) } }

    // pointerInput(Unit) 的手势协程永不重启，会永久捕获首次组合的回调，
    // 这里用 rememberUpdatedState 让它每次都能读到最新的主/副色与回调。
    val currentPrimary by rememberUpdatedState(primary)
    val currentSecondary by rememberUpdatedState(secondary)
    val currentOnPick by rememberUpdatedState(onPick)

    fun pick(pos: Offset, size: Size) {
        val cx = size.width / 2f
        val cy = size.height / 2f
        val dx = pos.x - cx
        val dy = pos.y - cy
        val distance = hypot(dx, dy)
        val outer = size.minDimension / 2f
        if (distance < outer * WHEEL_INNER_TOUCH_RATIO || distance > outer * WHEEL_OUTER_TOUCH_RATIO) return
        var angle = atan2(dy, dx) / (2f * Math.PI.toFloat())
        if (angle < 0f) angle += 1f
        if (dragging == -1) {
            val primaryAngle = hueOf(currentPrimary)
            val secondaryAngle = hueOf(currentSecondary)
            dragging = if (angleDistance(angle, primaryAngle) <= angleDistance(angle, secondaryAngle)) 0 else 1
        }
        currentOnPick(dragging == 0, colorOfHue(angle))
    }

    Canvas(
        modifier = modifier.pointerInput(Unit) {
            detectTapGestures { pos ->
                dragging = -1
                pick(pos, size.toSize())
            }
        }.pointerInput(Unit) {
            detectDragGestures(
                onDragStart = { pos ->
                    dragging = -1
                    pick(pos, size.toSize())
                },
                onDragEnd = { dragging = -1 },
                onDragCancel = { dragging = -1 },
            ) { change, _ -> pick(change.position, size.toSize()) }
        },
    ) {
        val outer = size.minDimension / 2f
        val ringWidth = WHEEL_RING_DP.dp.toPx()
        val ringRadius = outer - ringWidth / 2f
        drawCircle(
            brush = Brush.sweepGradient(hues),
            radius = ringRadius,
            center = center,
            style = Stroke(width = ringWidth),
        )
        // 内圈做一点暗色填充，色环才不像一个悬空的甜甜圈
        drawCircle(
            brush = Brush.radialGradient(
                colors = listOf(WhiteOverlaySoft, Color.Transparent),
                center = center,
                radius = ringRadius - ringWidth * 0.6f,
            ),
            radius = ringRadius - ringWidth * 0.6f,
            center = center,
        )
        listOf(primary, secondary).forEachIndexed { index, color ->
            val angle = hueOf(color) * 2f * Math.PI.toFloat()
            val handle = Offset(
                center.x + cos(angle) * ringRadius,
                center.y + sin(angle) * ringRadius,
            )
            val radius = if (index == 0) 13.dp.toPx() else 10.dp.toPx()
            drawCircle(color = PreviewCanvasBackground, radius = radius + 3.dp.toPx(), center = handle)
            drawCircle(color = Color.White, radius = radius + 1.5f.dp.toPx(), center = handle)
            drawCircle(color = opaqueColor(color), radius = radius, center = handle)
        }
    }
}

/** 自定义图文面板的状态与动作。 */
private data class GraphicPanelState(
    val grid: List<Int>,
    val cols: Int,
    val rows: Int,
    val layers: List<GraphicLayer>,
    val frameCount: Int,
    val speed: Float,
    val reverse: Boolean,
    val trailPercent: Int,
    val darkCutoff: Int,
    val background: Int,
)

private data class GraphicPanelActions(
    val onSpeed: (Float) -> Unit,
    val onReverse: (Boolean) -> Unit,
    val onTrail: (Int) -> Unit,
    val onDarkCutoff: (Int) -> Unit,
    val onPickBackground: () -> Unit,
    val onAddLayer: (GraphicLayerType) -> Unit,
    val onUpdateLayer: (Long, (GraphicLayer) -> GraphicLayer) -> Unit,
    val onRemoveLayer: (Long) -> Unit,
    val onMoveLayer: (Long, Int) -> Unit,
    val onPickImage: (Long) -> Unit,
)

private fun CreateScreenState.toGraphicPanelState(): GraphicPanelState = GraphicPanelState(
    grid = grid,
    cols = cols,
    rows = rows,
    layers = layers,
    frameCount = frameCount,
    speed = speed,
    reverse = reverse,
    trailPercent = trailPercent,
    darkCutoff = darkCutoff,
    background = background,
)

private fun CreateScreenActions.toGraphicPanelActions(): GraphicPanelActions = GraphicPanelActions(
    onSpeed = onSpeed,
    onReverse = onReverse,
    onTrail = onTrail,
    onDarkCutoff = onDarkCutoff,
    onPickBackground = onPickBackground,
    onAddLayer = onAddLayer,
    onUpdateLayer = onUpdateLayer,
    onRemoveLayer = onRemoveLayer,
    onMoveLayer = onMoveLayer,
    onPickImage = onPickImageLayer,
)

@Composable
private fun GraphicPanel(state: GraphicPanelState, actions: GraphicPanelActions) {
    GlassCard(modifier = Modifier.fillMaxWidth(), cornerRadius = 26.dp, padding = 16.dp) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(
                text = stringResource(R.string.isle_pixel_title),
                color = IsleColors.TextPrimary,
                fontSize = 16.sp,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = if (state.frameCount > 1) {
                    stringResource(R.string.isle_graphic_frames, state.frameCount)
                } else {
                    "${state.cols} × ${state.rows}"
                },
                color = IsleColors.TextMuted,
                fontSize = 11.sp,
            )
        }
        GraphicPreviewBox(grid = state.grid, cols = state.cols, rows = state.rows)
        Text(
            text = stringResource(R.string.isle_graphic_layers),
            color = IsleColors.TextSecondary,
            fontSize = 12.sp,
            modifier = Modifier.padding(top = 14.dp),
        )
        state.layers.forEachIndexed { index, layer ->
            GraphicLayerCard(
                layer = layer,
                index = index,
                count = state.layers.size,
                actions = LayerCardActions(
                    onChange = { transform -> actions.onUpdateLayer(layer.id, transform) },
                    onRemove = { actions.onRemoveLayer(layer.id) },
                    onMove = { delta -> actions.onMoveLayer(layer.id, delta) },
                    onPickImage = { actions.onPickImage(layer.id) },
                ),
            )
        }
        AddLayerRow(onAddLayer = actions.onAddLayer)
        GraphicOptionSliders(state = state, actions = actions)
        ReverseBackgroundRow(
            reverse = state.reverse,
            background = state.background,
            onReverse = actions.onReverse,
            onPickBackground = actions.onPickBackground,
        )
    }
}

@Composable
private fun GraphicPreviewBox(grid: List<Int>, cols: Int, rows: Int) {
    // 画布只做预览，不再支持手绘；真实画面在投送时按设备矩阵栅格化。
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp)
            .height(210.dp)
            .background(PreviewCanvasBackground, RoundedCornerShape(14.dp))
            .border(1.dp, WhiteOverlaySoft, RoundedCornerShape(14.dp)),
        contentAlignment = Alignment.Center,
    ) {
        PixelGrid(
            grid = grid,
            cols = cols,
            rows = rows,
            onPaint = null,
            modifier = Modifier
                .fillMaxSize()
                .padding(10.dp),
        )
    }
}

@Composable
private fun AddLayerRow(onAddLayer: (GraphicLayerType) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        ToolButton(Glyph.Text, R.string.isle_graphic_add_text, false) {
            onAddLayer(GraphicLayerType.TEXT)
        }
        ToolButton(Glyph.Timer, R.string.isle_graphic_add_time, false) {
            onAddLayer(GraphicLayerType.TIME)
        }
        ToolButton(Glyph.Sparkle, R.string.isle_graphic_add_image, false) {
            onAddLayer(GraphicLayerType.IMAGE)
        }
    }
}

@Composable
private fun GraphicOptionSliders(state: GraphicPanelState, actions: GraphicPanelActions) {
    LabeledSlider(
        label = stringResource(R.string.isle_graphic_scroll_speed),
        glyph = Glyph.Sync,
        value = state.speed,
        onChange = actions.onSpeed,
    )
    LabeledSlider(
        label = stringResource(R.string.isle_graphic_trail),
        glyph = Glyph.Sparkle,
        value = state.trailPercent / TRAIL_MAX_PERCENT.toFloat(),
        onChange = { value -> actions.onTrail((value * TRAIL_MAX_PERCENT.toFloat()).toInt()) },
    )
    LabeledSlider(
        label = stringResource(R.string.isle_graphic_dark_cutoff),
        glyph = Glyph.Dropper,
        value = state.darkCutoff / DARK_CUTOFF_MAX.toFloat(),
        onChange = { value -> actions.onDarkCutoff((value * DARK_CUTOFF_MAX.toFloat()).toInt()) },
    )
}

@Composable
private fun ReverseBackgroundRow(
    reverse: Boolean,
    background: Int,
    onReverse: (Boolean) -> Unit,
    onPickBackground: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        MiniChip(
            label = stringResource(R.string.isle_graphic_reverse),
            selected = reverse,
            onClick = { onReverse(!reverse) },
        )
        Box(
            modifier = Modifier
                .size(22.dp)
                .background(opaqueColor(background), CircleShape)
                .border(2.dp, WhiteOverlayStrong, CircleShape)
                .clickable(onClick = onPickBackground),
        )
        Text(
            text = stringResource(R.string.isle_graphic_background),
            color = IsleColors.TextSecondary,
            fontSize = 11.sp,
        )
    }
}

/** 单个图层卡片的动作。 */
private data class LayerCardActions(
    val onChange: ((GraphicLayer) -> GraphicLayer) -> Unit,
    val onRemove: () -> Unit,
    val onMove: (Int) -> Unit,
    val onPickImage: () -> Unit,
)

@Composable
private fun GraphicLayerCard(layer: GraphicLayer, index: Int, count: Int, actions: LayerCardActions) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp)
            .background(WhiteOverlayFaint, RoundedCornerShape(14.dp))
            .border(1.dp, IsleColors.Stroke, RoundedCornerShape(14.dp))
            .padding(12.dp),
    ) {
        LayerCardHeader(layer = layer, index = index, count = count, actions = actions)
        when (layer.type) {
            GraphicLayerType.IMAGE -> PickImageText(layer = layer, onPickImage = actions.onPickImage)
            else -> LayerTextEditor(layer = layer, onChange = actions.onChange)
        }
        LayerRegionSliders(layer = layer, onChange = actions.onChange)
        LayerTransformChips(layer = layer, onChange = actions.onChange)
        LayerBlendChips(layer = layer, onChange = actions.onChange)
    }
}

@Composable
private fun LayerCardHeader(layer: GraphicLayer, index: Int, count: Int, actions: LayerCardActions) {
    val typeLabel = when (layer.type) {
        GraphicLayerType.TEXT -> stringResource(R.string.isle_graphic_layer_text)
        GraphicLayerType.TIME -> stringResource(R.string.isle_graphic_layer_time)
        GraphicLayerType.IMAGE -> stringResource(R.string.isle_graphic_layer_image)
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(
            text = "$typeLabel ${index + 1}",
            color = IsleColors.TextPrimary,
            fontSize = 12.5.sp,
            modifier = Modifier.weight(1f),
        )
        Text(
            text = "↑",
            color = if (index > 0) IsleColors.TextSecondary else IsleColors.TextMuted,
            fontSize = 15.sp,
            modifier = Modifier
                .padding(horizontal = 6.dp)
                .clickable(enabled = index > 0) { actions.onMove(-1) },
        )
        Text(
            text = "↓",
            color = if (index < count - 1) IsleColors.TextSecondary else IsleColors.TextMuted,
            fontSize = 15.sp,
            modifier = Modifier
                .padding(horizontal = 6.dp)
                .clickable(enabled = index < count - 1) { actions.onMove(1) },
        )
        Text(
            text = stringResource(R.string.isle_graphic_remove),
            color = IsleColors.TextMuted,
            fontSize = 11.5.sp,
            modifier = Modifier.clickable(onClick = actions.onRemove),
        )
    }
}

@Composable
private fun PickImageText(layer: GraphicLayer, onPickImage: () -> Unit) {
    Text(
        text = stringResource(
            if (layer.imageUri == null) {
                R.string.isle_graphic_pick_image
            } else {
                R.string.isle_graphic_image_selected
            },
        ),
        color = IsleColors.Cyan,
        fontSize = 12.5.sp,
        modifier = Modifier
            .padding(top = 10.dp)
            .clickable(onClick = onPickImage),
    )
}

@Composable
private fun LayerTextEditor(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    BasicTextField(
        value = layer.text,
        onValueChange = { value ->
            if (value.length <= LAYER_TEXT_MAX_LENGTH) onChange { it.copy(text = value) }
        },
        singleLine = true,
        textStyle = TextStyle(color = IsleColors.TextPrimary, fontSize = 13.sp),
        cursorBrush = androidx.compose.ui.graphics.SolidColor(IsleColors.Cyan),
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp)
            .background(WhiteOverlaySoft, RoundedCornerShape(10.dp))
            .padding(horizontal = 10.dp, vertical = 8.dp),
    )
    // 常用表情：直接点选追加到文字末尾，省去切换输入法。
    if (layer.type == GraphicLayerType.TEXT) {
        LayerEmojiRow(layer = layer, onChange = onChange)
    }
    // 时间函数占位符：对齐 PixelForge 的 Available Tokens，点一下追加。
    Text(
        text = stringResource(R.string.isle_graphic_tokens_hint),
        color = IsleColors.TextMuted,
        fontSize = 10.sp,
        modifier = Modifier.padding(top = 10.dp),
    )
    LayerTokenRow(layer = layer, onChange = onChange)
    LayerColorRow(layer = layer, onChange = onChange)
}

@Composable
private fun LayerEmojiRow(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        GRAPHIC_EMOJIS.forEach { emoji ->
            Text(
                text = emoji,
                fontSize = 16.sp,
                modifier = Modifier
                    .clickable {
                        if (layer.text.length + emoji.length <= LAYER_TEXT_MAX_LENGTH) {
                            onChange { it.copy(text = it.text + emoji) }
                        }
                    },
            )
        }
    }
}

@Composable
private fun LayerTokenRow(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 6.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        GRAPHIC_TOKENS.forEach { token ->
            MiniChip(
                label = token,
                selected = false,
                onClick = {
                    if (layer.text.length + token.length <= LAYER_TEXT_MAX_LENGTH) {
                        onChange { it.copy(text = it.text + token) }
                    }
                },
            )
        }
    }
}

@Composable
private fun LayerColorRow(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        GRAPHIC_COLORS.forEach { color ->
            val selected = color == layer.color
            Box(
                modifier = Modifier
                    .size(22.dp)
                    .background(opaqueColor(color), CircleShape)
                    .border(
                        width = if (selected) 2.dp else 1.dp,
                        color = if (selected) Color.White else WhiteOverlayMedium,
                        shape = CircleShape,
                    )
                    .clickable { onChange { it.copy(color = color) } },
            )
        }
    }
}

/** 百分比滑杆：界面 0..1 与图层参数 0..100 之间换算，钳制由调用方决定。 */
@Composable
private fun PercentSlider(labelRes: Int, glyph: Glyph, percent: Int, onPercentChange: (Int) -> Unit) {
    LabeledSlider(
        label = stringResource(labelRes),
        glyph = glyph,
        value = percent / PERCENT_MAX_F,
        onChange = { value -> onPercentChange((value * PERCENT_MAX).toInt()) },
    )
}

@Composable
private fun LayerRegionSliders(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    // 区域对应 WLED 段落的 Start/Stop X/Y：决定这一层能点亮的灯珠矩形。
    PercentSlider(R.string.isle_graphic_region_start_x, Glyph.ChevronRight, layer.startXPercent) { next ->
        onChange { it.copy(startXPercent = next.coerceIn(0, layer.stopXPercent)) }
    }
    PercentSlider(R.string.isle_graphic_region_stop_x, Glyph.ChevronRight, layer.stopXPercent) { next ->
        onChange { it.copy(stopXPercent = next.coerceIn(layer.startXPercent, PERCENT_MAX)) }
    }
    PercentSlider(R.string.isle_graphic_region_start_y, Glyph.Timer, layer.startYPercent) { next ->
        onChange { it.copy(startYPercent = next.coerceIn(0, layer.stopYPercent)) }
    }
    PercentSlider(R.string.isle_graphic_region_stop_y, Glyph.Timer, layer.stopYPercent) { next ->
        onChange { it.copy(stopYPercent = next.coerceIn(layer.startYPercent, PERCENT_MAX)) }
    }
    PercentSlider(R.string.isle_graphic_size, Glyph.Text, layer.sizePercent) { next ->
        onChange { it.copy(sizePercent = next.coerceAtLeast(LAYER_SIZE_MIN_PERCENT)) }
    }
}

@Composable
private fun LayerTransformChips(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = stringResource(R.string.isle_graphic_rotate),
            color = IsleColors.TextSecondary,
            fontSize = 11.sp,
            modifier = Modifier.padding(end = 2.dp),
        )
        GraphicRotation.entries.forEach { rotation ->
            MiniChip(
                label = "${rotation.degrees}°",
                selected = layer.rotation == rotation,
                onClick = { onChange { it.copy(rotation = rotation) } },
            )
        }
        if (layer.type != GraphicLayerType.IMAGE) {
            MiniChip(
                label = stringResource(R.string.isle_graphic_gradient),
                selected = layer.gradientEnd != null,
                onClick = {
                    onChange { it.copy(gradientEnd = if (it.gradientEnd == null) DEFAULT_GRADIENT_END else null) }
                },
            )
        }
    }
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        MiniChip(
            label = stringResource(R.string.isle_graphic_mirror_x),
            selected = layer.mirrorX,
            onClick = { onChange { it.copy(mirrorX = !it.mirrorX) } },
        )
        MiniChip(
            label = stringResource(R.string.isle_graphic_mirror_y),
            selected = layer.mirrorY,
            onClick = { onChange { it.copy(mirrorY = !it.mirrorY) } },
        )
        MiniChip(
            label = stringResource(R.string.isle_graphic_transpose),
            selected = layer.transpose,
            onClick = { onChange { it.copy(transpose = !it.transpose) } },
        )
    }
}

@Composable
private fun LayerBlendChips(layer: GraphicLayer, onChange: ((GraphicLayer) -> GraphicLayer) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(top = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = stringResource(R.string.isle_graphic_blend),
            color = IsleColors.TextSecondary,
            fontSize = 11.sp,
            modifier = Modifier.padding(end = 2.dp),
        )
        GraphicBlend.entries.forEach { blend ->
            MiniChip(
                label = blendLabel(blend),
                selected = layer.blend == blend,
                onClick = { onChange { it.copy(blend = blend) } },
            )
        }
    }
}

@Composable
private fun blendLabel(blend: GraphicBlend): String = stringResource(
    when (blend) {
        GraphicBlend.TOP -> R.string.isle_graphic_blend_top
        GraphicBlend.ADD -> R.string.isle_graphic_blend_add
        GraphicBlend.SCREEN -> R.string.isle_graphic_blend_screen
        GraphicBlend.MULTIPLY -> R.string.isle_graphic_blend_multiply
        GraphicBlend.LIGHTEN -> R.string.isle_graphic_blend_lighten
        GraphicBlend.DARKEN -> R.string.isle_graphic_blend_darken
        GraphicBlend.OVERLAY -> R.string.isle_graphic_blend_overlay
    },
)

@Composable
private fun MiniChip(label: String, selected: Boolean, onClick: () -> Unit) {
    Text(
        text = label,
        color = if (selected) OnAccentDark else IsleColors.TextSecondary,
        fontSize = 10.5.sp,
        modifier = Modifier
            .background(
                if (selected) IsleColors.Cyan else WhiteOverlayFaint,
                RoundedCornerShape(9.dp),
            )
            .border(
                1.dp,
                if (selected) IsleColors.Cyan else IsleColors.Stroke,
                RoundedCornerShape(9.dp),
            )
            .clickable(onClick = onClick)
            .padding(horizontal = 9.dp, vertical = 5.dp),
    )
}

@Composable
private fun ToolButton(glyph: Glyph, labelRes: Int, selected: Boolean, onClick: () -> Unit) {
    Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.clickable(onClick = onClick)) {
        Box(
            modifier = Modifier
                .size(width = 46.dp, height = 34.dp)
                .background(
                    if (selected) ToolButtonSelectedBackground else WhiteOverlayFaint,
                    RoundedCornerShape(10.dp),
                )
                .border(
                    1.dp,
                    if (selected) ToolButtonSelectedBorder else IsleColors.Stroke,
                    RoundedCornerShape(10.dp),
                ),
            contentAlignment = Alignment.Center,
        ) {
            GlyphIcon(
                glyph = glyph,
                size = 16.dp,
                tint = if (selected) IsleColors.Cyan else IsleColors.TextSecondary,
            )
        }
        Text(
            text = stringResource(labelRes),
            color = if (selected) IsleColors.TextPrimary else IsleColors.TextMuted,
            fontSize = 9.5.sp,
            modifier = Modifier.padding(top = 4.dp),
        )
    }
}

@Composable
private fun PixelGrid(
    grid: List<Int>,
    cols: Int,
    rows: Int,
    onPaint: ((Int) -> Unit)?,
    modifier: Modifier = Modifier,
) {
    Canvas(
        modifier = if (onPaint == null) {
            modifier
        } else {
            modifier.pointerInput(cols, rows, grid.size) {
                detectTapGestures { pos ->
                    val cell = minOf(size.width / cols, size.height / rows)
                    if (cell <= 0f) return@detectTapGestures
                    val offsetX = (size.width - cell * cols) / 2f
                    val offsetY = (size.height - cell * rows) / 2f
                    val col = ((pos.x - offsetX) / cell).toInt()
                    val row = ((pos.y - offsetY) / cell).toInt()
                    if (col in 0 until cols && row in 0 until rows) onPaint(row * cols + col)
                }
            }
        },
    ) {
        val cell = minOf(size.width / cols, size.height / rows)
        val offsetX = (size.width - cell * cols) / 2f
        val offsetY = (size.height - cell * rows) / 2f
        for (row in 0 until rows) {
            for (col in 0 until cols) {
                val packed = grid.getOrElse(row * cols + col) { 0 }
                val base = Offset(offsetX + col * cell, offsetY + row * cell)
                val inset = cell * PIXEL_CELL_INSET_RATIO
                drawRect(
                    color = if (packed == 0) PixelCellEmpty else opaqueColor(packed),
                    topLeft = Offset(base.x + inset, base.y + inset),
                    size = Size(cell - inset * 2, cell - inset * 2),
                )
            }
        }
    }
}

// ------------------------------------------------------------------ 色相工具

private fun Color.Companion.hue(h: Float): Color {
    val rgb = android.graphics.Color.HSVToColor(floatArrayOf(h * HUE_DEGREES % HUE_DEGREES, WHEEL_SATURATION, 1f))
    return Color(rgb)
}

private fun colorOfHue(h: Float): Int {
    val rgb = android.graphics.Color.HSVToColor(floatArrayOf(h * HUE_DEGREES % HUE_DEGREES, WHEEL_SATURATION, 1f))
    return rgb and RGB_MASK
}

private fun hueOf(packed: Int): Float {
    val hsv = FloatArray(HSV_COMPONENT_COUNT)
    val (red, green, blue) = packed.unpackRgb()
    android.graphics.Color.RGBToHSV(red, green, blue, hsv)
    return hsv[0] / HUE_DEGREES
}

private fun angleDistance(a: Float, b: Float): Float {
    val d = kotlin.math.abs(a - b) % 1f
    return minOf(d, 1f - d)
}

private fun androidx.compose.ui.unit.IntSize.toSize() =
    androidx.compose.ui.geometry.Size(width.toFloat(), height.toFloat())
