package ca.cgagnier.wlednativeandroid.service.api

import ca.cgagnier.wlednativeandroid.model.Device
import ca.cgagnier.wlednativeandroid.model.wledapi.Info
import ca.cgagnier.wlednativeandroid.model.wledapi.JsonPost
import ca.cgagnier.wlednativeandroid.model.wledapi.NetworkScan
import ca.cgagnier.wlednativeandroid.model.wledapi.State
import ca.cgagnier.wlednativeandroid.model.wledapi.WledConfig
import ca.cgagnier.wlednativeandroid.shared.SynchronizedObject
import ca.cgagnier.wlednativeandroid.shared.synchronized
import co.touchlab.kermit.Logger
import io.ktor.client.HttpClient
import io.ktor.client.call.body
import io.ktor.client.plugins.HttpTimeout
import io.ktor.client.plugins.onUpload
import io.ktor.client.request.get
import io.ktor.client.request.header
import io.ktor.client.request.post
import io.ktor.client.request.setBody
import io.ktor.client.statement.bodyAsText
import io.ktor.http.ContentType
import io.ktor.http.HttpHeaders
import io.ktor.http.content.ByteArrayContent
import io.ktor.http.content.OutgoingContent
import io.ktor.http.contentType
import io.ktor.http.isSuccess
import io.ktor.utils.io.ByteWriteChannel
import io.ktor.utils.io.writeFully
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.IO
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.serialization.json.Json
import okio.Buffer
import okio.FileSystem
import okio.Path
import kotlin.random.Random
import ca.cgagnier.wlednativeandroid.shared.fileSystem as defaultFileSystem

private val logger = Logger.withTag("DeviceApi")

/**
 * HTTP API of a single WLED device.
 *
 * Non-2xx responses are reported through [ApiResponse]. Transport failures (timeouts, unreachable
 * host, malformed JSON, ...) are thrown. Every member is annotated with `@Throws(Exception::class)`
 * so that these failures surface as Swift errors on iOS instead of terminating the process, which
 * is what Kotlin/Native does for undeclared exceptions crossing into Objective-C/Swift.
 */
interface DeviceApi {
    @Throws(Exception::class)
    suspend fun getInfo(): ApiResponse<Info>

    @Throws(Exception::class)
    suspend fun getState(): ApiResponse<State>

    /**
     * Effect names as advertised by the firmware (`GET /json/effects`).
     *
     * The array index is the effect id used in `seg.fx`, so the returned list doubles as the
     * id -> name table for the device. Entries are never null; reserved slots surface as `RSVD`.
     */
    @Throws(Exception::class)
    suspend fun getEffects(): ApiResponse<List<String>>

    @Throws(Exception::class)
    suspend fun postJson(state: JsonPost): ApiResponse<State>

    /**
     * 读取设备配置（`GET /json/cfg`），返回 App 关心的片段。
     */
    @Throws(Exception::class)
    suspend fun getConfig(): ApiResponse<WledConfig>

    /**
     * 写入设备配置（`POST /json/cfg`）。
     *
     * 固件把请求体合并进 cfg.json；`WledConfig.rb = true` 时保存后立即重启。
     * 设备启用了设置 PIN 时固件返回 401，调用方需要按 [ApiResponse.code] 区分。
     */
    @Throws(Exception::class)
    suspend fun postConfig(config: WledConfig): ApiResponse<String>

    /**
     * 触发一次 WiFi 扫描并返回当前可见网络（`GET /json/net`）。
     *
     * 固件扫描是异步的：扫描中返回空列表，调用方需要轮询。
     */
    @Throws(Exception::class)
    suspend fun scanNetworks(): ApiResponse<NetworkScan>

    /**
     * OTA 写入（`POST /update`）。[onProgress] 报告已发送字节数与总字节数
     * （含 multipart 头），供 UI 显示传输进度；不传则无进度回调。
     */
    @Throws(Exception::class)
    suspend fun updateDevice(
        fileData: ByteArray,
        fileName: String,
        skipValidation: Boolean = false,
        onProgress: ((sentBytes: Long, totalBytes: Long) -> Unit)? = null,
    ): ApiResponse<String>

