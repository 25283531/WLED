package ca.cgagnier.wlednativeandroid.ui.settings

import android.content.Context
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChannelException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChecksumException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareRelease
import ca.cgagnier.wlednativeandroid.service.update.FirmwareReleaseRepository
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

private const val UPLOAD_TIMEOUT_SECONDS = 180L
private const val UPLOAD_ATTEMPTS = 3
private const val UPLOAD_RETRY_DELAY_MS = 3000L

/** 写入成功后等设备重启上线并上报新版本的上限；超时给明确结果，不无限转圈。 */
private const val RESTART_WAIT_TIMEOUT_MS = 120_000L
private const val RESTART_POLL_INTERVAL_MS = 3_000L
private const val INFO_POLL_TIMEOUT_SECONDS = 5L
private const val ELAPSED_TICK_MS = 1_000L

enum class FirmwareUpdatePhase {
    Idle,
    Checking,
    UpToDate,
    Available,
    Downloading,
    Installing,
    Restarting,
    Done,
    Failed,
}

enum class FirmwareFailure {
    NoDevice,
    DeviceOffline,
    ModelMismatch,
    Check,
    Download,
    Checksum,
    Upload,
    RestartTimeout,
}

data class FirmwareUpdateState(
    val phase: FirmwareUpdatePhase = FirmwareUpdatePhase.Idle,
    val release: FirmwareRelease? = null,
    val currentVersion: String? = null,
    /** 当前阶段（下载或写入）完成百分比 0–100。 */
    val progress: Int = 0,
    /** 当前阶段已传输字节数与总字节数，供 UI 显示「x / y」。 */
    val transferredBytes: Long = 0L,
    val totalBytes: Long = 0L,
    /** 写入阶段第几次尝试（1 起），共 [maxAttempts] 次。 */
    val attempt: Int = 0,
    val maxAttempts: Int = UPLOAD_ATTEMPTS,
    /** 当前阶段已等待秒数，长时间无进度时用户也能判断是否卡死。 */
    val elapsedSeconds: Int = 0,
    /** Sent 100% but the device has not confirmed yet (legacy multipart
     * progress is local socket writes, not a device ack). */
    val awaitingDeviceConfirm: Boolean = false,
    val failure: FirmwareFailure? = null,
    val detail: String? = null,
) {
    val canDismiss: Boolean
        get() = phase != FirmwareUpdatePhase.Downloading &&
            phase != FirmwareUpdatePhase.Installing &&
            phase != FirmwareUpdatePhase.Restarting &&
            phase != FirmwareUpdatePhase.Checking
}

/** 已传输 / 总量 → 百分比；总量未知时返回 0。 */
internal fun transferPercent(transferredBytes: Long, totalBytes: Long): Int =
    if (totalBytes > 0) {
        ((transferredBytes * 100) / totalBytes).toInt().coerceIn(0, 100)
    } else {
        0
    }

/**
 * 原生固件 OTA。
 *
 * 数据来源是统一固件通道（AList）的 manifest.json，而不是固件自带的 web 升级页：
 * 拉 manifest → 比较 versionCode → 下载并校验 sha256 → 用设备 /update 接口写入。
 */
