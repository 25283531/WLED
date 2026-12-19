package ca.cgagnier.wlednativeandroid.ui.create

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Movie
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.net.Uri
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.math.ceil
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** 自定义图文里可以叠加的内容类型。 */
enum class GraphicLayerType { TEXT, TIME, IMAGE }

/** 文字/图片旋转角度，对应上游滚动字幕的 Rotate 参数（0/90/180/270）。 */
enum class GraphicRotation(val degrees: Int) {
    NONE(0),
    ROT90(90),
    ROT180(180),
    ROT270(270),
}

/** 图层叠加方式，取自 WLED 段落的 Blend mode（bm）。 */
enum class GraphicBlend(val mode: PorterDuff.Mode?) {
    TOP(null),
    ADD(PorterDuff.Mode.ADD),
    SCREEN(PorterDuff.Mode.SCREEN),
    MULTIPLY(PorterDuff.Mode.MULTIPLY),
    LIGHTEN(PorterDuff.Mode.LIGHTEN),
    DARKEN(PorterDuff.Mode.DARKEN),
    OVERLAY(PorterDuff.Mode.OVERLAY),
}

/**
 * 一条可叠加的内容。
 *
 * 区域用百分比（0..100）描述，对应 WLED 段落的 Start/Stop X、Start/Stop Y：
 * 也就是这一层能点亮的灯珠矩形范围，与具体灯珠数量无关。
 * [sizePercent] 对文字是字号、对图片是区域内宽度占比。
 * [gradientEnd] 非空时文字用 [color] → [gradientEnd] 的横向渐变（对应 Gradient 开关）。
 */
data class GraphicLayer(
    val id: Long,
    val type: GraphicLayerType,
    val text: String = "",
    val color: Int = 0xFFFFFF,
    val startXPercent: Int = 0,
    val stopXPercent: Int = 100,
    val startYPercent: Int = 0,
    val stopYPercent: Int = 100,
    val sizePercent: Int = 50,
    val imageUri: String? = null,
    val rotation: GraphicRotation = GraphicRotation.NONE,
    val gradientEnd: Int? = null,
    val mirrorX: Boolean = false,
    val mirrorY: Boolean = false,
    val transpose: Boolean = false,
    val blend: GraphicBlend = GraphicBlend.TOP,
)

/** 栅格化后的一帧：行优先的 `0xRRGGBB`，0 表示不发光。 */
data class GraphicFrame(val colors: List<Int>, val delayCentis: Int)

/**
 * 全局播放参数，对应上游 PixelForge 的公共选项。
 *
 * [reverse] = Reverse（反向滚动）、[trailPercent] = Trail（拖尾残影）、
 * [darkCutoff] = Dark Pixel Cutoff（暗部裁剪）、[background] = Background Color。
 */
data class GraphicOptions(
    val scrollSpeed: Float = 0.6f,
    val reverse: Boolean = false,
    val trailPercent: Int = 0,
    val darkCutoff: Int = 0,
    val background: Int = 0x000000,
)

/**
 * 一次渲染的全部输入：设备矩阵尺寸、图层与全局播放参数。
 *
 * @param cols 设备矩阵列数（宽度方向的灯珠数）
 * @param rows 设备矩阵行数
 */
data class GraphicRenderRequest(
    val context: Context,
    val cols: Int,
    val rows: Int,
    val layers: List<GraphicLayer>,
    val options: GraphicOptions = GraphicOptions(),
    val now: Date = Date(),
)

/**
 * 把文字 / 时间 / 图片叠加渲染成灯珠矩阵。
 *
 * 固件自带的滚动字幕只带 5×7 ASCII 字库，中文与 Emoji 无法显示；这里改为
 * 「App 侧用系统字体栅格化 → GIF → 上传给 Image 效果」，因此中文、Emoji、
 * 自定义图片都能显示。内容比图层区域宽时按 1 个灯珠步进生成多帧 GIF，实现跑马灯。
 *
 * 对齐上游 `pixelforge.htm` / `mode_2Dscrollingtext` 的能力：
 * - `#DATE` / `#TIME` / `#DDMM` … 时间函数占位符（含 `0` 前缀补零后缀）
 * - 图层矩形区域（Start/Stop X/Y）、镜像、转置、叠加模式
 * - 单图层旋转 0/90/180/270、横向渐变文字
 * - 全局反向滚动、拖尾、暗部裁剪与背景色
 * - 图片图层若为 GIF，会按自身时长采样成多帧播放（对齐 Image 效果）
 */
object GraphicComposer {

    /**
     * 超采样倍数：含图片的帧把每个灯珠画成 8×8 再取平均，图片细节不容易丢。
     * 纯文字/时间帧改为 1× 直接栅格化，笔画正好 1 颗灯珠宽（见 [renderFrames]）。
     */
    private const val SUPERSAMPLE = 8