    /**
     * Chunked OTA (`/ota/begin|chunk|end`): 16 KB raw chunks, each acked by
     * the device before the next is sent, per-chunk retry and offset resync.
     * One giant multipart POST repeatedly stalls on single-core ESP32-C3
     * (AsyncTCP + flash erase share the CPU); flow control fixes that.
     * Default falls back to the legacy multipart upload for old firmware.
     */
    @Throws(Exception::class)
    suspend fun updateDeviceChunked(
        fileData: ByteArray,
        fileName: String,
        skipValidation: Boolean = false,
        onProgress: ((sentBytes: Long, totalBytes: Long) -> Unit)? = null,
    ): ApiResponse<String> = updateDevice(fileData, fileName, skipValidation, onProgress)

    /**
     * Upload a file to the device filesystem (`POST /upload`), used for custom images and
     * playlists. The firmware expects the multipart field name `file`.
     */
    @Throws(Exception::class)
    suspend fun uploadFile(fileData: ByteArray, fileName: String): ApiResponse<String>

    /** 下载设备文件系统中的文件（如 `cfg.json` / `presets.json` 备份）。 */
    @Throws(Exception::class)
    suspend fun downloadFile(fileName: String): ApiResponse<ByteArray>

    /** 重启设备（`GET /reset`）。 */
    @Throws(Exception::class)
    suspend fun reboot(): ApiResponse<String>
}

@Throws(Exception::class)
suspend fun DeviceApi.updateDevice(
    binaryPath: Path,
    fs: FileSystem = defaultFileSystem,
    ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
): ApiResponse<String> {
    val bytes = withContext(ioDispatcher) {
        fs.read(binaryPath) { readByteArray() }
    }
    return updateDevice(bytes, binaryPath.name)
}

