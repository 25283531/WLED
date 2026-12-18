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
import kotlin.math.max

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

    @Volatile private var record: AudioRecord? = null
    private var interleaved = ShortArray(windowSize * CHANNELS)
    @Volatile private var callbackRegistered = false
    @Volatile private var projectionReleased = false

    /**
     * 永久停止标志：requestStop/stop 置 true 后不再恢复，
     * 已排队的迟到 onStop 回调据此被吞掉。一次性实例不重置。
     */
    @Volatile private var closing = false

    /** 是否已调用过 [start]：一次性实例，第二次 start 直接拒绝。 */
    @Volatile private var started = false

    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            if (!closing) onProjectionStopped(this@PlaybackCaptureSource)
        }
    }

    override fun start(): Boolean {
        // 一次性实例：已 start 过、或已 requestStop/stop 的实例拒绝再 start，
        // 已停止的 MediaProjection 重置标志也恢复不了。重新采集新建实例。
        if (started || closing) return false
        started = true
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
        if (minBuffer <= 0) {
            releaseProjection()
            return false
        }
        val bufferSize = max(minBuffer, windowSize * CHANNELS * BYTES_PER_SAMPLE)
        return try {
            mediaProjection.registerCallback(projectionCallback, Handler(Looper.getMainLooper()))
            callbackRegistered = true
            val created = AudioRecord.Builder()
                .setAudioFormat(format)
                .setBufferSizeInBytes(bufferSize)
                .setAudioPlaybackCaptureConfig(configuration)
                .build()
            if (created.state != AudioRecord.STATE_INITIALIZED) {
                created.release()
                releaseProjection()
                return false
            }
            created.startRecording()
            if (created.recordingState != AudioRecord.RECORDSTATE_RECORDING) {
                created.release()
                releaseProjection()
                return false
            }
            record = created
            true
        } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
            // 投影 token 失效或系统版本不支持时，构造函数会抛异常
            releaseProjection()
            false
        }
    }

    override fun readMono(out: ShortArray): Int {
        val recorder = record ?: return ERROR_NOT_STARTED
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
        // 先置永久停止标志：已排队未执行的 onStop 回调随后会被吞掉。
        closing = true
        // 停录音让阻塞中的 read 返回，不 release（等采集线程退出后 stop 做）。
        record?.let { recorder -> runCatching { recorder.stop() } }
        // 投影同步释放：新会话在旧会话 requestStop 返回后才启动，
        // 两个 MediaProjection 生命周期不重叠。没真正开始过则不碰投影，
        // 否则会把尚未使用的授权直接作废。
        if (record != null || callbackRegistered) releaseProjection()
    }

    override fun stop() {
        closing = true
        // 先摘引用再释放：重复 stop 不会二次 release，
        // 迟到的 readMono 也只会看到 null。
        val recorder = record
        record = null
        recorder?.let {
            runCatching { it.stop() }
            it.release()
        }
        // 没有真正开始过就不要碰 MediaProjection，否则 start() 里的清理会把授权直接作废
        if (recorder != null || callbackRegistered) releaseProjection()
    }

    private fun releaseProjection() {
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