    /** GIF 动图采样间隔（毫秒）。 */
    private const val ANIM_FRAME_DELAY_MS = 90

    /** 单次渲染最多生成的 GIF 帧数，避免长内容把内存吃满。 */
    private const val MAX_FRAMES = 96

    /** 图片缓存 LinkedHashMap 的初始容量与负载因子（访问序 LRU）。 */
    private const val IMAGE_CACHE_INITIAL_CAPACITY = 16
    private const val IMAGE_CACHE_LOAD_FACTOR = 0.75f

    /**
     * 图片缓存：预览在后台线程、投送在 Dispatchers.Default 并发访问，
     * 旧写法裸 HashMap 并发读写可损坏结构；且全尺寸解码无上限、
     * 永不淘汰，大图直接吃满内存。改为加锁的有限 LRU（只丢引用、
     * 不 recycle，避免回收正在绘制的图），解码时降采样到上限内。
     */
    private val cacheLock = Any()
    private val bitmapCache =
        LinkedHashMap<String, Bitmap?>(IMAGE_CACHE_INITIAL_CAPACITY, IMAGE_CACHE_LOAD_FACTOR, true)
    private val movieCache =
        LinkedHashMap<String, Movie?>(IMAGE_CACHE_INITIAL_CAPACITY, IMAGE_CACHE_LOAD_FACTOR, true)

    private const val MAX_CACHED_IMAGES = 4
    private const val MAX_DECODE_DIMENSION = 1024

    /** `0xRRGGBB` 的掩码，剥掉 alpha 只留颜色分量。 */
    private const val RGB_MASK = 0xFFFFFF

    /** 单个颜色通道的掩码与上限。 */
    private const val CHANNEL_MASK = 0xFF
    private const val CHANNEL_MAX = 255

    /** 红/绿通道在 `0xRRGGBB` 里的位移。 */
    private const val RED_SHIFT = 16
    private const val GREEN_SHIFT = 8

    /** 百分比参数的取值上限（区域、字号、拖尾等共用）。 */
    private const val PERCENT_MAX = 100
    private const val PERCENT_MAX_F = 100f

    /** 图层尺寸百分比下限，太小文字/图片就糊成一团。 */
    private const val SIZE_PERCENT_MIN = 10

    /** 拖尾残影百分比上限，留一点当前帧不被余晖盖住。 */
    private const val TRAIL_MAX_PERCENT = 90

    /** GIF 帧间隔（百分之一秒）：速度滑杆 0→最慢、1→最快。 */
    private const val MIN_FRAME_DELAY_CENTIS = 4
    private const val MAX_FRAME_DELAY_CENTIS = 12

    /** 字号占区域高度的比例，100% 时仍留边距。 */
    private const val TEXT_HEIGHT_RATIO = 0.82f

    /** 文字字距（em），略拉开避免笔画粘连。 */
    private const val LETTER_SPACING_EM = 0.03f

    /** 多行文字的行高倍数。 */
    private const val LINE_HEIGHT_RATIO = 1.15f

    /** 图片下采样后的亮度补偿倍数 3/2，抵消块平均的细节损失。 */
    private const val BOOST_NUMERATOR = 3
    private const val BOOST_DENOMINATOR = 2

    /** `#TOKEN` 占位符扫描时允许的最长 token 字符数（最长的是 4 字符，留余量）。 */
    private const val MAX_HASH_TOKEN_LENGTH = 6

    /** 不透明 alpha，拼 ARGB 像素时用。 */
    private val OPAQUE_ALPHA = 0xFF000000.toInt()

    private fun rgbOnly(color: Int): Int = color and RGB_MASK

    private fun opaqueColor(color: Int): Int = OPAQUE_ALPHA or rgbOnly(color)

    private fun redChannel(color: Int): Int = (color shr RED_SHIFT) and CHANNEL_MASK

    private fun greenChannel(color: Int): Int = (color shr GREEN_SHIFT) and CHANNEL_MASK

    private fun blueChannel(color: Int): Int = color and CHANNEL_MASK

    private fun packChannels(red: Int, green: Int, blue: Int): Int =
        (red shl RED_SHIFT) or (green shl GREEN_SHIFT) or blue

    private fun androidColorOf(packed: Int): Int =
        Color.rgb(redChannel(packed), greenChannel(packed), blueChannel(packed))

    /** 图层尺寸百分比换成 0..1 比例（文字是字号占比、图片是区域内宽度占比）。 */
    private fun GraphicLayer.sizeFraction(): Float = sizePercent.coerceIn(SIZE_PERCENT_MIN, PERCENT_MAX) / PERCENT_MAX_F

