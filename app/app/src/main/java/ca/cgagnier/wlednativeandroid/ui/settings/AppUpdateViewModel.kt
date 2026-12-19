package ca.cgagnier.wlednativeandroid.ui.settings

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.core.content.FileProvider
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.BuildConfig
import ca.cgagnier.wlednativeandroid.service.update.AppRelease
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChannelException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareChecksumException
import ca.cgagnier.wlednativeandroid.service.update.FirmwareReleaseRepository
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.io.File

private const val APK_MIME_TYPE = "application/vnd.android.package-archive"
private const val APK_DIR_NAME = "app_update"
private const val PERCENT_MAX = 100

enum class AppUpdatePhase {
    Idle,
    Checking,
    UpToDate,
    Available,
    Downloading,
    ReadyToInstall,
    Done,
    Failed,
}

enum class AppUpdateFailure {
    Check,
    Download,
    Checksum,
    Install,
}

data class AppUpdateState(
    val phase: AppUpdatePhase = AppUpdatePhase.Idle,
    val release: AppRelease? = null,
    val currentVersion: String = BuildConfig.VERSION_NAME,
    val progress: Int = 0,
    val failure: AppUpdateFailure? = null,
    val detail: String? = null,
    // 下载完成但缺少「安装未知来源应用」权限时为 true，UI 提示用户去授权
    val needsPermission: Boolean = false,
) {
    val canDismiss: Boolean
        get() = phase != AppUpdatePhase.Checking && phase != AppUpdatePhase.Downloading
}

/**
 * APP 自身升级。
 *
 * 复用固件通道的 manifest.json（app 节点），下载 APK → 校验 sha256 →
 * 交给系统安装器完成安装。整个过程不跳转浏览器，也不需要用户手动找安装包。
 */
class AppUpdateViewModel(private val repository: FirmwareReleaseRepository, private val appContext: Context) :
    ViewModel() {

    private val _state = MutableStateFlow(AppUpdateState())
    val state = _state.asStateFlow()

    private var checkJob: Job? = null
    private var downloadJob: Job? = null
    private var pendingApk: File? = null

    fun check() {
        if (checkJob?.isActive == true || downloadJob?.isActive == true) return
        checkJob = viewModelScope.launch {
            _state.update {
                it.copy(
                    phase = AppUpdatePhase.Checking,
                    failure = null,
                    detail = null,
                    needsPermission = false,
                )
            }
            try {
                val release = repository.fetchLatestApp()
                val hasUpdate = release.versionCode > BuildConfig.VERSION_CODE
                _state.update {
                    it.copy(
                        phase = if (hasUpdate) AppUpdatePhase.Available else AppUpdatePhase.UpToDate,
                        release = release,
                        currentVersion = BuildConfig.VERSION_NAME,
                    )
                }
            } catch (e: CancellationException) {
                throw e
            } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                _state.update {
                    it.copy(
                        phase = AppUpdatePhase.Failed,
                        failure = AppUpdateFailure.Check,
                        detail = e.message,
                    )
                }
            }
        }
    }

    fun startDownload() {
        val release = _state.value.release ?: return
        if (downloadJob?.isActive == true) return
        downloadJob = viewModelScope.launch {
            _state.update {
                it.copy(phase = AppUpdatePhase.Downloading, progress = 0, failure = null, detail = null)
            }
            val dir = File(appContext.cacheDir, APK_DIR_NAME)
            try {
                val file = repository.downloadApk(release, dir) { downloaded, total ->
                    val percent = if (total > 0) {
                        (downloaded * PERCENT_MAX / total).toInt().coerceIn(0, PERCENT_MAX)
                    } else {
                        0
                    }
                    _state.update { it.copy(progress = percent) }
                }
                pendingApk = file
                _state.update { it.copy(phase = AppUpdatePhase.ReadyToInstall) }
            } catch (e: CancellationException) {
                throw e
            } catch (e: FirmwareChecksumException) {
                failWith(AppUpdateFailure.Checksum, e)
            } catch (e: FirmwareChannelException) {
                // 仓库层把网络/HTTP/落盘失败统一包装成通道异常
                failWith(AppUpdateFailure.Download, e)
            }
        }
    }

    /** 拉起系统安装器；缺少未知来源权限时先跳到授权页。 */
    fun launchInstall() {
        val file = pendingApk?.takeIf { it.exists() } ?: return
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            !appContext.packageManager.canRequestPackageInstalls()
        ) {
            _state.update { it.copy(needsPermission = true) }
            runCatching {
                appContext.startActivity(
                    Intent(
                        Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:${appContext.packageName}"),
                    ).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                )
            }
            return
        }
        try {
            val uri = FileProvider.getUriForFile(
                appContext,
                "${appContext.packageName}.fileprovider",
                file,
            )
            val intent = Intent(Intent.ACTION_VIEW).apply {
                setDataAndType(uri, APK_MIME_TYPE)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            appContext.startActivity(intent)
            _state.update {
                it.copy(phase = AppUpdatePhase.Done, needsPermission = false)
            }
        } catch (e: ActivityNotFoundException) {
            failWith(AppUpdateFailure.Install, e)
        } catch (e: IllegalArgumentException) {
            // FileProvider 未配置该路径时抛出
            failWith(AppUpdateFailure.Install, e)
        } catch (e: SecurityException) {
            failWith(AppUpdateFailure.Install, e)
        }
    }

    fun reset() {
        checkJob?.cancel()
        downloadJob?.cancel()
        checkJob = null
        downloadJob = null
        _state.value = AppUpdateState()
    }

    private fun failWith(failure: AppUpdateFailure, throwable: Exception) {
        _state.update {
            it.copy(
                phase = AppUpdatePhase.Failed,
                failure = failure,
                detail = throwable.message,
            )
        }
    }
}