class KtorDeviceApi(
    private val baseUrl: String,
    private val httpClient: HttpClient,
    private val fallbackHttpClient: HttpClient? = null,
) : DeviceApi {

    private fun normalizeUrl(path: String): String {
        val base = if (baseUrl.endsWith("/")) baseUrl else "$baseUrl/"
        val relative = if (path.startsWith("/")) path.drop(1) else path
        return "$base$relative"
    }

    @Throws(Exception::class)
    override suspend fun getInfo(): ApiResponse<Info> {
        // 设备重启前后 info 必须现查：禁止共用客户端的缓存应答，
        // 也不复用重启前池子里的旧连接（对端已消失时会在死连接上耗满读超时，
        // OTA 第 3 步探活因此迟迟看不到新版本）。
        val response = try {
            httpClient.get(normalizeUrl("json/info")) {
                header(HttpHeaders.CacheControl, "no-cache")
                header(HttpHeaders.Connection, "close")
            }
        } catch (e: CancellationException) {
            throw e
        } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
            // Fresh-client probe failed: fall back to the shared
            // client once before giving up (also keeps unit tests
            // on their mock engine). 网络边界保留宽捕获（Ktor 各引擎
            // 抛的异常类型不一），但留日志；取消已在上面分流。
            logger.w(e) { "fresh-client info probe failed, trying fallback" }
            val fallback = fallbackHttpClient ?: throw e
            fallback.get(normalizeUrl("json/info")) {
                header(HttpHeaders.CacheControl, "no-cache")
                header(HttpHeaders.Connection, "close")
            }
        }
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<Info>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun getState(): ApiResponse<State> {
        val response = httpClient.get(normalizeUrl("json/state"))
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<State>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun getEffects(): ApiResponse<List<String>> {
        val response = httpClient.get(normalizeUrl("json/effects"))
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<List<String>>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun postJson(state: JsonPost): ApiResponse<State> = retryDeviceWrite { postJsonOnce(state) }

    private suspend fun postJsonOnce(state: JsonPost): ApiResponse<State> {
        val response = httpClient.post(normalizeUrl("json/state")) {
            contentType(ContentType.Application.Json)
            setBody(state)
        }
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<State>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun getConfig(): ApiResponse<WledConfig> {
        val response = httpClient.get(normalizeUrl("json/cfg"))
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<WledConfig>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun postConfig(config: WledConfig): ApiResponse<String> =
        retryDeviceWrite { postConfigOnce(config) }

    private suspend fun postConfigOnce(config: WledConfig): ApiResponse<String> {
        val response = httpClient.post(normalizeUrl("json/cfg")) {
            contentType(ContentType.Application.Json)
            setBody(config)
        }
        val text = response.bodyAsText()
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = text)
        } else {
            ApiResponse(code = response.status.value, errorBody = text)
        }
    }

    @Throws(Exception::class)
    override suspend fun scanNetworks(): ApiResponse<NetworkScan> {
        val response = httpClient.get(normalizeUrl("json/net"))
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<NetworkScan>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun updateDevice(
        fileData: ByteArray,
        fileName: String,
        skipValidation: Boolean,
        onProgress: ((sentBytes: Long, totalBytes: Long) -> Unit)?,
    ): ApiResponse<String> = postMultipart(
        MultipartRequest(
            path = "update",
            extraFields = if (skipValidation) mapOf("skipValidation" to "1") else emptyMap(),
            fieldName = FILE_FIELD_NAME,
            fileName = fileName,
            fileData = fileData,
            pace = true,
            onProgress = onProgress,
        ),
    )

    @Throws(Exception::class)
    override suspend fun updateDeviceChunked(
        fileData: ByteArray,
        fileName: String,
        skipValidation: Boolean,
        onProgress: ((sentBytes: Long, totalBytes: Long) -> Unit)?,
    ): ApiResponse<String> {
        // begin 成功才算会话建立：begin 被拒（忙/PIN/超限）时绝不能发
        // abort，否则会误杀其他客户端正在进行的 OTA 会话。
        var sessionEstablished = false
        var completed = false
        try {
            val begin = postOtaControl(
                "ota/begin?size=${fileData.size}" + if (skipValidation) "&skipValidation=1" else "",
            )
            if (!begin.isSuccessful) return begin
            sessionEstablished = true
            var offset = 0
            while (offset < fileData.size) {
                val end = minOf(offset + OTA_CHUNK_BYTES, fileData.size)
                when (val outcome = uploadChunk(fileData, offset, end)) {
                    is ChunkOutcome.Acked -> offset = outcome.offset
                    is ChunkOutcome.Failed -> return outcome.response
                }
                onProgress?.invoke(offset.toLong(), fileData.size.toLong())
            }
            val finish = postOtaControl("ota/end")
            if (finish.isSuccessful) {
                // 先标记完成再回调进度：设备已写完并重启，
                // 进度回调抛错也不能再发 abort。
                completed = true
                onProgress?.invoke(fileData.size.toLong(), fileData.size.toLong())
            }
            return finish
        } finally {
            // 取消/异常/失败返回都主动 abort，不等固件 60 秒超时清理
            // （期间灯带停驻、BLE 抑制）。内层失败路径已 abort 过的
            // 场景这里再发一次无妨：固件 otaChunkAbort 无会话时为
            // 无操作。watcher 确认新版本后取消上传时设备已重启，
            // abort 同样落到无会话状态。
            if (sessionEstablished && !completed) abortChunkedOtaBestEffort()
        }
    }

    /**
     * 尽力而为地中止 chunked OTA 会话。取消路径下当前协程已取消，
     * 必须切到 [NonCancellable] 才能真正发出请求；同时给 abort
     * 请求加短超时上限，设备已失联/重启时不让它拖住取消收尾
     * （OTA 客户端的请求超时长达 180 秒）。
     */
    private suspend fun abortChunkedOtaBestEffort() {
        withContext(NonCancellable) {
            try {
                withTimeoutOrNull(OTA_ABORT_TIMEOUT_MS) {
                    postOtaControl("ota/abort")
                }
            } catch (e: CancellationException) {
                // 显式取消信号不吞：NonCancellable 只屏蔽调用方取消传播，
                // HTTP 客户端仍可能主动抛 CancellationException，须原样上抛。
                throw e
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                // best-effort：只吞普通异常（网络边界宽捕获），Error 原样上抛；
                // 超时由 withTimeoutOrNull 自行收尾为 null，不进这里。
                // abort 失败仍有固件 60 秒会话清理兜底。
                logger.w(e) { "chunked OTA abort failed (best-effort)" }
            }
        }
    }

    /** 一片的上传结果：设备确认的新偏移，或要直接返回给上层的失败响应。 */
    private sealed interface ChunkOutcome {
        data class Acked(val offset: Int) : ChunkOutcome
        data class Failed(val response: ApiResponse<String>) : ChunkOutcome
    }

    /** 一次 chunk 请求的原始应答（状态 + 正文 + 设备报告的已写偏移）。 */
    private data class ChunkAck(val statusCode: Int, val isSuccessful: Boolean, val text: String, val written: Int?)

    /**
     * 上传 [offset, end) 一片，带逐片重试与偏移重同步。
     * 设备在成功 ack（"OK written=N"）与偏移失配错误（"device has N bytes"）
     * 里都报告已写偏移，统一按它重同步：信任设备而非本地计数，ack 丢失 /
     * 部分写入后才能续发而不是写坏镜像（设备可能落后于我们，也可能已
     * 部分写入本片、领先于 offset 但未到 end）。
     */
    private suspend fun uploadChunk(fileData: ByteArray, offset: Int, end: Int): ChunkOutcome {
        var lastError: Exception? = null
        for (attempt in 1..OTA_CHUNK_ATTEMPTS) {
            try {
                val ack = postOtaChunk(fileData, offset, end)
                evaluateChunkAck(ack, offset, end, attempt)?.let { return it }
            } catch (e: CancellationException) {
                throw e
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                // 网络边界保留宽捕获：单片失败只重试本片，取消已分流；留日志。
                logger.w(e) { "OTA chunk at $offset attempt $attempt failed" }
                lastError = e
            }
            if (attempt < OTA_CHUNK_ATTEMPTS) delay(OTA_CHUNK_RETRY_DELAY_MS)
        }
        runCatching { postOtaControl("ota/abort") }
        throw lastError ?: error("chunk upload failed at $offset")
    }

    private suspend fun postOtaChunk(fileData: ByteArray, offset: Int, end: Int): ChunkAck {
        val response = httpClient.post(normalizeUrl("ota/chunk?offset=$offset")) {
            setBody(
                ByteArrayContent(
                    bytes = fileData.copyOfRange(offset, end),
                    contentType = ContentType.Application.OctetStream,
                ),
            )
        }
        val text = response.bodyAsText()
        return ChunkAck(
            statusCode = response.status.value,
            isSuccessful = response.status.isSuccess(),
            text = text,
            written = parseOtaWritten(text),
        )
    }

    /**
     * 判定一片应答：返回非空结果表示本片结束（确认或失败），
     * 返回 null 表示无可信进展、应重试本片（最后一轮则在此转成失败）。
     */
    private suspend fun evaluateChunkAck(ack: ChunkAck, offset: Int, end: Int, attempt: Int): ChunkOutcome? {
        val written = ack.written
        when {
            // 设备报告的偏移超过本片末尾 = 协议异常，
            // 不能快进跳过从未发送的字节。409 而非透传
            // 成功响应的 200，避免上层误报升级成功。
            written != null && written > end -> {
                runCatching { postOtaControl("ota/abort") }
                return ChunkOutcome.Failed(
                    ApiResponse(
                        code = HTTP_CONFLICT,
                        errorBody = "offset mismatch: device has $written bytes, sent up to $end",
                    ),
                )
            }

            // 本片范围内且与当前偏移不同：按设备实际偏移
            // 重新同步（落后补发、部分写入后从断点续发）。
            written != null && written in 0..end && written != offset -> {
                return ChunkOutcome.Acked(written)
            }

            // 其余情况重试本片：报告无进展（written == offset）、
            // 成功 ack 缺 written（固件正常 ack 恒带偏移，
            // 缺失不能默认本片已写完；重试靠设备端重复片
            // 识别/偏移失配安全收敛）、无偏移的错误响应。
            else -> Unit
        }
        if (attempt < OTA_CHUNK_ATTEMPTS) return null
        runCatching { postOtaControl("ota/abort") }
        return ChunkOutcome.Failed(
            if (ack.isSuccessful) {
                // 成功响应却始终拿不到可信偏移：按冲突失败，
                // 不能把 200 透传给上层误报成功。
                ApiResponse(
                    code = HTTP_CONFLICT,
                    errorBody = "chunk ack missing written offset at $offset: ${ack.text}",
                )
            } else {
                ApiResponse(code = ack.statusCode, errorBody = ack.text)
            },
        )
    }

    private suspend fun postOtaControl(path: String): ApiResponse<String> {
        val response = httpClient.post(normalizeUrl(path))
        val text = response.bodyAsText()
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = text)
        } else {
            ApiResponse(code = response.status.value, errorBody = text)
        }
    }

    private fun parseOtaWritten(text: String): Int? =
        Regex("""written=(\d+)""").find(text)?.groupValues?.get(1)?.toIntOrNull()
            // Offset-mismatch errors embed the device offset in prose instead.
            ?: Regex("""device has (\d+) bytes""").find(text)?.groupValues?.get(1)?.toIntOrNull()

    @Throws(Exception::class)
    override suspend fun uploadFile(fileData: ByteArray, fileName: String): ApiResponse<String> = postMultipart(
        MultipartRequest(
            path = "upload",
            fieldName = FILE_FIELD_NAME,
            fileName = fileName,
            fileData = fileData,
        ),
    )

    @Throws(Exception::class)
    override suspend fun downloadFile(fileName: String): ApiResponse<ByteArray> {
        val response = httpClient.get(normalizeUrl(fileName))
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = response.body<ByteArray>())
        } else {
            ApiResponse(code = response.status.value, errorBody = response.bodyAsText())
        }
    }

    @Throws(Exception::class)
    override suspend fun reboot(): ApiResponse<String> {
        val response = httpClient.get(normalizeUrl("reset"))
        val text = response.bodyAsText()
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = text)
        } else {
            ApiResponse(code = response.status.value, errorBody = text)
        }
    }

    /** 一次 multipart 上传的全部入参（OTA 与文件上传共用）。 */
    private data class MultipartRequest(
        val path: String,
        val fieldName: String,
        val fileName: String,
        val fileData: ByteArray,
        val pace: Boolean = false,
        val onProgress: ((sentBytes: Long, totalBytes: Long) -> Unit)? = null,
        val extraFields: Map<String, String> = emptyMap(),
    )

    @Throws(Exception::class)
    private suspend fun postMultipart(request: MultipartRequest): ApiResponse<String> {
        val boundary = generateMultipartBoundary()
        val bodyBytes = buildMultipartBody(
            boundary,
            request.fieldName,
            request.fileName,
            request.fileData,
            request.extraFields,
        )
        val multipartType = ContentType.MultiPart.FormData.withParameter("boundary", boundary)
        // Firmware uploads are paced: writing 8 KB slices with a short pause
        // keeps a single-core ESP32-C3 from being flooded faster than it can
        // erase/program flash (the old whole-body write stalled and reset).
        // contentLength is explicit, so no chunked Transfer-Encoding (which
        // ESPAsyncWebServer does not support) is used on any engine.
        val body: OutgoingContent = if (request.pace) {
            object : OutgoingContent.WriteChannelContent() {
                override val contentType = multipartType
                override val contentLength = bodyBytes.size.toLong()

                override suspend fun writeTo(channel: ByteWriteChannel) {
                    var sent = 0
                    while (sent < bodyBytes.size) {
                        val n = minOf(OTA_PACE_SLICE_BYTES, bodyBytes.size - sent)
                        channel.writeFully(bodyBytes, sent, sent + n)
                        channel.flush()
                        sent += n
                        request.onProgress?.invoke(sent.toLong(), bodyBytes.size.toLong())
                        if (sent < bodyBytes.size) delay(OTA_PACE_DELAY_MS)
                    }
                }
            }
        } else {
            ByteArrayContent(bytes = bodyBytes, contentType = multipartType)
        }
        val response = httpClient.post(normalizeUrl(request.path)) {
            val progress = request.onProgress
            if (!request.pace && progress != null) {
                onUpload { sentBytes, totalBytes ->
                    progress(sentBytes, totalBytes ?: bodyBytes.size.toLong())
                }
            }
            setBody(body)
        }
        val text = response.bodyAsText()
        return if (response.status.isSuccess()) {
            ApiResponse(code = response.status.value, body = text)
        } else {
            ApiResponse(code = response.status.value, errorBody = text)
        }
    }

    /**
     * 设置类写入自动重试：弱链路（低功率 Wi-Fi、Flash 落盘占用主循环）下单次 HTTP
     * 容易超时，但灯效走 WebSocket 仍正常，用户会误判设备离线。配置/状态写入都是
     * 幂等的，重试安全；非 2xx 是设备明确拒绝（如 PIN 401），不重试直接返回。
     */
    private suspend fun <T> retryDeviceWrite(block: suspend () -> ApiResponse<T>): ApiResponse<T> {
        var lastError: Exception? = null
        repeat(WRITE_ATTEMPTS) { attempt ->
            try {
                return block()
            } catch (e: CancellationException) {
                throw e
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                // 网络边界保留宽捕获：幂等写入失败只重试，取消已分流；留日志。
                logger.w(e) { "device write attempt ${attempt + 1} failed" }
                lastError = e
                if (attempt < WRITE_ATTEMPTS - 1) delay(WRITE_RETRY_DELAY_MS)
            }
        }
        throw lastError ?: error("device write failed")
    }

    private fun generateMultipartBoundary(): String = buildString {
        append("----WledFormBoundary")
        append(Random.nextLong().toULong().toString(HEX_RADIX))
        append(Random.nextLong().toULong().toString(HEX_RADIX))
    }

    private fun buildMultipartBody(
        boundary: String,
        fieldName: String,
        fileName: String,
        fileData: ByteArray,
        extraFields: Map<String, String> = emptyMap(),
    ): ByteArray {
        // ESPAsyncWebServer reads filename="..." up to the next quote without unescaping
        // backslashes, so strip CR/LF and quotes rather than backslash-escaping.
        val safeFileName = fileName.filterNot { it == '\r' || it == '\n' || it == '"' }
        return Buffer().apply {
            // Plain fields first: firmware reads skipValidation before file data arrives.
            extraFields.forEach { (name, value) ->
                writeUtf8("--$boundary\r\n")
                writeUtf8("Content-Disposition: form-data; name=\"$name\"\r\n\r\n")
                writeUtf8("$value\r\n")
            }
            writeUtf8("--$boundary\r\n")
            writeUtf8("Content-Disposition: form-data; name=\"$fieldName\"; filename=\"$safeFileName\"\r\n")
            writeUtf8("Content-Type: application/octet-stream\r\n")
            writeUtf8("\r\n")
            write(fileData)
            writeUtf8("\r\n--$boundary--\r\n")
        }.readByteArray()
    }

    private companion object {
        const val HEX_RADIX = 16

        /** Multipart field name expected by both `/update` and `/upload` on the firmware. */
        const val FILE_FIELD_NAME = "file"

        /** Chunked OTA: 16 KB per acked chunk, per-chunk retry. */
        const val HTTP_CONFLICT = 409
        const val OTA_CHUNK_BYTES = 16 * 1024
        const val OTA_CHUNK_ATTEMPTS = 5
        const val OTA_CHUNK_RETRY_DELAY_MS = 1_000L

        /** 取消收尾时 abort 请求的等待上限，超时即放弃（固件 60 秒兜底清理）。 */
        const val OTA_ABORT_TIMEOUT_MS = 5_000L

        /** Legacy multipart pacing: 8 KB slices, ~500 KB/s ceiling. */
        const val OTA_PACE_SLICE_BYTES = 8 * 1024
        const val OTA_PACE_DELAY_MS = 15L

        /** 设置写入重试次数与间隔，覆盖弱链路单次超时。 */
        const val WRITE_ATTEMPTS = 3
        const val WRITE_RETRY_DELAY_MS = 1_500L
    }
}