    /** 滚动速度（0..1）换成 GIF 帧间隔，越快间隔越短。 */
    private fun frameDelayCentis(scrollSpeed: Float): Int = (
        MAX_FRAME_DELAY_CENTIS.toFloat() -
            scrollSpeed.coerceIn(0f, 1f) * (MAX_FRAME_DELAY_CENTIS - MIN_FRAME_DELAY_CENTIS).toFloat()
        )
        .roundToInt().coerceIn(MIN_FRAME_DELAY_CENTIS, MAX_FRAME_DELAY_CENTIS)

    /** 文字里可用的函数占位符，投送时替换成当前时间。 */
    fun resolveText(raw: String, now: Date = Date()): String {
        fun fmt(pattern: String): String = SimpleDateFormat(pattern, Locale.getDefault()).format(now)
        val braces = raw
            .replace("{time}", fmt("HH:mm"))
            .replace("{date}", fmt("yyyy-MM-dd"))
            .replace("{week}", fmt("EEE"))
            .replace("{year}", fmt("yyyy"))
            .replace("{month}", fmt("MM"))
            .replace("{day}", fmt("dd"))
            .replace("{hour}", fmt("HH"))
            .replace("{minute}", fmt("mm"))
        return replaceHashTokens(braces, now)
    }

    /**
     * 上游滚动字幕的 `#TOKEN` 语法；`#DATE0` 这类带 `0` 后缀的写法表示补零。
     * 每项是「补零格式 to 不补零格式」，按 token 长度从长到短排列，
     * 避免 `#MO` 抢占 `#MON`。
     */
    private val HASH_TOKEN_PATTERNS: Map<String, Pair<String, String>> = linkedMapOf(
        "DATE" to ("dd.MM.yyyy" to "d.M.yyyy"),
        "DDMM" to ("dd.MM" to "d.M"),
        "MMDD" to ("MM/dd" to "M/d"),
        "TIME" to ("HH:mm:ss" to "H:mm:ss"),
        "HHMM" to ("HH:mm" to "H:mm"),
        "YYYY" to ("yyyy" to "yyyy"),
        "MONL" to ("MMMM" to "MMMM"),
        "DDDD" to ("EEEE" to "EEEE"),
        "MON" to ("MMM" to "MMM"),
        "DAY" to ("EEE" to "EEE"),
        "YY" to ("yy" to "yy"),
        "HH" to ("HH" to "H"),
        "MM" to ("mm" to "m"),
        "SS" to ("ss" to "s"),
        "MO" to ("MM" to "M"),
        "DD" to ("dd" to "d"),
    )

    private fun replaceHashTokens(raw: String, now: Date): String {
        if ('#' !in raw) return raw
        val out = StringBuilder()
        var i = 0
        while (i < raw.length) {
            val (text, next) = hashTokenStep(raw, i, now)
            out.append(text)
            i = next
        }
        return out.toString()
    }

    /** 处理 [start] 处的一个字符或 `#TOKEN`，返回要拼出的文本与下一个待处理下标。 */
    private fun hashTokenStep(raw: String, start: Int, now: Date): Pair<String, Int> {
        if (raw[start] != '#') return raw[start].toString() to start + 1
        var end = start + 1
        while (end < raw.length && end - start <= MAX_HASH_TOKEN_LENGTH && raw[end].isLetterOrDigit()) end++
        val token = raw.substring(start + 1, end).uppercase(Locale.ROOT)
        val key = HASH_TOKEN_PATTERNS.keys.firstOrNull { token.startsWith(it) }
            ?: return "#" to start + 1
        val zero = token.length > key.length && token[key.length] == '0'
        val patterns = HASH_TOKEN_PATTERNS.getValue(key)
        val pattern = if (zero) patterns.first else patterns.second
        val text = SimpleDateFormat(pattern, Locale.getDefault()).format(now)
        return text to start + 1 + key.length + if (zero) 1 else 0
    }

    /** 一次渲染的共享准备：超采样尺寸、各图层画笔与不透明背景色。 */
    private data class PreparedRender(
        val hasImage: Boolean,
        val imageCell: Int,
        val imageWidth: Int,
        val imageHeight: Int,
        val textPaints: List<Paint>,
        val imagePaints: List<Paint>,
        val background: Int,
    )

    /** 图片层超采样画布，帧间复用避免反复分配。 */
    private data class ImageSurface(val bitmap: Bitmap, val canvas: Canvas, val pixels: IntArray)

    /** 灯珠分辨率画布，文字层在上面按 1 颗灯珠栅格化。 */
    private data class LedSurface(val bitmap: Bitmap, val pixels: IntArray)

