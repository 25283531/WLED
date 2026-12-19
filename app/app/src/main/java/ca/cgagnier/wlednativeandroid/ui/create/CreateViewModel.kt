package ca.cgagnier.wlednativeandroid.ui.create

import android.content.Context
import android.graphics.Bitmap
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.model.FavoriteEffect
import ca.cgagnier.wlednativeandroid.model.wledapi.Segment
import ca.cgagnier.wlednativeandroid.repository.FavoriteEffectDao
import ca.cgagnier.wlednativeandroid.service.DeviceConnectionManager
import ca.cgagnier.wlednativeandroid.service.api.ApiResponse
import ca.cgagnier.wlednativeandroid.service.api.DeviceApi
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import ca.cgagnier.wlednativeandroid.ui.effects.EffectCatalog
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplate
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplateStore
import ca.cgagnier.wlednativeandroid.ui.effects.packRgb
import ca.cgagnier.wlednativeandroid.ui.effects.unpackRgb
import ca.cgagnier.wlednativeandroid.ui.isle.SelectedDeviceStore
import ca.cgagnier.wlednativeandroid.util.GifEncoder
import ca.cgagnier.wlednativeandroid.util.normalizedToChannel
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.supervisorScope
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt
import android.graphics.Color as AndroidColor

/** 创作工坊的三个分段：色轮调色 / 自定义图文 / 多色模板。 */
enum class CreateMode { COLOR, PIXEL, TEMPLATE }

/** 一条操作结果，交给界面弹提示。 */
data class CreateStatus(val message: String, val isError: Boolean)

/**
 * 按固件英文名反查灯效 id，取不到直接崩。
 *
 * 创作工坊把自定义图文编码成 GIF 上传，再用 `Image` 效果显示。
 * 这个 id 曾经被写死成数字，而固件调整效果槽位后，写死的数字会静默指向另一个效果 ——
 * 38 一度是 Image，槽位对齐后变成 Aurora（极光），表现是「上传的图案显示成极光」，
 * 而且不报错、很难联想到是 id 漂移。改成按名反查，槽位变更自动跟随。
 */
private fun requireEffectId(name: String): Int = EffectCatalog.byName(name)?.id
    ?: error("固件灯效目录缺少「$name」，请重新运行 tools/gen_effect_catalog.py")

private val IMAGE_EFFECT = requireEffectId("Image")

/** `0xRRGGBB` 的掩码，剥掉 alpha 只留颜色分量。 */
private const val RGB_MASK = 0xFFFFFF

/** 模板「添加颜色」候选都已被占用时的兜底色（白色）。 */
private const val DEFAULT_TEMPLATE_COLOR = 0xFFFFFF

/** 不透明 alpha，拼 ARGB 像素时用。 */
private val OPAQUE_ALPHA = 0xFF000000.toInt()

/** 拖尾残影百分比上限，与创作页滑杆一致。 */
private const val TRAIL_MAX_PERCENT = 90

/** 暗部裁剪阈值上限（单通道最大值）。 */
private const val DARK_CUTOFF_MAX = 255

/** 设备矩阵行列的下限，太小栅格化没有意义。 */
private const val MIN_GRID_SIDE = 4

/** 速度滑杆 0..1 换成百分比的倍数。 */
private const val PERCENT_SCALE = 100f

/** HSV 三个分量（色相/饱和度/明度）的数组长度。 */
private const val HSV_COMPONENT_COUNT = 3

/** 色轮下发时明度的小幅提升，抵消饱和度压缩后的发暗。 */
private const val VALUE_BOOST = 0.1f

/** GIF 调色板量化 RGB332：红/绿各保留高 3 位、蓝保留高 2 位。 */
private const val RGB332_RED_GREEN_MASK = 0xE0
private const val RGB332_BLUE_MASK = 0xC0

/** 红/绿通道在 `0xRRGGBB` 里的位移。 */
private const val RED_SHIFT = 16
private const val GREEN_SHIFT = 8

/** HTTP 成功状态码范围，上传响应在此范围内才算成功。 */
private val HTTP_SUCCESS_RANGE = 200..299

private const val DEFAULT_GRID_COLS = 16
private const val DEFAULT_GRID_ROWS = 10
private const val MAX_GRID_SIDE = 40

/** 预览图每个灯珠放大成 6×6 像素，卡片上放大显示时不至于糊成一团。 */
private const val PREVIEW_CELL_SCALE = 6