val defaultJson = Json {
    ignoreUnknownKeys = true
    isLenient = true
    explicitNulls = false
    coerceInputValues = true
    encodeDefaults = true
}

/** Fresh client for first contact (platform actual): the shared pool
 * can hold dead connections to the same IP from before a device
 * reboot, and a manual-IP probe then hangs on a dead socket until
 * timeout even though the device web page answers in a browser. */
expect fun freshDeviceHttpClient(): HttpClient?

/**
 * Factory for creating instances of DeviceApi.
 *
 * Since the base URL is dynamic per device, we can't provide a singleton instance.
 * Instead, we provide this factory to create a new DeviceApi on-demand.
 *
 * @param defaultHttpClient The HttpClient instance to use for underlying HTTP transport.
 */

class DeviceApiFactory(private val defaultHttpClient: HttpClient) {

    /**
     * `HttpClient.config {}` mints a new child client (own coroutine
     * scope) on every call; restart probing creates an API every
     * 800 ms, so uncached children accumulate unclosed. Cache the
     * timeout-configured children per timeout value and reuse them —
     * they share the parent engine/pool, and the factory is a
     * singleton, so the cache is bounded by the distinct timeouts
     * callers use. Get-or-create runs under [cacheLock]: a plain
     * @Volatile map swap loses concurrent updates and orphans the
     * losing child unclosed. [close] (Koin onClose) closes every
     * cached child; closing a child must not close the shared
     * parent engine (Ktor refcounts it).
     */
    private val cacheLock = SynchronizedObject()
    private val defaultTimeoutClients = mutableMapOf<Long, HttpClient>()
    private val freshTimeoutClients = mutableMapOf<Long, HttpClient>()
    private var closed = false