    /** 一遍文字层绘制的帧上下文；预览时不滚动、居中显示。 */
    private data class TextLayerPass(
        val scrollCounts: List<Int> = emptyList(),
        val frameIndex: Int = 0,
        val frameCount: Int = 1,
        val preview: Boolean = false,
    )

    /**
     * 图片层按 8× 超采样保留细节，下采样成灯珠色块后再叠文字；
     * 文字/时间层始终按 1 颗灯珠栅格化，笔画不会被撑粗（图文混排也一样）。
     */
    private fun prepareRender(request: GraphicRenderRequest): PreparedRender {
        val hasImage = request.layers.any { it.type == GraphicLayerType.IMAGE }
        val imageCell = if (hasImage) SUPERSAMPLE else 1
        val imageWidth = request.cols * imageCell
        val imageHeight = request.rows * imageCell
        return PreparedRender(
            hasImage = hasImage,
            imageCell = imageCell,
            imageWidth = imageWidth,
            imageHeight = imageHeight,
            textPaints = request.layers.map { buildPaint(it, request.rows, 1) },
            imagePaints = if (hasImage) {
                request.layers.map { buildPaint(it, imageHeight, imageCell) }
            } else {
                emptyList()
            },
            background = opaqueColor(request.options.background),
        )
    }

    private fun createImageSurface(prepared: PreparedRender): ImageSurface {
        val bitmap = Bitmap.createBitmap(prepared.imageWidth, prepared.imageHeight, Bitmap.Config.ARGB_8888)
        return ImageSurface(
            bitmap = bitmap,
            canvas = Canvas(bitmap),
            pixels = IntArray(prepared.imageWidth * prepared.imageHeight),
        )
    }

    private fun createLedSurface(request: GraphicRenderRequest): LedSurface = LedSurface(
        bitmap = Bitmap.createBitmap(request.cols, request.rows, Bitmap.Config.ARGB_8888),
        pixels = IntArray(request.cols * request.rows),
    )

    /** 没有图片层时的底色网格。 */
    private fun backgroundGrid(request: GraphicRenderRequest): List<Int> =
        List(request.cols * request.rows) { rgbOnly(request.options.background) }

    /** 在图层区域内绘制：裁剪到区域，并按镜像设置翻转坐标。 */
    private fun withLayerTransform(canvas: Canvas, rect: RectF, layer: GraphicLayer, draw: () -> Unit) {
        canvas.save()
        canvas.clipRect(rect)
        if (layer.mirrorX || layer.mirrorY) {
            canvas.translate(rect.centerX(), rect.centerY())
            canvas.scale(
                if (layer.mirrorX) -1f else 1f,
                if (layer.mirrorY) -1f else 1f,
            )
            canvas.translate(-rect.centerX(), -rect.centerY())
        }
        draw()
        canvas.restore()
    }

    /** 把图片层画在超采样画布上，下采样成灯珠色块作为底。 */
    private fun renderImageBase(
        request: GraphicRenderRequest,
        prepared: PreparedRender,
        surface: ImageSurface,
        frameTimeMs: Int,
    ): List<Int> {
        surface.canvas.drawColor(prepared.background)
        request.layers.forEachIndexed { index, layer ->
            if (layer.type != GraphicLayerType.IMAGE) return@forEachIndexed
            val paint = prepared.imagePaints[index]
            paint.xfermode = layer.blend.mode?.let { PorterDuffXfermode(it) }
            val rect = regionOf(layer, prepared.imageWidth, prepared.imageHeight)
            withLayerTransform(surface.canvas, rect, layer) {
                drawImage(ImageDrawRequest(surface.canvas, request.context, layer, rect, frameTimeMs, paint))
            }
        }
        surface.bitmap.getPixels(
            surface.pixels,
            0,
            prepared.imageWidth,
            0,
            0,
            prepared.imageWidth,
            prepared.imageHeight,
        )
        val geometry = GridGeometry(request.cols, request.rows, prepared.imageCell)
        return sampleGrid(surface.pixels, prepared.imageWidth, geometry, request.options)
    }

    /** 滚动帧的文字偏移；帧数超过上限时按多灯珠步进，保证内容仍能完整滚完一圈。 */
    private fun scrollOffset(scrollCount: Int, frameCount: Int, frameIndex: Int): Int {
        if (scrollCount <= 1) return 0
        val stride = ceil(scrollCount / frameCount.toFloat()).toInt().coerceAtLeast(1)
        val period = ceil(scrollCount / stride.toFloat()).toInt().coerceAtLeast(1)
        return frameIndex % period * stride
    }

