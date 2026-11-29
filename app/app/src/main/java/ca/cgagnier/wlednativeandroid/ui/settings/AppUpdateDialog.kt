package ca.cgagnier.wlednativeandroid.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.ui.isle.GlassCard
import ca.cgagnier.wlednativeandroid.ui.isle.Glyph
import ca.cgagnier.wlednativeandroid.ui.isle.GlyphIcon
import ca.cgagnier.wlednativeandroid.ui.isle.IsleColors

/**
 * APP 自更新弹窗：展示新版本号与更新内容，下载校验完成后交由系统安装器安装。
 */
@Composable
fun AppUpdateDialog(
    state: AppUpdateState,
    onStartUpdate: () -> Unit,
    onInstall: () -> Unit,
    onRetry: () -> Unit,
    onDismiss: () -> Unit,
) {
    Dialog(
        onDismissRequest = { if (state.canDismiss) onDismiss() },
        properties = DialogProperties(
            dismissOnBackPress = state.canDismiss,
            dismissOnClickOutside = state.canDismiss,
        ),
    ) {
        GlassCard(modifier = Modifier.fillMaxWidth(), cornerRadius = 24.dp, padding = 20.dp) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                GlyphIcon(glyph = Glyph.Settings, size = 18.dp, tint = IsleColors.Cyan)
                Text(
                    text = stringResource(R.string.isle_app_update_title),
                    color = IsleColors.TextPrimary,
                    fontSize = 17.sp,
                    fontWeight = FontWeight.Medium,
                    modifier = Modifier.padding(start = 10.dp),
                )
            }
            Spacer(Modifier.height(16.dp))

            when (state.phase) {
                AppUpdatePhase.Idle, AppUpdatePhase.Checking -> AppCheckingContent()
                AppUpdatePhase.UpToDate -> AppUpToDateContent(state)
                AppUpdatePhase.Available -> AppAvailableContent(state)
                AppUpdatePhase.Downloading -> AppDownloadingContent(state)
                AppUpdatePhase.ReadyToInstall -> AppReadyContent(state)
                AppUpdatePhase.Done -> AppDoneContent()
                AppUpdatePhase.Failed -> AppFailedContent(state)
            }

            Spacer(Modifier.height(18.dp))
            AppDialogActions(
                state = state,
                onStartUpdate = onStartUpdate,
                onInstall = onInstall,
                onRetry = onRetry,
                onDismiss = onDismiss,
            )
        }
    }
}

@Composable
private fun AppCheckingContent() {
    Row(verticalAlignment = Alignment.CenterVertically) {
        CircularProgressIndicator(modifier = Modifier.size(18.dp), strokeWidth = 2.dp)
        Text(
            text = stringResource(R.string.isle_app_checking),
            color = IsleColors.TextSecondary,
            fontSize = 13.sp,
            modifier = Modifier.padding(start = 12.dp),
        )
    }
}

@Composable
private fun AppUpToDateContent(state: AppUpdateState) {
    Text(
        text = stringResource(R.string.isle_app_up_to_date),
        color = IsleColors.TextPrimary,
        fontSize = 15.sp,
    )
    AppVersionLine(label = stringResource(R.string.isle_app_current_version), version = state.currentVersion)
}

@Composable
private fun AppAvailableContent(state: AppUpdateState) {
    val release = state.release
    AppVersionLine(label = stringResource(R.string.isle_app_current_version), version = state.currentVersion)
    release?.version?.let {
        AppVersionLine(label = stringResource(R.string.isle_app_new_version), version = it, highlight = true)
    }
    Spacer(Modifier.height(10.dp))
    Text(
        text = stringResource(R.string.isle_fw_notes_title),
        color = IsleColors.TextSecondary,
        fontSize = 12.sp,
    )
    val notes = release?.notes?.takeIf { it.isNotBlank() }
    Text(
        text = notes ?: stringResource(R.string.isle_fw_notes_empty),
        color = IsleColors.TextPrimary,
        fontSize = 13.sp,
        modifier = Modifier
            .padding(top = 6.dp)
            .heightIn(max = 180.dp)
            .verticalScroll(rememberScrollState()),
    )
}