class FirmwareUpdateViewModel(
    private val repository: FirmwareReleaseRepository,
    private val deviceApiFactory: DeviceApiFactory,
    private val appContext: Context,
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
) : ViewModel() {

    private val _state = MutableStateFlow(FirmwareUpdateState())
    val state = _state.asStateFlow()

    private var checkJob: Job? = null
    private var updateJob: Job? = null

    fun check(device: DeviceWithState?) {
        if (device == null) {
            _state.value = FirmwareUpdateState(
                phase = FirmwareUpdatePhase.Failed,
                failure = FirmwareFailure.NoDevice,
            )
            return
        }
        if (checkJob?.isActive == true || updateJob?.isActive == true) return
        checkJob = viewModelScope.launch {
            _state.value = FirmwareUpdateState(
                phase = FirmwareUpdatePhase.Checking,
                currentVersion = device.stateInfo?.info?.version,
            )
            try {
                val release = repository.fetchLatestFirmware(device.stateInfo?.info?.product)
                val deviceModel = device.stateInfo?.info?.product
                if (
                    !release.model.isNullOrBlank() &&
                    !deviceModel.isNullOrBlank() &&
                    !release.model.equals(deviceModel, ignoreCase = true)
                ) {
                    // 通道里是别的机型固件，绝不能下发
                    _state.value = FirmwareUpdateState(
                        phase = FirmwareUpdatePhase.Failed,
                        failure = FirmwareFailure.ModelMismatch,
                        release = release,
                        currentVersion = device.stateInfo?.info?.version,
                    )
                    return@launch
                }
                val hasUpdate = hasUpdate(device, release)
                _state.value = FirmwareUpdateState(
                    phase = if (hasUpdate) {
                        FirmwareUpdatePhase.Available
                    } else {
                        FirmwareUpdatePhase.UpToDate
                    },
                    release = release,
                    currentVersion = device.stateInfo?.info?.version,
                )
            } catch (e: CancellationException) {
                throw e
            } catch (e: FirmwareChannelException) {
                _state.value = FirmwareUpdateState(
                    phase = FirmwareUpdatePhase.Failed,
                    failure = if (e.message?.startsWith("no firmware entry") == true) {
                        FirmwareFailure.ModelMismatch
                    } else {
                        FirmwareFailure.Check
                    },
                    currentVersion = device.stateInfo?.info?.version,
                    detail = e.message,
                )
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                _state.value = FirmwareUpdateState(
                    phase = FirmwareUpdatePhase.Failed,
                    failure = FirmwareFailure.Check,
                    currentVersion = device.stateInfo?.info?.version,
                    detail = e.message,
                )
            }
        }
    }

    fun startUpdate(device: DeviceWithState?) {
        val release = _state.value.release ?: return
        if (device == null) {
            _state.value = _state.value.copy(phase = FirmwareUpdatePhase.Failed, failure = FirmwareFailure.NoDevice)
            return
        }
        if (!device.isOnline) {
            _state.value = _state.value.copy(
                phase = FirmwareUpdatePhase.Failed,
                failure = FirmwareFailure.DeviceOffline,
            )
            return
        }
        if (updateJob?.isActive == true) return

        updateJob = viewModelScope.launch {
            val ticker = launchElapsedTicker()
            var downloaded: File? = null
            try {
                // 阶段 1/3：下载固件到手机，百分比 + 字节数实时显示。
                _state.update {
                    it.copy(
                        phase = FirmwareUpdatePhase.Downloading,
                        progress = 0,
                        transferredBytes = 0L,
                        totalBytes = release.size,
                        attempt = 0,
                        elapsedSeconds = 0,
                        failure = null,
                        detail = null,
                    )
                }
                val file = repository.downloadFirmware(release, appContext.cacheDir) { done, total ->
                    val effectiveTotal = total.takeIf { it > 0 } ?: release.size
                    _state.update {
                        it.copy(
                            progress = transferPercent(done, effectiveTotal),
                            transferredBytes = done,
                            totalBytes = effectiveTotal,
                        )
                    }
                }
                downloaded = file

                // 阶段 2/3：写入设备。上传有进度回调；弱链路自动重试，
                // 界面显示第几次尝试与已等待秒数，不再无限「正在写入」。
                val bytes = withContext(ioDispatcher) { file.readBytes() }
                val api = deviceApiFactory.create(device.device, UPLOAD_TIMEOUT_SECONDS)
                var lastError: Exception? = null
                var lastHttpDetail: String? = null
                var written = false
                // Chunked OTA when firmware supports it (per-chunk ack/retry
                // inside, one pass); legacy multipart is paced + retried whole.
                val chunked = device.stateInfo?.info?.otaChunk == 1
                val attempts = if (chunked) 1 else UPLOAD_ATTEMPTS
                for (attempt in 1..attempts) {
                    _state.update {
                        it.copy(
                            phase = FirmwareUpdatePhase.Installing,
                            progress = 0,
                            transferredBytes = 0L,
                            totalBytes = bytes.size.toLong(),
                            attempt = attempt,
                            elapsedSeconds = 0,
                        )
                    }
                    try {
                        val onUploadProgress: (Long, Long) -> Unit = { sent, total ->
                            val effectiveTotal = total.takeIf { it > 0 } ?: bytes.size.toLong()
                            val percent = transferPercent(sent, effectiveTotal)
                            // 只在百分比变化时刷新，避免高频回调刷爆重组。
                            if (percent != _state.value.progress || sent >= effectiveTotal) {
                                _state.update {
                                    it.copy(
                                        progress = percent,
                                        transferredBytes = sent,
                                        totalBytes = effectiveTotal,
                                        awaitingDeviceConfirm = percent >= 100,
                                    )
                                }
                            }
                        }
                        // Legacy multipart progress reaching 100% only means
                        // the phone finished writing to the socket; the
                        // device then writes flash and reboots, often
                        // dropping the HTTP response. Waiting for that
                        // response burned the full 180 s timeout (x3) with
                        // the lamp dark and no UI change. Race the upload
                        // against polling for the new version: once the
                        // device is back on the release, stop waiting and
                        // move to the restart stage immediately.
                        val response = coroutineScope {
                            val upload = async {
                                if (chunked) {
                                    api.updateDeviceChunked(
                                        bytes,
                                        release.file.substringAfterLast('/'),
                                        skipValidation = true,
                                        onProgress = onUploadProgress,
                                    )
                                } else {
                                    api.updateDevice(
                                        bytes,
                                        release.file.substringAfterLast('/'),
                                        skipValidation = true,
                                        onProgress = onUploadProgress,
                                    )
                                }
                            }
                            val watcher = launch {
                                while (true) {
                                    kotlinx.coroutines.delay(RESTART_POLL_INTERVAL_MS)
                                    if (_state.value.progress >= 100 &&
                                        isDeviceOnRelease(device, release)
                                    ) {
                                        upload.cancel()
                                        break
                                    }
                                }
                            }
                            try {
                                upload.await()
                            } catch (e: CancellationException) {
                                if (isDeviceOnRelease(device, release)) {
                                    null
                                } else {
                                    throw e
                                }
                            } finally {
                                watcher.cancel()
                            }
                        }
                        if (response == null || response.isSuccessful) {
                            written = true
                            break
                        }
                        lastHttpDetail = "HTTP ${response?.code} ${response?.errorBody.orEmpty()}".trim()
                    } catch (e: CancellationException) {
                        throw e
                    } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                        lastError = e
                    }
                    // 响应可能在设备重启时丢失：重试前先确认设备是否已是新版本，
                    // 已更新就不要再对重启中的设备重复写入（旧逻辑会因此卡数分钟）。
                    if (isDeviceOnRelease(device, release)) {
                        written = true
                        break
                    }
                    if (attempt < attempts) {
                        kotlinx.coroutines.delay(UPLOAD_RETRY_DELAY_MS)
                    }
                }
                if (!written) {
                    _state.update {
                        it.copy(
                            phase = FirmwareUpdatePhase.Failed,
                            failure = FirmwareFailure.Upload,
                            detail = friendlyUploadDetail(lastHttpDetail ?: lastError?.message),
                        )
                    }
                    return@launch
                }

                // 阶段 3/3：等设备重启上线并上报新版本，轮询状态实时显示；
                // 超时给明确结果与下一步，不无限等待。
                _state.update {
                    it.copy(
                        phase = FirmwareUpdatePhase.Restarting,
                        progress = 100,
                        elapsedSeconds = 0,
                        awaitingDeviceConfirm = false,
                    )
                }
                if (waitForDeviceOnRelease(device, release)) {
                    _state.update { it.copy(phase = FirmwareUpdatePhase.Done) }
                } else {
                    _state.update {
                        it.copy(
                            phase = FirmwareUpdatePhase.Failed,
                            failure = FirmwareFailure.RestartTimeout,
                            detail = null,
                        )
                    }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: FirmwareChecksumException) {
                failWith(FirmwareFailure.Checksum, e)
            } catch (e: Exception) {
                val failure = if (e is FirmwareChannelException) {
                    FirmwareFailure.Download
                } else {
                    FirmwareFailure.Upload
                }
                failWith(failure, e)
            } finally {
                ticker.cancel()
                downloaded?.delete()
            }
        }
    }

    /** 下载/写入/重启阶段每秒刷新已等待秒数，让长时间无进度也可判断。 */
    private fun kotlinx.coroutines.CoroutineScope.launchElapsedTicker(): Job = launch {
        while (true) {
            kotlinx.coroutines.delay(ELAPSED_TICK_MS)
            val phase = _state.value.phase
            if (
                phase == FirmwareUpdatePhase.Downloading ||
                phase == FirmwareUpdatePhase.Installing ||
                phase == FirmwareUpdatePhase.Restarting
            ) {
                _state.update { it.copy(elapsedSeconds = it.elapsedSeconds + 1) }
            }
        }
    }

    /** 单次短超时查询设备是否已运行目标版本（vid 优先，版本串兜底）。 */
    private suspend fun isDeviceOnRelease(device: DeviceWithState, release: FirmwareRelease): Boolean {
        val info = runCatching {
            deviceApiFactory.create(device.device, INFO_POLL_TIMEOUT_SECONDS).getInfo().body
        }.getOrNull() ?: return false
        val buildId = info.buildId ?: 0
        return if (release.versionCode > 0 && buildId > 0) {
            buildId >= release.versionCode
        } else {
            !info.version.isNullOrBlank() && info.version == release.version
        }
    }

    /** 写入后轮询设备上线并确认新版本；上限 [RESTART_WAIT_TIMEOUT_MS]。 */
    private suspend fun waitForDeviceOnRelease(
        device: DeviceWithState,
        release: FirmwareRelease,
    ): Boolean {
        var waitedMs = 0L
        while (waitedMs <= RESTART_WAIT_TIMEOUT_MS) {
            if (isDeviceOnRelease(device, release)) return true
            kotlinx.coroutines.delay(RESTART_POLL_INTERVAL_MS)
            waitedMs += RESTART_POLL_INTERVAL_MS
        }
        return false
    }

    fun dismissError() {
        if (_state.value.phase == FirmwareUpdatePhase.Failed) {
            _state.value = FirmwareUpdateState()
        }
    }

    fun reset() {
        checkJob?.cancel()
        updateJob?.cancel()
        checkJob = null
        updateJob = null
        _state.value = FirmwareUpdateState()
    }

    private fun failWith(failure: FirmwareFailure, throwable: Exception) {
        _state.update {
            it.copy(
                phase = FirmwareUpdatePhase.Failed,
                failure = failure,
                detail = friendlyUploadDetail(throwable.message),
            )
        }
    }

    /** 设备/网络英文错误转中文具体原因，原文保留在括号里便于排查。 */
    private fun friendlyUploadDetail(raw: String?): String? {
        if (raw.isNullOrBlank()) return raw
        // Device error pages are full HTML; keep only the key sentence.
        val cleaned = raw
            .replace(Regex("<[^>]+>"), " ")
            .replace(Regex("\\s+"), " ")
            .trim()
            .let { text ->
                val start = text.indexOf("Firmware release name mismatch")
                if (start >= 0) text.substring(start).substringBefore(" Enable") else text
            }
            .take(160)
        val lower = cleaned.lowercase()
        val friendly = when {
            "flash write failed" in lower -> "设备闪存写入失败"
            "offset mismatch" in lower -> "分片偏移不一致，已尝试重新同步仍失败"
            "too large" in lower -> "固件超过设备 OTA 分区大小"
            "validation" in lower || "metadata" in lower -> "固件兼容性校验不通过（可能选错机型）"
            "incomplete firmware" in lower -> "固件传输不完整"
            "already in progress" in lower -> "设备上已有更新在进行，请稍后再试"
            "timeout" in lower || "timed out" in lower -> "传输超时，设备未响应（信号弱或设备忙）"
            "reset" in lower -> "连接被设备重置（传输中断）"
            "refused" in lower || "unreachable" in lower -> "连不上设备，请确认设备在线且在同一网络"
            else -> return cleaned
        }
        return "$friendly（$cleaned）"
    }

    private fun hasUpdate(device: DeviceWithState, release: FirmwareRelease): Boolean {
        val info = device.stateInfo?.info
        val currentCode = info?.buildId ?: 0
        if (currentCode > 0) return release.versionCode > currentCode
        // 极老的固件没有 vid，退化成版本串比较
        val currentVersion = info?.version
        return currentVersion.isNullOrBlank() || currentVersion != release.version
    }
}