    private fun withTimeout(client: HttpClient, timeoutMillis: Long, cache: MutableMap<Long, HttpClient>): HttpClient =
        synchronized(cacheLock) {
            // After close() the factory is shutting down. Refuse loudly
            // instead of silently handing back the parent without the
            // requested timeout configuration.
            check(!closed) { "DeviceApiFactory is closed" }
            cache.getOrPut(timeoutMillis) {
                client.config {
                    install(HttpTimeout) {
                        requestTimeoutMillis = timeoutMillis
                        connectTimeoutMillis = timeoutMillis
                        socketTimeoutMillis = timeoutMillis
                    }
                }
            }
        }

    /** Close every cached timeout child. Idempotent; parent stays open. */
    fun close() {
        val children = synchronized(cacheLock) {
            if (closed) return
            closed = true
            (defaultTimeoutClients.values + freshTimeoutClients.values).also {
                defaultTimeoutClients.clear()
                freshTimeoutClients.clear()
            }
        }
        children.forEach { runCatching { it.close() } }
    }

    /**
     * Create a new DeviceApi instance from a device address.
     *
     * @param address The address of a device to create the API for.
     */
    fun create(address: String): DeviceApi {
        synchronized(cacheLock) { check(!closed) { "DeviceApiFactory is closed" } }
        val baseUrl = normalizeAddress(address)
        return KtorDeviceApi(baseUrl, defaultHttpClient)
    }