@Composable
private fun AppDownloadingContent(state: AppUpdateState) {
    Text(
        text = stringResource(R.string.isle_app_downloading, state.progress),
        color = IsleColors.TextPrimary,
        fontSize = 14.sp,
    )
    LinearProgressIndicator(
        progress = { state.progress / 100f },
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 12.dp),
    )
    state.release?.version?.let {
        AppVersionLine(label = stringResource(R.string.isle_app_new_version), version = it)
    }
}

@Composable
private fun AppReadyContent(state: AppUpdateState) {
    Text(
        text = stringResource(R.string.isle_app_ready),
        color = IsleColors.TextPrimary,
        fontSize = 15.sp,
        fontWeight = FontWeight.Medium,
    )
    Text(
        text = stringResource(R.string.isle_app_ready_hint),
        color = IsleColors.TextSecondary,
        fontSize = 12.sp,
        modifier = Modifier.padding(top = 6.dp),
    )
    if (state.needsPermission) {
        Text(
            text = stringResource(R.string.isle_app_permission_hint),
            color = IsleColors.Pink,
            fontSize = 12.sp,
            modifier = Modifier.padding(top = 8.dp),
        )
    }
}

@Composable
private fun AppDoneContent() {
    Text(
        text = stringResource(R.string.isle_app_done),
        color = IsleColors.TextPrimary,
        fontSize = 15.sp,
        fontWeight = FontWeight.Medium,
    )
    Text(
        text = stringResource(R.string.isle_app_done_hint),
        color = IsleColors.TextSecondary,
        fontSize = 12.sp,
        modifier = Modifier.padding(top = 6.dp),
    )
}

@Composable
private fun AppFailedContent(state: AppUpdateState) {
    val message = when (state.failure) {
        AppUpdateFailure.Check -> stringResource(R.string.isle_app_failure_check)
        AppUpdateFailure.Download -> stringResource(R.string.isle_app_failure_download)
        AppUpdateFailure.Checksum -> stringResource(R.string.isle_app_failure_checksum)
        AppUpdateFailure.Install -> stringResource(R.string.isle_app_failure_install)
        null -> stringResource(R.string.isle_app_failure_check)
    }
    Text(text = message, color = IsleColors.TextPrimary, fontSize = 14.sp)
    state.detail?.takeIf { it.isNotBlank() }?.let {
        Text(
            text = it,
            color = IsleColors.TextMuted,
            fontSize = 11.sp,
            modifier = Modifier.padding(top = 8.dp),
        )
    }
}

@Composable
private fun AppVersionLine(label: String, version: String, highlight: Boolean = false) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 6.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(text = label, color = IsleColors.TextSecondary, fontSize = 12.sp)
        Text(
            text = version,
            color = if (highlight) IsleColors.Cyan else IsleColors.TextPrimary,
            fontSize = 13.sp,
            fontWeight = if (highlight) FontWeight.Medium else FontWeight.Normal,
        )
    }
}

@Composable
private fun AppDialogActions(
    state: AppUpdateState,
    onStartUpdate: () -> Unit,
    onInstall: () -> Unit,
    onRetry: () -> Unit,
    onDismiss: () -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.End,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        when (state.phase) {
            AppUpdatePhase.Downloading, AppUpdatePhase.Checking -> Unit

            AppUpdatePhase.Available -> {
                TextButton(onClick = onDismiss) {
                    Text(stringResource(R.string.isle_fw_later))
                }
                Button(onClick = onStartUpdate) {
                    Text(stringResource(R.string.isle_app_update_now))
                }
            }

            AppUpdatePhase.ReadyToInstall -> {
                TextButton(onClick = onDismiss) {
                    Text(stringResource(R.string.isle_fw_later))
                }
                Button(onClick = onInstall) {
                    Text(stringResource(R.string.isle_app_install))
                }
            }

            AppUpdatePhase.Failed -> {
                TextButton(onClick = onDismiss) {
                    Text(stringResource(R.string.isle_fw_close))
                }
                Button(onClick = onRetry) {
                    Text(stringResource(R.string.isle_fw_retry))
                }
            }

            else -> {
                TextButton(onClick = onDismiss) {
                    Text(stringResource(R.string.isle_fw_close))
                }
            }
        }
    }
}