/** 收藏名截断长度，过长的文字不适合显示在快捷卡片上。 */
private const val FAVORITE_NAME_MAX_LENGTH = 12

/** 创作工坊配色（`0xRRGGBB`）：图文可选色、模板候选与双锚点默认值共用同一套色。 */
private const val COLOR_WHITE_RGB = 0xFFFFFF
private const val COLOR_CYAN_RGB = 0x5FE3E4
private const val COLOR_VIOLET_RGB = 0x8C7BFF
private const val COLOR_PINK_RGB = 0xFF7AD0
private const val COLOR_MINT_RGB = 0x3EE08F
private const val COLOR_AMBER_RGB = 0xFFC46B
private const val COLOR_CORAL_RGB = 0xFF5A5A

/** 模板「添加颜色」候选里的琥珀色，与图文可选色的琥珀略有不同。 */
private const val COLOR_TEMPLATE_AMBER_RGB = 0xFFB46B

/** 色轮饱和度与速度滑杆的默认值（0..1）。 */
private const val DEFAULT_SATURATION = 0.9f
private const val DEFAULT_SPEED = 0.6f

/** 收藏流无人订阅后保持活跃的时长（毫秒），避免频繁重查数据库。 */
private const val FAVORITES_STOP_TIMEOUT_MS = 5_000L

/** 自定义图文里文字/时间层可选的文字颜色。 */
val GRAPHIC_COLORS: List<Int> = listOf(
    COLOR_WHITE_RGB,
    COLOR_CYAN_RGB,
    COLOR_VIOLET_RGB,
    COLOR_PINK_RGB,
    COLOR_MINT_RGB,
    COLOR_AMBER_RGB,
    COLOR_CORAL_RGB,
)

/** 自定义文字里可一键插入的常用表情（App 侧栅格化，不依赖固件字库）。 */
val GRAPHIC_EMOJIS: List<String> = listOf("😀", "😄", "😊", "😍", "😎", "😢", "😡", "🤖", "❤️", "⭐")

/** 上游 PixelForge 支持的时间函数占位符，点一下追加到文字末尾。 */
val GRAPHIC_TOKENS: List<String> = listOf(
    "#TIME", "#HHMM", "#DATE", "#DDMM", "#MMDD", "#YYYY", "#YY",
    "#HH", "#MM", "#SS", "#MO", "#DD", "#MON", "#MONL", "#DAY", "#DDDD",
)

/** 多色模板「添加颜色」时的候选色，尽量不与已有色重复。 */
private val TEMPLATE_ADD_COLORS =
    listOf(COLOR_TEMPLATE_AMBER_RGB, COLOR_MINT_RGB, COLOR_PINK_RGB, COLOR_WHITE_RGB, COLOR_CYAN_RGB)

/**
 * 创作工坊。
 *
 * 色轮调色：两个锚点取色，饱和度统一压缩后再下发，避免选到过曝的纯色。
 * 自定义图文：文字 / 时间 / 图片按设备灯珠矩阵在 App 侧栅格化成 GIF 上传，
 * 用固件的 `Image` 效果播放，因此中文与 Emoji 不依赖固件字库。
 */