    /** 在灯珠画布上按 1× 叠文字/时间层。 */
    private fun drawTextLayers(
        request: GraphicRenderRequest,
        prepared: PreparedRender,
        canvas: Canvas,
        pass: TextLayerPass,
    ) {
        request.layers.forEachIndexed { index, layer ->
            if (layer.type == GraphicLayerType.IMAGE) return@forEachIndexed
            val paint = prepared.textPaints[index]
            paint.xfermode = layer.blend.mode?.let { PorterDuffXfermode(it) }
            val rect = regionOf(layer, request.cols, request.rows)
            val offsetPx = if (pass.preview) {
                0
            } else {
                scrollOffset(pass.scrollCounts[index], pass.frameCount, pass.frameIndex) + 1
            }
            withLayerTransform(canvas, rect, layer) {
                drawText(
                    TextDrawRequest(
                        canvas = canvas,
                        layer = layer,
                        paint = paint,
                        rect = rect,
                        offsetPx = offsetPx,
                        reverse = request.options.reverse,
                        now = request.now,
                        preview = pass.preview,
                    ),
                )
            }
        }
    }

    /** 灯珠色块作为底，再叠文字层，读回一帧 `0xRRGGBB` 网格。 */
    private fun compositeTextLayers(
        request: GraphicRenderRequest,
        prepared: PreparedRender,
        base: List<Int>,
        led: LedSurface,
        pass: TextLayerPass,
    ): List<Int> {
        led.bitmap.setPixels(
            IntArray(request.cols * request.rows) { opaqueColor(base[it]) },
            0,
            request.cols,
            0,
            0,
            request.cols,
            request.rows,
        )
        drawTextLayers(request, prepared, Canvas(led.bitmap), pass)
        led.bitmap.getPixels(led.pixels, 0, request.cols, 0, 0, request.cols, request.rows)
        return led.pixels.map { rgbOnly(it) }
    }

    /** 渲染全部帧：内容比区域宽时生成多帧跑马灯，图片 GIF 按自身时长采样。 */
    fun renderFrames(request: GraphicRenderRequest): List<GraphicFrame> {
        if (request.cols <= 0 || request.rows <= 0) return emptyList()
        val prepared = prepareRender(request)
        val scrollCounts = request.layers.mapIndexed { index, layer ->
            if (layer.type == GraphicLayerType.IMAGE) {
                1
            } else {
                scrollFrameCount(layer, prepared.textPaints[index], request.cols, request.rows, request.now)
            }
        }
        val frameCount = frameCountOf(request.context, request.layers, scrollCounts)
        val delay = frameDelayCentis(request.options.scrollSpeed)
        val imageSurface = createImageSurface(prepared)
        val ledSurface = createLedSurface(request)
        val frames = (0 until frameCount).map { frameIndex ->
            val base = if (prepared.hasImage) {
                renderImageBase(request, prepared, imageSurface, frameIndex * ANIM_FRAME_DELAY_MS)
            } else {
                backgroundGrid(request)
            }
            val pass = TextLayerPass(scrollCounts, frameIndex, frameCount, preview = false)
            GraphicFrame(
                colors = compositeTextLayers(request, prepared, base, ledSurface, pass),
                delayCentis = delay,
            )
        }
        imageSurface.bitmap.recycle()
        ledSurface.bitmap.recycle()
        return applyTrail(frames, request.options.trailPercent)
    }

    private fun frameCountOf(context: Context, layers: List<GraphicLayer>, scrollCounts: List<Int>): Int {
        val animFrames = layers.filter { it.type == GraphicLayerType.IMAGE }
            .maxOfOrNull { gifFrameCount(context, it.imageUri) } ?: 1
        return max(animFrames, scrollCounts.maxOrNull() ?: 1).coerceIn(1, MAX_FRAMES)
    }

    /**
     * 只算发送时会生成的帧数，不渲染任何帧。
     *
     * 预览刷新每次按键/拖滑杆都会触发，旧写法为拿帧数把全部帧
     * （最多 [MAX_FRAMES] 帧、含 8× 超采样图片层）在主线程渲染一遍，
     * 再渲染预览帧，是创作页卡顿的主因。
     */
    fun frameCount(context: Context, cols: Int, rows: Int, layers: List<GraphicLayer>, now: Date = Date()): Int {
        if (cols <= 0 || rows <= 0) return 1
        val scrollCounts = layers.map { layer ->
            if (layer.type == GraphicLayerType.IMAGE) {
                1
            } else {
                scrollFrameCount(layer, buildPaint(layer, rows, 1), cols, rows, now)
            }
        }
        return frameCountOf(context, layers, scrollCounts)
    }

