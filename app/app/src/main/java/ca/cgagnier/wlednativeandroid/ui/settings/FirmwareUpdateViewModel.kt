package ca.cgagnier.wlednativeandroid.ui.settings

import android.content.Context
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.model.wledapi.Info
import ca.cgagnier.wlednativeandroid.service.DeviceConnectionManager
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChannelException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChecksumException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareRelease
import ca.cgagnier.wlednativeandroid.service.update.FirmwareReleaseRepository
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.io.File

private const val UPLOAD_TIMEOUT_SECONDS = 180L

/** 固件 0.1.100 的 VERSION；此前版本 OTA 兼容性校验误拒所有固件。 */
private const val LEGACY_VALIDATION_BUG_FIXED_BUILD_ID = 2607220
private const val UPLOAD_ATTEMPTS = 3
private const val UPLOAD_RETRY_DELAY_MS = 3000L

/** 写入成功后等设备重启上线并上报新版本的上限；超时给明确结果，不无限转圈。 */
private const val RESTART_WAIT_TIMEOUT_MS = 120_000L

/**
 * 上线探活的启动间隔。探活是交错并行的（不等上一个返回就启动下一个），
 * 所以设备一恢复应答，最多约一个间隔就能被发现；旧的串行轮询
 * （请求超时 5 秒 + 间隔 3 秒）最坏要等 8 秒才发出下一次请求，
 * 实测灯已亮约 20 秒界面还在等，就是这个滞后叠加了请求本身的耗时。
 */
private const val RESTART_POLL_INTERVAL_MS = 800L
private const val INFO_POLL_TIMEOUT_SECONDS = 3L

/** 单次探活的硬上限，不依赖底层引擎是否真的执行了 Ktor 的超时配置。 */
private const val INFO_POLL_HARD_TIMEOUT_MS = 3_000L

/** 等待者因 owner 连续取消而补探的上限；超限按本轮未探成返回，不无界重试。 */
private const val MAX_PROBE_REQUEUES = 3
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
internal fun transferPercent(transferredBytes: Long, totalBytes: Long): Int = if (totalBytes > 0) {
    ((transferredBytes * 100) / totalBytes).toInt().coerceIn(0, 100)
} else {
    0
}

/**
 * 设备上报的 info 是否已是目标版本。
 *
 * vid 与版本串任一命中即算：旧判定在 vid 存在时只看 vid，
 * manifest 的 versionCode 与固件 VERSION 一旦有一处没同步，
 * 设备明明已升到目标版本串也会一直判定未上线。MAC 存在且不一致时
 * 直接否决，避免重启后旧 IP 被别的设备占用时误报完成。
 */