class CreateViewModel(
    private val deviceConnectionManager: DeviceConnectionManager,
    private val favoriteEffectDao: FavoriteEffectDao,
    private val selectedDeviceStore: SelectedDeviceStore,
    private val deviceApiFactory: DeviceApiFactory,
    private val paletteTemplateStore: PaletteTemplateStore,
    private val customGraphicStore: CustomGraphicStore,
) : ViewModel() {

    val devices: StateFlow<List<DeviceWithState>> = deviceConnectionManager.allDevicesWithState
    val selectedMacAddress: StateFlow<String?> = selectedDeviceStore.macAddress

    private val _mode = MutableStateFlow(CreateMode.COLOR)
    val mode: StateFlow<CreateMode> = _mode.asStateFlow()

    private val _primary = MutableStateFlow(COLOR_CYAN_RGB)
    val primary: StateFlow<Int> = _primary.asStateFlow()

    private val _secondary = MutableStateFlow(COLOR_VIOLET_RGB)
    val secondary: StateFlow<Int> = _secondary.asStateFlow()

    private val _saturation = MutableStateFlow(DEFAULT_SATURATION)
    val saturation: StateFlow<Float> = _saturation.asStateFlow()

    private val _speed = MutableStateFlow(DEFAULT_SPEED)
    val speed: StateFlow<Float> = _speed.asStateFlow()

    /**
     * 自定义图文的叠加内容。默认放一条文字层，用户可继续叠加时间与图片。
     * 发送时按设备矩阵栅格化，不再区分「自定义文字 / 像素画板」。
     */
    private val _layers = MutableStateFlow(
        listOf(
            GraphicLayer(
                id = 1L,
                type = GraphicLayerType.TEXT,
                text = "LumiIsle",
                color = 0xFFFFFF,
                sizePercent = 45,
            ),
        ),
    )
    val layers: StateFlow<List<GraphicLayer>> = _layers.asStateFlow()

    private var nextLayerId = 2L

    /** 反向滚动（对应 PixelForge 的 Reverse）。 */
    private val _reverse = MutableStateFlow(false)
    val reverse: StateFlow<Boolean> = _reverse.asStateFlow()

    /** 拖尾残影 0..90（对应 Trail）。 */
    private val _trailPercent = MutableStateFlow(0)
    val trailPercent: StateFlow<Int> = _trailPercent.asStateFlow()

    /** 暗部裁剪阈值 0..255（对应 Dark Pixel Cutoff）。 */
    private val _darkCutoff = MutableStateFlow(0)
    val darkCutoff: StateFlow<Int> = _darkCutoff.asStateFlow()

    /** 输出背景色（对应 Background Color）。 */
    private val _background = MutableStateFlow(0x000000)
    val background: StateFlow<Int> = _background.asStateFlow()

    private val _gridCols = MutableStateFlow(DEFAULT_GRID_COLS)
    val gridCols: StateFlow<Int> = _gridCols.asStateFlow()

    private val _gridRows = MutableStateFlow(DEFAULT_GRID_ROWS)
    val gridRows: StateFlow<Int> = _gridRows.asStateFlow()

    /** 0 表示该格不发光；由 [refreshPreview] 按当前图层栅格化后写入。 */
    private val _grid = MutableStateFlow(List(DEFAULT_GRID_COLS * DEFAULT_GRID_ROWS) { 0 })
    val grid: StateFlow<List<Int>> = _grid.asStateFlow()

    private val _frameCount = MutableStateFlow(1)

    /** 发送时会生成的 GIF 帧数，>1 表示内容超宽、会上跑马灯。 */
    val frameCount: StateFlow<Int> = _frameCount.asStateFlow()

    private val _status = MutableStateFlow<CreateStatus?>(null)
    val status: StateFlow<CreateStatus?> = _status.asStateFlow()

    private val _busy = MutableStateFlow(false)
    val busy: StateFlow<Boolean> = _busy.asStateFlow()

    private var previewJob: Job? = null

    /** 手机本地保存的多色模板。 */
    val paletteTemplates: StateFlow<List<PaletteTemplate>> = paletteTemplateStore.templates

    /** 正在编辑的模板色标（`0xRRGGBB`），默认给出三色，用户可增减。 */
    private val _templateColors = MutableStateFlow(listOf(COLOR_CYAN_RGB, COLOR_VIOLET_RGB, COLOR_PINK_RGB))
    val templateColors: StateFlow<List<Int>> = _templateColors.asStateFlow()

    fun setTemplateColor(index: Int, packed: Int) {
        val current = _templateColors.value
        if (index !in current.indices) return
        _templateColors.value = current.toMutableList().apply {
            this[index] = packed and RGB_MASK
        }
    }

    fun addTemplateColor() {
        val current = _templateColors.value
        if (current.size >= PaletteTemplateStore.MAX_COLORS) return
        val candidate = TEMPLATE_ADD_COLORS.firstOrNull { it !in current } ?: DEFAULT_TEMPLATE_COLOR
        _templateColors.value = current + candidate
    }

    fun removeTemplateColor(index: Int) {
        val current = _templateColors.value
        if (current.size <= PaletteTemplateStore.MIN_COLORS || index !in current.indices) return
        _templateColors.value = current.filterIndexed { i, _ -> i != index }
    }

    /** 保存当前色标为模板；成功返回 true，交给界面弹提示。 */
    fun saveTemplate(): Boolean = paletteTemplateStore.add(_templateColors.value) != null

    fun deleteTemplate(id: String) {
        paletteTemplateStore.remove(id)
    }

    val favorites: StateFlow<List<FavoriteEffect>> = favoriteEffectDao.observeAll()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(FAVORITES_STOP_TIMEOUT_MS), emptyList())

    fun selectMode(mode: CreateMode) {
        _mode.value = mode
    }

    fun setPrimary(packedRgb: Int) {
        _primary.value = packedRgb
    }

    fun setSecondary(packedRgb: Int) {
        _secondary.value = packedRgb
    }

    fun setSaturation(value: Float) {
        _saturation.value = value.coerceIn(0f, 1f)
    }

    fun setSpeed(value: Float) {
        _speed.value = value.coerceIn(0f, 1f)
    }

    fun setReverse(value: Boolean) {
        _reverse.value = value
    }

    fun setTrailPercent(value: Int) {
        _trailPercent.value = value.coerceIn(0, TRAIL_MAX_PERCENT)
    }

    fun setDarkCutoff(value: Int) {
        _darkCutoff.value = value.coerceIn(0, DARK_CUTOFF_MAX)
    }

    fun setBackground(packed: Int) {
        _background.value = packed and RGB_MASK
    }

    fun addLayer(type: GraphicLayerType) {
        val layer = when (type) {
            GraphicLayerType.TEXT -> GraphicLayer(
                id = nextLayerId++,
                type = type,
                text = "文字",
                sizePercent = 45,
                startYPercent = 35,
                stopYPercent = 65,
            )

            GraphicLayerType.TIME -> GraphicLayer(
                id = nextLayerId++,
                type = type,
                text = "{time}",
                sizePercent = 45,
                startYPercent = 10,
                stopYPercent = 35,
            )

            GraphicLayerType.IMAGE -> GraphicLayer(
                id = nextLayerId++,
                type = type,
                sizePercent = 70,
            )
        }
        _layers.value = _layers.value + layer
    }

    fun updateLayer(id: Long, transform: (GraphicLayer) -> GraphicLayer) {
        _layers.value = _layers.value.map { if (it.id == id) transform(it) else it }
    }

    fun removeLayer(id: Long) {
        _layers.value = _layers.value.filterNot { it.id == id }
    }

    fun moveLayer(id: Long, delta: Int) {
        val current = _layers.value.toMutableList()
        val index = current.indexOfFirst { it.id == id }
        val target = index + delta
        if (index < 0 || target !in current.indices) return
        val item = current.removeAt(index)
        current.add(target, item)
        _layers.value = current
    }

    /**
     * 画布尺寸跟随设备矩阵：圆形灯管是竖长条，画布也应该是竖的，
     * 否则上传后画面会被压扁。
     */
    fun configureGrid(device: DeviceWithState?) {
        val leds = device?.stateInfo?.info?.leds ?: return
        val cols = leds.width.coerceIn(MIN_GRID_SIDE, MAX_GRID_SIDE)
        val rows = leds.height.coerceIn(MIN_GRID_SIDE, MAX_GRID_SIDE)
        if (cols == _gridCols.value && rows == _gridRows.value) return
        _gridCols.value = cols
        _gridRows.value = rows
    }

    /**
     * 把当前图层叠加结果重新栅格化，供预览画布显示。
     *
     * 旧写法在 LaunchedEffect（主线程）同步渲染全部帧 + 预览帧，
     * 每次按键/拖滑杆都卡主线程。改为后台渲染、取消上一轮未完成的
     * 预览（只保留最新输入），帧数走只算不渲染的 [GraphicComposer.frameCount]。
     */
    fun refreshPreview(context: Context) {
        val appContext = context.applicationContext
        val cols = _gridCols.value
        val rows = _gridRows.value
        val layers = _layers.value
        val options = graphicOptions()
        previewJob?.cancel()
        previewJob = viewModelScope.launch {
            // 拖滑杆/连续输入时合并刷新，避免后台排队渲染过期帧
            delay(PREVIEW_DEBOUNCE_MS)
            val (count, preview) = withContext(Dispatchers.Default) {
                GraphicComposer.frameCount(appContext, cols, rows, layers) to
                    GraphicComposer.renderPreview(GraphicRenderRequest(appContext, cols, rows, layers, options))
            }
            _frameCount.value = count.coerceAtLeast(1)
            _grid.value = preview
        }
    }

    private fun graphicOptions(): GraphicOptions = GraphicOptions(
        // 滑杆 0..100% 映射到原来的 0..20%，曲线见 graphicSpeedFraction
        scrollSpeed = graphicSpeedFraction(_speed.value),
        reverse = _reverse.value,
        trailPercent = _trailPercent.value,
        darkCutoff = _darkCutoff.value,
        background = _background.value,
    )

    fun dismissStatus() {
        _status.value = null
    }

    /** 把色轮选中的两种颜色下发到灯上，同时带上流动速度。 */
    fun applyColors(device: DeviceWithState) {
        val colors = listOf(
            applySaturation(_primary.value),
            applySaturation(_secondary.value),
            listOf(0, 0, 0),
        )
        viewModelScope.launch {
            val ok = deviceConnectionManager.sendSegmentPatch(device.device.macAddress) { segment ->
                segment.copy(
                    colors = colors,
                    effectSpeed = normalizedToChannel(_speed.value),
                )
            }
            _status.value = CreateStatus(
                message = if (ok) "已同步到灯管" else "下发失败，请检查连接",
                isError = !ok,
            )
        }
    }

    /**
     * 自定义图文 -> 多帧 GIF -> 上传 -> 切到 Image 效果。
     *
     * 固件只认设备文件系统里的图片文件，所以必须先上传；上传成功后再把段落名设成文件名。
     * 内容比矩阵宽时生成多帧跑马灯，中文与 Emoji 都能显示。
     */
    fun uploadGraphic(device: DeviceWithState, context: Context) {
        if (_layers.value.isEmpty()) {
            _status.value = CreateStatus("请先添加文字、时间或图片", isError = true)
            return
        }
        // 防重入：旧写法只靠界面禁用按钮，重复触发会两路并发投送、
        // busy 被先完成的一路提前清掉。
        if (_busy.value) return
        _busy.value = true
        val appContext = context.applicationContext
        val layers = _layers.value
        val options = graphicOptions()
        val speed = _speed.value
        viewModelScope.launch {
            try {
                val outcome = uploadToAllDevices(device, appContext, layers, options, speed)
                _status.value = uploadSummary(outcome)
            } finally {
                _busy.value = false
            }
        }
    }

    /** 一次多设备投送的结果：目标台数与逐台失败原因（空表示全部成功）。 */
    private data class UploadOutcome(val targetCount: Int, val failures: List<String>)

    /**
     * 投送到所有在线设备（当前设备优先），逐台上传并切换效果。
     *
     * 多灯同步时 UDP 只同步效果参数、不传图片文件，另一盏没有 GIF 就显示不出来，
     * 因此每台都要单独拿到文件。
     */
    private suspend fun uploadToAllDevices(
        device: DeviceWithState,
        appContext: Context,
        layers: List<GraphicLayer>,
        options: GraphicOptions,
        speed: Float,
    ): UploadOutcome {
        val targets = (listOf(device) + devices.value.filter { it.isOnline })
            .distinctBy { it.device.macAddress }
        val sizes = targets.map { targetGridSize(it) }
        val payloads = renderPayloads(sizes, appContext, layers, options)
        val completed = java.util.concurrent.atomic.AtomicInteger(0)
        val failures: List<String> = supervisorScope {
            targets.mapIndexed { index, target ->
                async {
                    uploadToTarget(target, payloads.getValue(sizes[index]), speed, completed, targets.size)
                }
            }.awaitAll().filterNotNull()
        }
        return UploadOutcome(targets.size, failures)
    }

    /** 每台设备矩阵尺寸不同（G01 17×21、C01 9×23），必须按各自 行列分别渲染。 */
    private fun targetGridSize(target: DeviceWithState): Pair<Int, Int> {
        val leds = target.stateInfo?.info?.leds
        return (leds?.width ?: _gridCols.value).coerceIn(MIN_GRID_SIDE, MAX_GRID_SIDE) to
            (leds?.height ?: _gridRows.value).coerceIn(MIN_GRID_SIDE, MAX_GRID_SIDE)
    }

    /**
     * 相同尺寸共用一份渲染结果，先按尺寸并行渲染再并行上传：
     * 旧写法逐台串行，一台超时（3 次 × 180 秒）堵住后面所有灯。
     * 同一份 GIF 发给不同尺寸的灯会错位跳动，所以按尺寸分组。
     */
    private suspend fun renderPayloads(
        sizes: List<Pair<Int, Int>>,
        appContext: Context,
        layers: List<GraphicLayer>,
        options: GraphicOptions,
    ): Map<Pair<Int, Int>, Result<Pair<ByteArray, String>>> = supervisorScope {
        sizes.distinct().map { (cols, rows) ->
            async(Dispatchers.Default) {
                (cols to rows) to runCatching {
                    val frames = GraphicComposer.renderFrames(
                        GraphicRenderRequest(appContext, cols, rows, layers, options),
                    )
                    require(frames.any { frame -> frame.colors.any { it != 0 } }) {
                        "内容还没有点亮任何灯珠"
                    }
                    val bytes = buildGif(frames, cols, rows)
                    bytes to customGraphicFileName(bytes)
                }
            }
        }.awaitAll().toMap()
    }

    /** 单台投送：上传 GIF 后切换到 Image 效果；失败返回带设备名的提示，成功返回 null。 */
    private suspend fun uploadToTarget(
        target: DeviceWithState,
        payloadResult: Result<Pair<ByteArray, String>>,
        speed: Float,
        completed: java.util.concurrent.atomic.AtomicInteger,
        targetCount: Int,
    ): String? {
        val name = target.device.customName.ifBlank {
            target.device.originalName.ifBlank { target.device.address }
        }
        val payload = payloadResult.getOrElse { error ->
            return "$name：${uploadErrorMessage(error)}"
        }
        val (bytes, fileName) = payload
        val outcome = runCatching {
            val api = deviceApiFactory.create(target.device, UPLOAD_TIMEOUT_SECONDS)
            uploadWithRetries(api, bytes, fileName)
        }
        // runCatching 会吞 CancellationException，必须显式重抛，
        // 否则页面销毁后仍继续给剩余设备投送。
        outcome.exceptionOrNull()?.let { error ->
            if (error is CancellationException) throw error
        }
        val uploaded = outcome.getOrNull()?.code in HTTP_SUCCESS_RANGE
        // 切换效果也在单台兜底内：sendSegmentPatch 抛异常不能让
        // awaitAll 抛、其余灯结果丢失，记为本台「切换效果失败」。
        val applied = if (!uploaded) false else applyImageEffect(target, fileName, speed)
        val done = completed.incrementAndGet()
        _status.value = CreateStatus("正在投送（$done/$targetCount）", isError = false)
        return when {
            !uploaded -> "$name：${uploadErrorMessage(outcome.exceptionOrNull())}"
            !applied -> "$name：图片已上传，但切换效果失败"
            else -> null
        }
    }

    /** 上传失败自动重试；全部失败时抛最后一次的异常（没有异常信息则抛通用错误）。 */
    private suspend fun uploadWithRetries(api: DeviceApi, bytes: ByteArray, fileName: String): ApiResponse<String> {
        var lastError: Throwable? = null
        var response: ApiResponse<String>? = null
        for (attempt in 1..UPLOAD_ATTEMPTS) {
            val attemptResult = runCatching { api.uploadFile(bytes, fileName) }
            attemptResult.exceptionOrNull()?.let { error ->
                // 取消与致命错误不重试、直接上抛，其余网络异常记录后重试
                if (error is CancellationException || error is Error) throw error
                lastError = error
            }
            attemptResult.getOrNull()?.let { response = it }
            if (response?.code in HTTP_SUCCESS_RANGE) break
            if (attempt < UPLOAD_ATTEMPTS) delay(UPLOAD_RETRY_DELAY_MS)
        }
        response?.let { return it }
        lastError?.let { throw it }
        error("upload failed")
    }

    /** 上传成功后把段落切到 Image 效果并指向刚上传的文件；异常记为切换失败。 */
    private suspend fun applyImageEffect(target: DeviceWithState, fileName: String, speed: Float): Boolean {
        val outcome = runCatching {
            deviceConnectionManager.sendSegmentPatch(target.device.macAddress) {
                it.copy(
                    effect = IMAGE_EFFECT,
                    name = fileName,
                    effectSpeed = normalizedToChannel(graphicSpeedFraction(speed)),
                    // 图文按预览排版投送，必须清掉上一灯效/预设遗留的段落方向标志，
                    // 否则 rY 等会把画面上下颠倒（C01 实测）。固件 Image 元数据
                    // 默认值只在 fxdef 时加载，App patch 不带 fxdef，故显式下发。
                    isReversed = false,
                    isMirrored = false,
                    isReversedY = false,
                    isMirroredY = false,
                    isTransposed = false,
                )
            }
        }
        outcome.exceptionOrNull()?.let { error ->
            if (error is CancellationException) throw error
        }
        return outcome.getOrDefault(false)
    }

    private fun uploadSummary(outcome: UploadOutcome): CreateStatus = when {
        outcome.failures.isEmpty() -> CreateStatus(
            if (outcome.targetCount > 1) {
                "自定义图文已投送到 ${outcome.targetCount} 台设备"
            } else {
                "自定义图文已投送"
            },
            isError = false,
        )

        outcome.failures.size == outcome.targetCount ->
            CreateStatus(outcome.failures.joinToString("；"), isError = true)

        else -> CreateStatus(
            "已投送 ${outcome.targetCount - outcome.failures.size}/${outcome.targetCount} 台，" +
                "失败：${outcome.failures.joinToString("；")}",
            isError = true,
        )
    }

    /**
     * 把当前创作存成收藏。
     *
     * 色轮调色存进灯效收藏表；自定义图文存进本地图文仓库（带 GIF 与预览图），
     * 之后可以在设备页的「动态字幕」快捷卡片里调用。
     */
    fun saveFavorite(device: DeviceWithState, context: Context) {
        when (_mode.value) {
            CreateMode.TEMPLATE -> return
            CreateMode.PIXEL -> saveGraphicFavorite(context)
            CreateMode.COLOR -> saveColorFavorite(device)
        }
    }

    private fun saveColorFavorite(device: DeviceWithState) {
        val effectId = currentSegment(device)?.effect ?: 0
        val name = "自定义配色"
        viewModelScope.launch {
            val existing = favoriteEffectDao.findByEffectId(effectId)
            if (existing != null) favoriteEffectDao.delete(existing)
            favoriteEffectDao.insert(
                FavoriteEffect(
                    effectId = effectId,
                    effectName = name,
                    speed = normalizedToChannel(_speed.value),
                    intensity = null,
                    palette = currentSegment(device)?.palette,
                    color1 = applyPacked(_primary.value),
                    color2 = applyPacked(_secondary.value),
                    color3 = 0,
                ),
            )
            _status.value = CreateStatus(
                message = "已收藏「${EffectCatalog.find(effectId)?.nameZh ?: name}」",
                isError = false,
            )
        }
    }

    private fun saveGraphicFavorite(context: Context) {
        if (_layers.value.isEmpty()) {
            _status.value = CreateStatus("请先添加文字、时间或图片", isError = true)
            return
        }
        if (_busy.value) return
        _busy.value = true
        val appContext = context.applicationContext
        val layers = _layers.value
        val options = graphicOptions()
        val cols = _gridCols.value
        val rows = _gridRows.value
        // speed 与收藏名一并快照：后台渲染期间用户继续改内容，
        // 旧写法在协程里读 _speed/_layers，存下的 GIF、速度、
        // 名称可能不是同一时刻的状态。
        val speedPercent = (_speed.value * PERCENT_SCALE).roundToInt()
        val favoriteName = graphicFavoriteName(layers)
        viewModelScope.launch {
            try {
                val outcome = runCatching {
                    withContext(Dispatchers.Default) {
                        val frames = GraphicComposer.renderFrames(
                            GraphicRenderRequest(appContext, cols, rows, layers, options),
                        )
                        require(frames.any { frame -> frame.colors.any { it != 0 } }) {
                            "内容还没有点亮任何灯珠"
                        }
                        val preview = GraphicComposer.renderPreview(
                            GraphicRenderRequest(appContext, cols, rows, layers, options),
                        )
                        customGraphicStore.add(
                            gif = buildGif(frames, cols, rows),
                            preview = previewBitmap(preview, cols, rows),
                            speedPercent = speedPercent,
                            name = favoriteName,
                        )
                    }
                }
                outcome.exceptionOrNull()?.let { error ->
                    if (error is CancellationException) throw error
                }
                _status.value = outcome.fold(
                    onSuccess = {
                        CreateStatus("已收藏自定义图文，可在设备页「动态字幕」中调用", isError = false)
                    },
                    onFailure = {
                        CreateStatus(it.message ?: "收藏失败", isError = true)
                    },
                )
            } finally {
                _busy.value = false
            }
        }
    }

    /** 收藏名优先取第一层文字，便于在快捷卡片上分辨。 */
    private fun graphicFavoriteName(layers: List<GraphicLayer>): String {
        val text = layers
            .firstOrNull { it.type == GraphicLayerType.TEXT }
            ?.text
            ?.trim()
            .orEmpty()
        return if (text.isNotEmpty()) text.take(FAVORITE_NAME_MAX_LENGTH) else "自定义图文"
    }

    /** 把预览网格放大成 PNG，卡片解码后直接铺在缩略图上。 */
    private fun previewBitmap(colors: List<Int>, cols: Int, rows: Int): Bitmap {
        val width = (cols * PREVIEW_CELL_SCALE).coerceAtLeast(1)
        val height = (rows * PREVIEW_CELL_SCALE).coerceAtLeast(1)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val pixels = IntArray(width * height)
        for (y in 0 until height) {
            val row = y / PREVIEW_CELL_SCALE * cols
            for (x in 0 until width) {
                val packed = colors.getOrElse(row + x / PREVIEW_CELL_SCALE) { 0 }
                pixels[y * width + x] = packed or OPAQUE_ALPHA
            }
        }
        bitmap.setPixels(pixels, 0, width, 0, 0, width, height)
        return bitmap
    }

    private fun currentSegment(device: DeviceWithState): Segment? = device.stateInfo?.state?.segment?.firstOrNull()

    private fun applySaturation(packed: Int): List<Int> {
        val hsv = FloatArray(HSV_COMPONENT_COUNT)
        val (red, green, blue) = packed.unpackRgb()
        AndroidColor.RGBToHSV(red, green, blue, hsv)
        val rgb = AndroidColor.HSVToColor(
            floatArrayOf(hsv[0], hsv[1] * _saturation.value, 1f.coerceAtMost(hsv[2] + VALUE_BOOST)),
        )
        return rgb.unpackRgb()
    }

    private fun applyPacked(packed: Int): Int {
        val rgb = applySaturation(packed)
        return packRgb(rgb[0], rgb[1], rgb[2]) ?: packed
    }

    private fun buildGif(frames: List<GraphicFrame>, cols: Int, rows: Int): ByteArray {
        // GIF 只有一张全局调色板：把所有帧的像素统一压到 RGB332（≤256 色）后再建索引。
        val palette = LinkedHashMap<Int, Int>()
        palette[0] = 0
        fun quantize(rgb: Int): Int {
            val r = (rgb shr RED_SHIFT) and RGB332_RED_GREEN_MASK
            val g = (rgb shr GREEN_SHIFT) and RGB332_RED_GREEN_MASK
            val b = rgb and RGB332_BLUE_MASK
            return (r shl RED_SHIFT) or (g shl GREEN_SHIFT) or b
        }
        val encoded = frames.map { frame ->
            val indices = ByteArray(frame.colors.size) { index ->
                val q = quantize(frame.colors[index] and RGB_MASK)
                val slot = palette.getOrPut(q) { palette.size }
                slot.toByte()
            }
            GifEncoder.Frame(indices, frame.delayCentis)
        }
        return GifEncoder.encodeFrames(encoded, cols, rows, palette.keys.toIntArray())
    }
}

private const val PREVIEW_DEBOUNCE_MS = 80L
private const val UPLOAD_TIMEOUT_SECONDS = 180L
private const val UPLOAD_ATTEMPTS = 3
private const val UPLOAD_RETRY_DELAY_MS = 1500L

/** 把英文网络异常翻成用户能懂的中文提示，原始细节保留在括号里便于排查。 */
private fun uploadErrorMessage(error: Throwable?): String {
    val detail = error?.message.orEmpty()
    val friendly = when {
        detail.contains("reset", ignoreCase = true) -> "投送失败：设备连接被重置，请稍后重试"

        detail.contains("timeout", ignoreCase = true) ||
            detail.contains("timed out", ignoreCase = true) -> "投送失败：等待设备响应超时，请稍后重试"

        detail.contains("refused", ignoreCase = true) -> "投送失败：设备拒绝连接，请确认设备在线"

        detail.isBlank() -> "上传失败：设备可能关闭了文件上传"

        else -> "投送失败，请确认设备在线后重试"
    }
    return if (detail.isBlank()) friendly else "$friendly（$detail）"
}