    /** 供界面预览：内容溢出时居中显示，避免第一帧是空白。 */
    fun renderPreview(request: GraphicRenderRequest): List<Int> {
        if (request.cols <= 0 || request.rows <= 0) return emptyList()
        val prepared = prepareRender(request)
        val base = if (prepared.hasImage) {
            val surface = createImageSurface(prepared)
            val sampled = renderImageBase(request, prepared, surface, frameTimeMs = 0)
            surface.bitmap.recycle()
            sampled
        } else {
            backgroundGrid(request)
        }
        val ledSurface = createLedSurface(request)
        val colors = compositeTextLayers(request, prepared, base, ledSurface, TextLayerPass(preview = true))
        ledSurface.bitmap.recycle()
        return colors
    }

    /** 图层区域：把百分比换成画布像素矩形；Transpose 交换 X/Y 的定义。 */
    private fun regionOf(layer: GraphicLayer, width: Int, height: Int): RectF {
        val x1 = layer.startXPercent.coerceIn(0, PERCENT_MAX)
        val x2 = layer.stopXPercent.coerceIn(0, PERCENT_MAX)
        val y1 = layer.startYPercent.coerceIn(0, PERCENT_MAX)
        val y2 = layer.stopYPercent.coerceIn(0, PERCENT_MAX)
        val h1 = if (layer.transpose) y1 else x1
        val h2 = if (layer.transpose) y2 else x2
        val v1 = if (layer.transpose) x1 else y1
        val v2 = if (layer.transpose) x2 else y2
        val left = width * min(h1, h2) / PERCENT_MAX_F
        val right = width * max(h1, h2) / PERCENT_MAX_F
        val top = height * min(v1, v2) / PERCENT_MAX_F
        val bottom = height * max(v1, v2) / PERCENT_MAX_F
        return RectF(left, top, max(right, left + 1f), max(bottom, top + 1f))
    }

    private fun layerText(layer: GraphicLayer, now: Date): String {
        val raw = when (layer.type) {
            GraphicLayerType.TIME -> if (layer.text.isBlank()) "{time}" else layer.text
            else -> layer.text
        }
        return resolveText(raw, now)
    }

    /** 需要多少帧才能让文字完整滚过区域；不溢出时 1 帧。 */
    private fun scrollFrameCount(layer: GraphicLayer, paint: Paint, width: Int, height: Int, now: Date): Int {
        val rect = regionOf(layer, width, height)
        val textWidth = layerText(layer, now).split("\n")
            .maxOfOrNull { paint.measureText(it) } ?: 0f
        if (textWidth <= rect.width()) return 1
        return ceil(textWidth + rect.width()).toInt().coerceAtLeast(2)
    }

