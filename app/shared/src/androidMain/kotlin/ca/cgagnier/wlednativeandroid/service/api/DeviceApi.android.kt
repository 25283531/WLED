package ca.cgagnier.wlednativeandroid.service.api

import io.ktor.client.HttpClient
import io.ktor.client.engine.okhttp.OkHttp
import kotlinx.serialization.json.Json
import okhttp3.OkHttpClient
import java.io.File

suspend fun DeviceApi.updateDevice(binaryFile: File): ApiResponse<String> =
    updateDevice(binaryFile.readBytes(), binaryFile.name)

fun DeviceApiFactory.Companion.createHttpClient(okHttpClient: OkHttpClient, json: Json = defaultJson): HttpClient =
    HttpClient(OkHttp) {
        engine {
            preconfigured = okHttpClient
        }
        installDeviceHttpClientDefaults(json)
    }

operator fun DeviceApiFactory.Companion.invoke(
    okHttpClient: OkHttpClient,
    json: Json = defaultJson,
): DeviceApiFactory = DeviceApiFactory(createHttpClient(okHttpClient, json))

/**
 * Dedicated client for first-contact probes. A single instance is
 * reused (creating an OkHttpClient per probe leaked dispatcher
 * threads/pools — restart probing runs every 800 ms); evicting the
 * pool before each use still forces a brand-new connection, so a
 * dead pre-reboot socket to the same address is never reused.
 */
private object FreshProbeClient {
    val okHttp: OkHttpClient = OkHttpClient.Builder().build()
    val ktor: HttpClient = DeviceApiFactory.createHttpClient(okHttp)
}

actual fun freshDeviceHttpClient(): HttpClient? {
    FreshProbeClient.okHttp.connectionPool.evictAll()
    return FreshProbeClient.ktor
}