internal fun isReleaseInfo(info: Info, release: FirmwareRelease, expectedMac: String?): Boolean {
    val reportedMac = info.macAddress?.filter { it.isLetterOrDigit() }?.uppercase()
    val expected = expectedMac?.filter { it.isLetterOrDigit() }?.uppercase()
    if (!reportedMac.isNullOrBlank() && !expected.isNullOrBlank() && reportedMac != expected) {
        return false
    }
    val buildId = info.buildId ?: 0
    if (release.versionCode > 0 && buildId >= release.versionCode) return true
    return !info.version.isNullOrBlank() && info.version == release.version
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
    private val connectionManager: DeviceConnectionManager? = null,
) : ViewModel() {

    private val _state = MutableStateFlow(FirmwareUpdateState())
    val state = _state.asStateFlow()

    private var checkJob: Job? = null
    private var updateJob: Job? = null

    /** 探活单飞：同一设备+地址+目标版本同时只发一个 /json/info，其余等待共享结果。 */
    private val probeMutex = Mutex()
    private val probesInFlight = mutableMapOf<String, CompletableDeferred<Boolean?>>()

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
                // 兼容性校验默认开启（与 iOS 共用路径一致）；仅 0.1.100 之前
                // 校验本身有 bug、会误拒所有 OTA 的旧固件才跳过，否则升不上去。
                val currentBuildId = device.stateInfo?.info?.buildId ?: 0
                val skipValidation = currentBuildId in 1 until LEGACY_VALIDATION_BUG_FIXED_BUILD_ID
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
                                        skipValidation = skipValidation,
                                        onProgress = onUploadProgress,
                                    )
                                } else {
                                    api.updateDevice(
                                        bytes,
                                        release.file.substringAfterLast('/'),
                                        skipValidation = skipValidation,
                                        onProgress = onUploadProgress,
                                    )
                                }
                            }
                            // 交错探活：不等上一个探活返回就启动下一个，
                            // 设备重启回来后约一个间隔内就能停掉上传等待。
                            var watcherConfirmed = false
                            val watcher = launch {
                                while (true) {
                                    kotlinx.coroutines.delay(RESTART_POLL_INTERVAL_MS)
                                    // Probe regardless of reported progress: chunked OTA's
                                    // final ack can be lost in the reboot, leaving progress
                                    // stuck below 100 while the device is already back on
                                    // the new release (version check prevents false hits).
                                    if (_state.value.progress >= 90) {
                                        launch {
                                            if (isDeviceOnRelease(latestDevice(device), release)) {
                                                watcherConfirmed = true
                                                upload.cancel()
                                            }
                                        }
                                    }
                                }
                            }
                            try {
                                upload.await()
                            } catch (e: CancellationException) {
                                // watcher 已确认新版本才取消的上传，不要再串行复查一次
                                // （复查若瞬时失败会把取消误报成整个更新被取消、界面卡死）。
                                if (watcherConfirmed || isDeviceOnRelease(latestDevice(device), release)) {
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
                    if (isDeviceOnRelease(latestDevice(device), release)) {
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

    /** 同一 MAC 在连接管理器里的最新记录（重启后 IP 变化时地址以它为准）。 */
    private fun latestDevice(device: DeviceWithState): DeviceWithState = connectionManager?.allDevicesWithState?.value
        ?.firstOrNull { it.device.macAddress == device.device.macAddress }
        ?: device

    /**
     * 单次短超时查询设备是否已运行目标版本（vid 与版本串任一命中）。
     *
     * 交错探活每 800ms 启动一个、单次最长 3 秒，不做单飞会同时挂
     * 数个请求并反复 evictAll 共享连接池；同一设备+目标版本合并为
     * 一个在途请求，后来者共享其结果（键不同则各自探，不串结果）。
     */
    private suspend fun isDeviceOnRelease(device: DeviceWithState, release: FirmwareRelease): Boolean {
        // 地址进键：重启后 IP 变化时旧地址的在途结果不能代表新地址。
        val key = "${device.device.macAddress}:${device.device.address}" +
            ":${release.versionCode}:${release.version}"
        var requeues = 0
        while (true) {
            val (deferred, owner) = probeMutex.withLock {
                val inFlight = probesInFlight[key]
                if (inFlight != null) {
                    inFlight to false
                } else {
                    // 按键登记：别的设备/版本各自有槽位，不共享也不排队。
                    CompletableDeferred<Boolean?>().also { probesInFlight[key] = it } to true
                }
            }
            if (!owner) {
                // null = owner 被取消/异常没探成，不是「设备没上线」：
                // 等待者自己补探一轮，不能拿 false 当结论。连续取消有
                // 上限，超限按本轮未探成返回 false，外层下一轮还会再探。
                deferred.await()?.let { return it }
                if (++requeues > MAX_PROBE_REQUEUES) return false
                continue
            }
            var result: Boolean? = null
            try {
                val probed = probeDeviceOnRelease(device, release)
                result = probed
                return probed
            } finally {
                // 先摘登记再放行等待者：补探的等待者不会再 join 到
                // 这个已结束的 deferred 上空转。取消/异常 result 为
                // null，等待者据此补探；owner 自己的取消照常上抛。
                withContext(NonCancellable) {
                    probeMutex.withLock {
                        if (probesInFlight[key] === deferred) probesInFlight.remove(key)
                    }
                }
                deferred.complete(result)
            }
        }
    }

    private suspend fun probeDeviceOnRelease(device: DeviceWithState, release: FirmwareRelease): Boolean {
        // 硬超时封顶：共用 OkHttp 客户端的连接/读超时是 30 秒，
        // 不能只指望 Ktor 的 HttpTimeout 配置在预配置引擎上生效。
        val info = withTimeoutOrNull(INFO_POLL_HARD_TIMEOUT_MS) {
            try {
                deviceApiFactory.create(device.device, INFO_POLL_TIMEOUT_SECONDS, freshConnection = true).getInfo().body
            } catch (e: CancellationException) {
                throw e
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                null
            }
        } ?: return false
        return isReleaseInfo(info, release, device.device.macAddress)
    }

    /**
     * 写入后等设备重启上线并确认新版本；上限 [RESTART_WAIT_TIMEOUT_MS]（真实时间）。
     *
     * 三路信号任一命中立即完成，不再串行轮询：
     * 1. WebSocket 重连后连接管理器刷新的 info（旧状态是旧版本，不会误报）；
     * 2. 交错并行的 /json/info 探活（每 [RESTART_POLL_INTERVAL_MS] 启动一个，
     *    单个挂起不阻塞后续探活）；
     * 3. 探活地址每轮取连接管理器里的最新地址，覆盖重启后 IP 变化。
     * 旧实现串行「请求（最长 5 秒）+ 间隔 3 秒」，且超时只累计间隔不计请求耗时，
     * 实际最长能等约 320 秒，灯亮了界面还长时间停在第 3 步。
     */
    private suspend fun waitForDeviceOnRelease(device: DeviceWithState, release: FirmwareRelease): Boolean =
        coroutineScope {
            val found = CompletableDeferred<Boolean>()
            val websocketWatcher = launch {
                connectionManager?.allDevicesWithState?.collect { devices ->
                    val current = devices.firstOrNull { it.device.macAddress == device.device.macAddress }
                    val info = current?.takeIf { it.isOnline }?.stateInfo?.info
                    if (info != null && isReleaseInfo(info, release, device.device.macAddress)) {
                        found.complete(true)
                    }
                }
            }
            val prober = launch {
                while (true) {
                    launch {
                        if (isDeviceOnRelease(latestDevice(device), release)) {
                            found.complete(true)
                        }
                    }
                    kotlinx.coroutines.delay(RESTART_POLL_INTERVAL_MS)
                }
            }
            try {
                withTimeoutOrNull(RESTART_WAIT_TIMEOUT_MS) { found.await() } ?: false
            } finally {
                websocketWatcher.cancel()
                prober.cancel()
            }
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