    private fun buildPaint(layer: GraphicLayer, baseHeight: Int, cell: Int): Paint {
        // 字号只决定字高，不随字号加粗：100% 时留边距并用常规字重，
        // 否则笔画占 2–3 颗灯珠，m 这类多竖画字母在低分辨率矩阵上糊成一团。
        val size = baseHeight * layer.sizeFraction() * TEXT_HEIGHT_RATIO
        return Paint().apply {
            // 1× 栅格化时关掉抗锯齿，避免边缘半亮像素把笔画撑成 2–3 颗灯珠
            isAntiAlias = cell > 1
            isFakeBoldText = false
            style = Paint.Style.FILL
            hinting = Paint.HINTING_ON
            letterSpacing = LETTER_SPACING_EM
            color = androidColorOf(layer.color)
            textSize = size.coerceAtLeast(cell.toFloat()) // 至少 1 颗灯珠高（8× 时 8px）
            textAlign = Paint.Align.LEFT
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.NORMAL)
        }
    }

    /** 一次文字层绘制的全部输入。 */
    private data class TextDrawRequest(
        val canvas: Canvas,
        val layer: GraphicLayer,
        val paint: Paint,
        val rect: RectF,
        val offsetPx: Int,
        val reverse: Boolean,
        val now: Date,
        val preview: Boolean,
    )

    private fun drawText(request: TextDrawRequest) {
        val layer = request.layer
        val paint = request.paint
        val rect = request.rect
        val text = layerText(layer, request.now)
        if (text.isEmpty()) return
        val lines = text.split("\n")
        val lineHeight = paint.textSize * LINE_HEIGHT_RATIO
        val total = lineHeight * lines.size
        val textWidth = lines.maxOfOrNull { paint.measureText(it) } ?: 0f
        val x = when {
            textWidth <= rect.width() || request.preview -> rect.centerX() - textWidth / 2f
            request.reverse -> rect.left + request.offsetPx - textWidth
            else -> rect.right - request.offsetPx
        }
        val centerY = rect.centerY()
        paint.shader = layer.gradientEnd?.let { end ->
            LinearGradient(
                rect.left,
                0f,
                rect.right,
                0f,
                androidColorOf(layer.color),
                androidColorOf(end),
                Shader.TileMode.CLAMP,
            )
        }
        request.canvas.save()
        request.canvas.rotate(layer.rotation.degrees.toFloat(), rect.centerX(), centerY)
        var baseline = centerY - total / 2f + paint.textSize
        lines.forEach { line ->
            request.canvas.drawText(line, x, baseline, paint)
            baseline += lineHeight
        }
        request.canvas.restore()
    }

    /** 一次图片层绘制的全部输入。 */
    private data class ImageDrawRequest(
        val canvas: Canvas,
        val context: Context,
        val layer: GraphicLayer,
        val rect: RectF,
        val frameTimeMs: Int,
        val paint: Paint,
    )

    /** 图片等比塞进区域的缩放比与目标宽高（不裁剪，短边留空）。 */
    private fun fittedSize(
        contentWidth: Int,
        contentHeight: Int,
        maxWidth: Float,
        maxHeight: Float,
    ): Triple<Float, Float, Float> {
        val scale = min(maxWidth / contentWidth, maxHeight / contentHeight)
        return Triple(scale, contentWidth * scale, contentHeight * scale)
    }

    private fun drawImage(request: ImageDrawRequest) {
        val layer = request.layer
        val rect = request.rect
        val paint = request.paint
        paint.isFilterBitmap = true
        val maxWidth = rect.width() * layer.sizeFraction()
        request.canvas.save()
        request.canvas.rotate(layer.rotation.degrees.toFloat(), rect.centerX(), rect.centerY())
        val movie = loadMovie(request.context, layer.imageUri)
        if (movie != null) {
            val movieWidth = movie.width().coerceAtLeast(1)
            val movieHeight = movie.height().coerceAtLeast(1)
            val (scale, targetWidth, targetHeight) = fittedSize(movieWidth, movieHeight, maxWidth, rect.height())
            val left = rect.centerX() - targetWidth / 2f
            val top = rect.centerY() - targetHeight / 2f
            request.canvas.translate(left, top)
            request.canvas.scale(scale, scale)
            // Movie 非线程安全且被缓存共享：预览与投送并发渲染同一
            // GIF 时 setTime/draw 必须串行，否则帧互相串扰。
            synchronized(movie) {
                movie.setTime(request.frameTimeMs)
                movie.draw(request.canvas, 0f, 0f, paint)
            }
        } else {
            val bitmap = loadBitmap(request.context, layer.imageUri)
            if (bitmap != null) {
                val (_, targetWidth, targetHeight) = fittedSize(bitmap.width, bitmap.height, maxWidth, rect.height())
                val left = rect.centerX() - targetWidth / 2f
                val top = rect.centerY() - targetHeight / 2f
                request.canvas.drawBitmap(
                    bitmap,
                    null,
                    RectF(left, top, left + targetWidth, top + targetHeight),
                    paint,
                )
            }
        }
        request.canvas.restore()
    }

    private fun loadBitmap(context: Context, uri: String?): Bitmap? {
        if (uri.isNullOrBlank()) return null
        synchronized(cacheLock) {
            if (bitmapCache.containsKey(uri)) return bitmapCache[uri]
        }
        // 先读尺寸再降采样解码：灯珠矩阵最多 40×40，8× 超采样也
        // 只需数百像素；原图全尺寸解码（大照片数十 MB）纯属浪费，
        // 还可能在预览时 OOM。解码在锁外做，不堵其他渲染。
        val bitmap = runCatching {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            context.contentResolver.openInputStream(Uri.parse(uri))?.use { stream ->
                BitmapFactory.decodeStream(stream, null, bounds)
            }
            var sampleSize = 1
            while (bounds.outWidth / (sampleSize * 2) >= MAX_DECODE_DIMENSION ||
                bounds.outHeight / (sampleSize * 2) >= MAX_DECODE_DIMENSION
            ) {
                sampleSize *= 2
            }
            val options = BitmapFactory.Options().apply { inSampleSize = sampleSize }
            context.contentResolver.openInputStream(Uri.parse(uri))?.use { stream ->
                BitmapFactory.decodeStream(stream, null, options)
            }
        }.getOrNull()
        // 并发未命中时两路各解码一份：失败的 null 不能覆盖另一路
        // 已写入的成功结果，已有有效值时直接用缓存里的那份。
        return synchronized(cacheLock) {
            val cached = bitmapCache[uri]
            if (cached != null) {
                cached
            } else {
                bitmapCache[uri] = bitmap
                trimCache(bitmapCache)
                bitmap
            }
        }
    }

    private fun <T> trimCache(cache: LinkedHashMap<String, T>) {
        while (cache.size > MAX_CACHED_IMAGES) {
            cache.remove(cache.keys.first())
        }
    }

    @Suppress("DEPRECATION")
    private fun loadMovie(context: Context, uri: String?): Movie? {
        if (uri.isNullOrBlank() || !isGif(context, uri)) return null
        synchronized(cacheLock) {
            if (movieCache.containsKey(uri)) return movieCache[uri]
        }
        val movie = runCatching {
            context.contentResolver.openInputStream(Uri.parse(uri))?.use { stream ->
                Movie.decodeStream(stream)
            }
        }.getOrNull()
        return synchronized(cacheLock) {
            val cached = movieCache[uri]
            if (cached != null) {
                cached
            } else {
                movieCache[uri] = movie
                trimCache(movieCache)
                movie
            }
        }
    }

    private fun isGif(context: Context, uri: String): Boolean {
        val type = runCatching { context.contentResolver.getType(Uri.parse(uri)) }.getOrNull()
        return type == "image/gif" || uri.substringAfterLast('.').equals("gif", ignoreCase = true)
    }

    /** GIF 图层的可播放帧数（按 90ms 一帧采样，上限 [MAX_FRAMES]）。 */
    @Suppress("DEPRECATION")
    private fun gifFrameCount(context: Context, uri: String?): Int {
        val movie = loadMovie(context, uri) ?: return 1
        val duration = movie.duration()
        if (duration <= 0) return 1
        return (duration / ANIM_FRAME_DELAY_MS).coerceIn(1, MAX_FRAMES)
    }

    /** 拖尾：上一帧按比例衰减后与当前帧取较大值，形成余晖。 */
    private fun applyTrail(frames: List<GraphicFrame>, trailPercent: Int): List<GraphicFrame> {
        val trail = trailPercent.coerceIn(0, TRAIL_MAX_PERCENT)
        if (trail == 0 || frames.size <= 1) return frames
        val keep = (PERCENT_MAX - trail) / PERCENT_MAX_F
        var previous: List<Int>? = null
        return frames.map { frame ->
            val blended = previous?.let { prev ->
                frame.colors.mapIndexed { index, color ->
                    maxChannels(fade(prev.getOrElse(index) { 0 }, keep), color)
                }
            } ?: frame.colors
            previous = blended
            frame.copy(colors = blended)
        }
    }

    private fun fade(color: Int, factor: Float): Int = packChannels(
        (redChannel(color) * factor).toInt(),
        (greenChannel(color) * factor).toInt(),
        (blueChannel(color) * factor).toInt(),
    )

    private fun maxChannels(a: Int, b: Int): Int = packChannels(
        max(redChannel(a), redChannel(b)),
        max(greenChannel(a), greenChannel(b)),
        max(blueChannel(a), blueChannel(b)),
    )

    /** 灯珠矩阵尺寸与每个灯珠对应的超采样块边长。 */
    private data class GridGeometry(val cols: Int, val rows: Int, val cell: Int)

    /**
     * 图片层的 8×8 块平均下采样，补一点亮度抵消细节损失；
     * 最后应用 Dark Pixel Cutoff 与 Background Color（对应 PixelForge 的输出处理）。
     * 文字层不走这里 —— 它是下采样之后按 1 颗灯珠直接栅格化的。
     */
    private fun sampleGrid(pixels: IntArray, width: Int, geometry: GridGeometry, options: GraphicOptions): List<Int> {
        val cutoff = options.darkCutoff.coerceIn(0, CHANNEL_MAX)
        val background = rgbOnly(options.background)
        return List(geometry.cols * geometry.rows) { index ->
            val averaged = averageCellColor(pixels, width, geometry, index % geometry.cols, index / geometry.cols)
            val dark = redChannel(averaged) < cutoff &&
                greenChannel(averaged) < cutoff &&
                blueChannel(averaged) < cutoff
            if (dark) background else averaged
        }
    }

    /** 一个灯珠对应的超采样块做通道平均并补亮度，返回打包后的 `0xRRGGBB`。 */
    private fun averageCellColor(pixels: IntArray, width: Int, geometry: GridGeometry, col: Int, row: Int): Int {
        var r = 0
        var g = 0
        var b = 0
        for (dy in 0 until geometry.cell) {
            val rowStart = (row * geometry.cell + dy) * width + col * geometry.cell
            for (dx in 0 until geometry.cell) {
                val color = pixels[rowStart + dx]
                r += redChannel(color)
                g += greenChannel(color)
                b += blueChannel(color)
            }
        }
        val count = geometry.cell * geometry.cell
        return packChannels(boost(r / count), boost(g / count), boost(b / count))
    }

    /** 图片层 8×8 块平均后细节会偏暗，补 1.5 倍亮度。 */
    private fun boost(value: Int): Int = min(CHANNEL_MAX, value * BOOST_NUMERATOR / BOOST_DENOMINATOR)
}
