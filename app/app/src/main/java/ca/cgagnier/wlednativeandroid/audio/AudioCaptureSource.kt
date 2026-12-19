package ca.cgagnier.wlednativeandroid.audio

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.projection.MediaProjection
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.annotation.RequiresApi
import co.touchlab.kermit.Logger
import kotlin.math.max

private val logger = Logger.withTag("AudioCaptureSource")

/**
 * 单声道 PCM 采集源。实现必须让 [readMono] 阻塞到读满一帧或出错，
 * 调用方在独立线程里循环读取，不占用主线程。
 */
interface AudioCaptureSource {
    val sampleRate: Int

    fun start(): Boolean

    /** @return 实际读到的样本数；<= 0 表示采集已失败 */
    fun readMono(out: ShortArray): Int

    /**
     * 停录音解除 [readMono] 阻塞，并同步释放投影（注销回调 + stop），
     * 但不 release 录音对象。调用方应先 requestStop、等采集线程退出，
     * 再 [stop] 释放录音，避免 release 与正在执行的 read 并发。
     * 投影同步释放保证新会话启动前旧投影已停，不重叠。
     */
    fun requestStop()

    fun stop()
}

/**
 * 内录其他 App 的媒体声音（Android 10+）。
 *
 * 一次性实例：[start] 只能调用一次，停止（[requestStop]/[stop]）后不得再次
 * [start]——持有的 MediaProjection 一旦 stop 不可复用（Android 14+ 每次
 * 投影会话都要重新授权），重置标志也不能让它恢复有效。重新采集必须取得
 * 新的 MediaProjection 并新建本类实例。
 *
 * `AudioPlaybackCaptureConfiguration` 只接受 `USAGE_MEDIA` / `USAGE_GAME` 等媒体用途，
 * 声明 `allowAudioPlaybackCapture=false` 的 App 不会报错，只会输出静音 ——
 * 静音与否交给用户在界面上判断，不再做自动降级。
 */
