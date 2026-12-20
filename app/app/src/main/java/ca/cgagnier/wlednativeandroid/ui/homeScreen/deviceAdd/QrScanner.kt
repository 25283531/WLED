package ca.cgagnier.wlednativeandroid.ui.homeScreen.deviceAdd

import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageProxy
import androidx.camera.core.Preview
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.google.zxing.BarcodeFormat
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.MultiFormatReader
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.common.HybridBinarizer
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

/**
 * 扫码取景：CameraX 预览 + ZXing 本地解码。帧只在手机本地处理，
 * 不上传、不落盘；解出第一个结果就回调并停止继续解码。
 * 调用方负责先拿到相机权限再显示本组件。
 */
@Composable
fun QrScanner(
    onScanned: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val lifecycleOwner = LocalLifecycleOwner.current
    val delivered = remember { AtomicBoolean(false) }
    val disposed = remember { AtomicBoolean(false) }
    val analysisExecutor = remember { Executors.newSingleThreadExecutor() }
    val cameraProvider = remember { AtomicReference<ProcessCameraProvider?>(null) }
    val boundPreview = remember { AtomicReference<Preview?>(null) }
    val boundAnalysis = remember { AtomicReference<ImageAnalysis?>(null) }

    // 幂等清理：先立 disposed 旗，再清 analyzer、只解绑本组件的
    // use case（不用 unbindAll，免得误伤进程里其它 CameraX 使用方）。
    val cleanup = remember {
        {
            disposed.set(true)
            val analysis = boundAnalysis.getAndSet(null)
            analysis?.clearAnalyzer()
            val preview = boundPreview.getAndSet(null)
            runCatching {
                val provider = cameraProvider.get()
                if (provider != null && preview != null && analysis != null) {
                    provider.unbind(preview, analysis)
                } else if (provider != null && preview != null) {
                    provider.unbind(preview)
                } else if (provider != null && analysis != null) {
                    provider.unbind(analysis)
                }
            }
            analysisExecutor.shutdown()
        }
    }

    DisposableEffect(Unit) {
        onDispose { cleanup() }
    }

    AndroidView(
        modifier = modifier
            .fillMaxWidth()
            .height(320.dp),
        factory = { viewContext ->
            val previewView = PreviewView(viewContext)
            val providerFuture = ProcessCameraProvider.getInstance(viewContext)
            providerFuture.addListener(
                {
                    // 初始化是异步的：页面可能已退出，退出后绝不能再绑相机
                    if (disposed.get()) return@addListener
                    val provider = runCatching { providerFuture.get() }.getOrNull() ?: return@addListener
                    if (disposed.get()) return@addListener
                    cameraProvider.set(provider)
                    val preview = Preview.Builder().build().also {
                        it.surfaceProvider = previewView.surfaceProvider
                    }
                    val analysis = ImageAnalysis.Builder()
                        .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                        .build()
                        .also { useCase ->
                            useCase.setAnalyzer(analysisExecutor) { imageProxy ->
                                val text = try {
                                    decodeQr(imageProxy)
                                } finally {
                                    imageProxy.close()
                                }
                                if (text != null && !disposed.get() &&
                                    delivered.compareAndSet(false, true)
                                ) {
                                    ContextCompat.getMainExecutor(viewContext).execute { onScanned(text) }
                                }
                            }
                        }
                    boundPreview.set(preview)
                    boundAnalysis.set(analysis)
                    runCatching {
                        provider.bindToLifecycle(
                            lifecycleOwner,
                            CameraSelector.DEFAULT_BACK_CAMERA,
                            preview,
                            analysis,
                        )
                    }
                    // 绑定期间若已退出，立即解绑自己刚绑的 use case
                    if (disposed.get()) cleanup()
                },
                ContextCompat.getMainExecutor(viewContext),
            )
            previewView
        },
        onRelease = { cleanup() },
    )
}

private fun decodeQr(imageProxy: ImageProxy): String? {
    val plane = imageProxy.planes.firstOrNull() ?: return null
    val buffer = plane.buffer
    val width = imageProxy.width
    val height = imageProxy.height
    val rowStride = plane.rowStride
    val pixelStride = plane.pixelStride
    if (width <= 0 || height <= 0) return null
    // Y 平面可能带行填充/像素步长，逐行拷成紧凑数组再交给 ZXing
    val data = ByteArray(width * height)
    val row = ByteArray(rowStride)
    for (y in 0 until height) {
        val offset = y * rowStride
        if (offset + rowStride > buffer.capacity()) return null
        buffer.position(offset)
        buffer.get(row, 0, rowStride)
        if (pixelStride == 1) {
            row.copyInto(data, y * width, 0, width)
        } else {
            for (x in 0 until width) {
                data[y * width + x] = row[x * pixelStride]
            }
        }
    }
    val source = PlanarYUVLuminanceSource(data, width, height, 0, 0, width, height, false)
    val bitmap = BinaryBitmap(HybridBinarizer(source))
    val reader = MultiFormatReader().apply {
        setHints(
            mapOf(
                DecodeHintType.TRY_HARDER to true,
                // 分享码只有 QR 一种格式，限定后不误读条形码、也更快
                DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE),
            ),
        )
    }
    return runCatching { reader.decodeWithState(bitmap).text }.getOrNull()
}