    /**
     * Create a new DeviceApi instance for a device.
     *
     * @param device The device to create the API for.
     */
    fun create(device: Device): DeviceApi = create(device.getDeviceUrl())

    /**
     * Create a new DeviceApi instance with a custom timeout.
     *
     * HttpClient.config shares the parent client's engine, connection pool, and threads
     * while applying custom timeout configuration.
     *
     * @param address The address of a device to create the API for.
     * @param timeout The custom timeout in seconds.
     */
    fun create(address: String, timeout: Long, freshConnection: Boolean = false): DeviceApi {
        val timeoutMillis = timeout * MILLIS_PER_SECOND
        val fallback = withTimeout(defaultHttpClient, timeoutMillis, defaultTimeoutClients)
        val fresh = if (freshConnection) freshDeviceHttpClient() else null
        return if (fresh != null) {
            KtorDeviceApi(
                normalizeAddress(address),
                withTimeout(fresh, timeoutMillis, freshTimeoutClients),
                fallbackHttpClient = fallback,
            )
        } else {
            KtorDeviceApi(normalizeAddress(address), fallback)
        }
    }

    /**
     * Create a new DeviceApi instance with a custom timeout.
     *
     * @param device The device to create the API for.
     * @param timeout The custom timeout in seconds.
     */
    fun create(device: Device, timeout: Long, freshConnection: Boolean = false): DeviceApi =
        create(device.getDeviceUrl(), timeout, freshConnection)

    private fun normalizeAddress(address: String): String =
        if (!address.startsWith("http://") && !address.startsWith("https://")) {
            "http://$address/"
        } else {
            address
        }

    companion object {
        const val MILLIS_PER_SECOND = 1000L
        const val PING_INTERVAL_SECONDS = 30

        /** Default connect/read timeout for device requests, shared by the Android and iOS clients. */
        const val DEFAULT_TIMEOUT_SECONDS = 30L
    }
}