@RequiresApi(Build.VERSION_CODES.Q)
class PlaybackCaptureSource(
    private val mediaProjection: MediaProjection,
    // 回调携带来源身份：旧投影迟到的 onStop 只能影响自己的会话，
    // 服务据此校验，不误停已经启动的新会话。
    private val onProjectionStopped: (AudioCaptureSource) -> Unit,
    private val windowSize: Int = DEFAULT_WINDOW_SIZE,
) : AudioCaptureSource {

    override val sampleRate: Int = SAMPLE_RATE

    /**
     * 生命周期状态机，全部在 [lifecycleLock] 内转换：
     * NEW --start 成功--> RUNNING --requestStop/stop--> CLOSED；
     * NEW --start 失败或 requestStop/stop--> CLOSED。CLOSED 为终态，
     * 一次性实例不复活。start/requestStop/stop 因此严格串行，
     * 并发 start 只有一个能进入初始化，start 与 requestStop 不交叉。
     * readMono 不持锁阻塞读（否则 requestStop 无法停录音解除阻塞），
     * 只在锁内取 record 快照；release 与 read 不并发仍靠调用方
     * 先 requestStop、等采集线程退出再 stop（见接口说明）。
     */
    private enum class Lifecycle { NEW, RUNNING, CLOSED }

    private val lifecycleLock = Any()
    private var lifecycle = Lifecycle.NEW
    private var record: AudioRecord? = null
    private var interleaved = ShortArray(windowSize * CHANNELS)
    private var callbackRegistered = false
    private var projectionReleased = false

    /**
     * 永久停止标志：进入 CLOSED 前先置 true 且不再恢复，
     * 已排队的迟到 onStop 回调据此被吞掉。回调在主线程执行，
     * 只读这个 @Volatile 标志、不取 lifecycleLock，避免与
     * 持锁调用 mediaProjection.stop() 的线程互相等待。
     */
    @Volatile private var closing = false

    /** 投影被系统/用户停止（非本类主动释放）：start 初始化途中收到时据此判失败。 */
    @Volatile private var projectionStoppedExternally = false

    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            if (!closing) {
                projectionStoppedExternally = true
                onProjectionStopped(this@PlaybackCaptureSource)
            }
        }
    }

    override fun start(): Boolean = synchronized(lifecycleLock) {
        // 一次性实例：RUNNING 时第二次 start 直接拒绝且不碰正在运行的
        // 录音/投影；CLOSED（已停止或启动失败）同样拒绝，已停止的
        // MediaProjection 重置标志也恢复不了。重新采集新建实例。
        if (lifecycle != Lifecycle.NEW) return@synchronized false
        // 初始化全程在锁内且纳入异常保护：配置构造、缓冲区检查、回调
        // 注册、AudioRecord 创建/启动任一步抛异常都走统一收尾，
        // 不把异常抛给服务、也不漏放局部 AudioRecord 与投影。
        var created: AudioRecord? = null
        try {
            val configuration = AudioPlaybackCaptureConfiguration.Builder(mediaProjection)
                .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
                .addMatchingUsage(AudioAttributes.USAGE_GAME)
                .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
                .build()
            val format = AudioFormat.Builder()
                .setEncoding(ENCODING)
                .setSampleRate(sampleRate)
                .setChannelMask(CHANNEL_MASK)
                .build()
            val minBuffer = AudioRecord.getMinBufferSize(sampleRate, CHANNEL_MASK, ENCODING)
            if (minBuffer <= 0) return@synchronized failStartLocked(created)
            val bufferSize = max(minBuffer, windowSize * CHANNELS * BYTES_PER_SAMPLE)
            // 先置标志再注册：注册抛异常时收尾也会尝试注销（runCatching 兜底），
            // 不漏掉可能已部分注册的回调。
            callbackRegistered = true
            mediaProjection.registerCallback(projectionCallback, Handler(Looper.getMainLooper()))
            created = AudioRecord.Builder()
                .setAudioFormat(format)
                .setBufferSizeInBytes(bufferSize)
                .setAudioPlaybackCaptureConfig(configuration)
                .build()
            if (created.state != AudioRecord.STATE_INITIALIZED) {
                return@synchronized failStartLocked(created)
            }
            created.startRecording()
            if (created.recordingState != AudioRecord.RECORDSTATE_RECORDING) {
                return@synchronized failStartLocked(created)
            }
            // 初始化途中投影已被系统/用户停止：回调通知服务时会话可能
            // 还没建立、被身份校验忽略，这里据标志判启动失败并收尾，
            // 不把已死的投影当成功会话交出去。
            if (projectionStoppedExternally) return@synchronized failStartLocked(created)
            record = created
            lifecycle = Lifecycle.RUNNING
            true
        } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
            // 投影 token 失效或系统版本不支持时，构造/注册/启动会抛异常；
            // 局部 created 尚未发布到 record，必须在这里一并释放。
            // 系统边界保留宽捕获（各厂商实现抛什么不一），但必须留日志。
            logger.e(e) { "playback capture start failed" }
            failStartLocked(created)
        }
    }

    /** 启动失败统一收尾（调用方须持 lifecycleLock）：释放局部录音与投影，进终态。 */
    private fun failStartLocked(created: AudioRecord?): Boolean {
        created?.let { recorder ->
            runCatching { recorder.stop() }
            runCatching { recorder.release() }
        }
        record = null
        lifecycle = Lifecycle.CLOSED
        releaseProjectionLocked()
        return false
    }

    override fun readMono(out: ShortArray): Int {
        val recorder = synchronized(lifecycleLock) { record } ?: return ERROR_NOT_STARTED
        val needed = out.size * CHANNELS
        if (interleaved.size < needed) interleaved = ShortArray(needed)
        val read = recorder.read(interleaved, 0, needed)
        if (read <= 0) return read
        val frames = read / CHANNELS
        for (frame in 0 until frames) {
            val left = interleaved[frame * CHANNELS]
            val right = if (CHANNELS > 1) interleaved[frame * CHANNELS + 1] else left
            out[frame] = ((left.toInt() + right.toInt()) / 2).toShort()
        }
        return frames
    }

    override fun requestStop() {
        synchronized(lifecycleLock) {
            // 先置永久停止标志：已排队未执行的 onStop 回调随后会被吞掉。
            closing = true
            lifecycle = Lifecycle.CLOSED
            // 停录音让阻塞中的 read 返回，不 release（等采集线程退出后 stop 做）。
            record?.let { recorder -> runCatching { recorder.stop() } }
            // 投影同步释放：新会话在旧会话 requestStop 返回后才启动，
            // 两个 MediaProjection 生命周期不重叠。一次性实例进终态后
            // 授权不可能再被使用，未真正开始过也一并释放，不漏投影会话。
            releaseProjectionLocked()
        }
    }

    override fun stop() {
        synchronized(lifecycleLock) {
            closing = true
            lifecycle = Lifecycle.CLOSED
            // 先摘引用再释放：重复 stop 不会二次 release，
            // 迟到的 readMono 也只会看到 null。
            val recorder = record
            record = null
            recorder?.let {
                runCatching { it.stop() }
                runCatching { it.release() }
            }
            // 同 requestStop：终态即释放投影，未开始过也不漏。
            releaseProjectionLocked()
        }
    }

    /** 调用方须持 lifecycleLock；projectionReleased 保证只释放一次。 */
    private fun releaseProjectionLocked() {
        closing = true
        if (projectionReleased) return
        projectionReleased = true
        if (callbackRegistered) {
            runCatching { mediaProjection.unregisterCallback(projectionCallback) }
            callbackRegistered = false
        }
        runCatching { mediaProjection.stop() }
        // closing 不恢复：迟到回调永久吞掉，身份校验再兜一层。
    }

    private companion object {
        const val SAMPLE_RATE = 44_100
        const val CHANNELS = 2
        const val CHANNEL_MASK = AudioFormat.CHANNEL_IN_STEREO
        const val ENCODING = AudioFormat.ENCODING_PCM_16BIT
        const val BYTES_PER_SAMPLE = 2
        const val DEFAULT_WINDOW_SIZE = 1024
    }
}

private const val ERROR_NOT_STARTED = -1
