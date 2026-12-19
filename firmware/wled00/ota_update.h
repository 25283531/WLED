//  WLED OTA update interface

#include <Arduino.h>

#ifdef ESP8266
  #include <Updater.h>
#else
   #include <Update.h>
#endif

#pragma once

// Platform-specific metadata locations
#ifdef ESP32
#define BUILD_METADATA_SECTION ".rodata_custom_desc"
#elif defined(ESP8266)
#define BUILD_METADATA_SECTION ".ver_number"
#endif


class AsyncWebServerRequest;

/**
 *  Create an OTA context object on an AsyncWebServerRequest
 * @param request Pointer to web request object
 * @return true if allocation was successful, false if not
 */
bool initOTA(AsyncWebServerRequest *request);

/**
 *  Indicate to the OTA subsystem that a reply has already been generated
 * @param request Pointer to web request object
 */
void setOTAReplied(AsyncWebServerRequest *request);


/**
 *  Retrieve the OTA result.
 * @param request Pointer to web request object
 * @return OTAResultStatus indicating result state; string with error message if the update failed.
 */
enum class OTAResultStatus {
  TryAgain,  // caller must deferResponse() and retry - need additional resources (JSON lock) to complete validation
  Replied,   // response already sent; no action needed
  Ready,     // result available; send response based on error string
};
std::pair<OTAResultStatus, String> getOTAResult(AsyncWebServerRequest *request);

/**
 *  Process a block of OTA data.  This is a passthrough of an ArUploadHandlerFunction.
 * Requires that initOTA be called on the handler object before any work will be done.
 * @param request Pointer to web request object
 * @param index Offset in to uploaded file
 * @param data New data bytes
 * @param len Length of new data bytes
 * @param isFinal Indicates that this is the last block
 * @return bool indicating if a reply is necessary; string with error message if the update failed.
 */
void handleOTAData(AsyncWebServerRequest *request, size_t index, uint8_t *data, size_t len, bool isFinal);

/**
 * True while an OTA upload (legacy multipart or chunked) is in progress.
 * The main loop uses this to stay out of the way on single-core chips
 * (ESP32-C3): touch polling, notifications, usermods and strip service
 * competing with AsyncTCP + flash writes starve the upload until the
 * client times out.
 */
#ifdef WLED_DISABLE_OTA
// No OTA endpoints are registered in this build, so no upload or
// deferred cleanup can ever be pending. Inline stubs keep callers
// (wled.cpp main loop) free of conditional-compilation branches
// and of any dependency on ota_update.cpp definitions.
inline bool otaUploadInProgress() { return false; }
inline void otaHousekeeping() {}
#else
bool otaUploadInProgress();

/** Abort a stale chunked OTA session (no chunk for 60 s). Call from loop(). */
void otaHousekeeping();
#endif

/**
 * True while a multipart OTA context detached by a disconnect
 * cleanup lock timeout still waits for otaHousekeeping() to finish
 * it. The main loop stays in its OTA-parked branch until drained,
 * even if the upload itself never set the in-progress flag.
 */
#ifdef WLED_DISABLE_OTA
inline bool otaDeferredCleanupPending() { return false; }
#else
bool otaDeferredCleanupPending();
#endif

#if defined(ARDUINO_ARCH_ESP32) && !defined(WLED_DISABLE_OTA)
/**
 * OTA size/heap budget (product builds; keep in sync with
 * platformio_override.ini partition comments):
 *   G01 (ESP32-C3, 4 MB flash): app partition 1.5 MiB,
 *     usable image <= 1.5 MiB - 4 KB (sector reserve/alignment)
 *   C01 (ESP32-S3, 16 MB flash): app partition 3 MiB,
 *     usable image <= 3 MiB - 4 KB
 *   Chunked upload: <= 16 KB raw body per request, acked per chunk
 *   Validation window: first 768 B (256 B metadata offset +
 *     512 B search range) buffered before Update.begin()
 *   Request heap budget: ~12 KB, AsyncTCP queue depth 6 --
 *     larger in-flight bodies starve the single-core C3
 *   During OTA on G01: WebSocket clients are closed
 *     (ws.closeAll) and the strip/usermods are parked; the app
 *     reconnects after reboot or after a failed update resumes
 *
 * Chunked OTA protocol (flow-controlled alternative to one giant
 * multipart POST, which repeatedly stalls on ESP32-C3):
 *   POST /ota/begin?size=<total bytes>
 *   POST /ota/chunk?offset=<n>   raw body, <= 16 KB, acked per chunk
 *   POST /ota/end                verify + reboot
 *   POST /ota/abort
 * Each returns an empty string on success or an error message.
 * otaChunkWrite() also reports the device-side written offset so the
 * client can resync after a lost ack instead of restarting.
 */
String otaChunkBegin(size_t totalSize, bool skipValidation = false);
String otaChunkWrite(size_t offset, const uint8_t* data, size_t len, size_t* writtenOut);
String otaChunkEnd();
String otaChunkAbort();
#endif

/**
 * Mark currently running firmware as valid to prevent auto-rollback on reboot.
 * This option can be enabled in some builds/bootloaders, it is an sdkconfig flag.
 */
void markOTAvalid();

#if defined(ARDUINO_ARCH_ESP32) && !defined(WLED_DISABLE_OTA)

/**
 * Get bootloader SHA256 as hex string
 * @return String containing 64-character hex representation of SHA256 hash
 */
String getBootloaderSHA256Hex();

/**
 * Create a bootloader OTA context object on an AsyncWebServerRequest
 * @param request Pointer to web request object
 * @return true if allocation was successful, false if not
 */
bool initBootloaderOTA(AsyncWebServerRequest *request);

/**
 * Indicate to the bootloader OTA subsystem that a reply has already been generated
 * @param request Pointer to web request object
 */
void setBootloaderOTAReplied(AsyncWebServerRequest *request);

/**
 * Retrieve the bootloader OTA result.
 * @param request Pointer to web request object
 * @return bool indicating if a reply is necessary; string with error message if the update failed.
 */
std::pair<bool, String> getBootloaderOTAResult(AsyncWebServerRequest *request);

/**
 * Process a block of bootloader OTA data. This is a passthrough of an ArUploadHandlerFunction.
 * Requires that initBootloaderOTA be called on the handler object before any work will be done.
 * @param request Pointer to web request object
 * @param index Offset in to uploaded file
 * @param data New data bytes
 * @param len Length of new data bytes
 * @param isFinal Indicates that this is the last block
 */
void handleBootloaderOTAData(AsyncWebServerRequest *request, size_t index, uint8_t *data, size_t len, bool isFinal);
#endif

