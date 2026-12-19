/*
 * ADC manager to handle continuous ADC sampling in parallel with single-shot pin reads
 * by @dedehai (2026) licensed under EUPL 1.2 license
 */

#pragma once

#ifdef ARDUINO_ARCH_ESP32
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)

#include <stdint.h>
#include <atomic>
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_adc/adc_continuous.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_adc/adc_cali.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S2)
  #define WLED_ADC_DIGI_FORMAT ADC_DIGI_OUTPUT_FORMAT_TYPE1
  #define WLED_ADC_OUT_TYPE    type1
#else
  #define WLED_ADC_DIGI_FORMAT ADC_DIGI_OUTPUT_FORMAT_TYPE2
  #define WLED_ADC_OUT_TYPE    type2
#endif

class WLEDAdcManager {
public:
  static WLEDAdcManager& instance();

  // Driver lifecycle: a non-null handle is NOT proof of sampling.
  // Only RUNNING may be reported as success / read from.
  enum class AdcState : uint8_t { EMPTY, HANDLE_CREATED, CONFIGURED, RUNNING, STOP_FAILED };

  // sessionOut receives the ownership token of the session this call
  // created (also when init fails but a residual driver is retained for
  // retry); 0 means this call owns nothing and must not call end().
  // begin() never replaces a live session: while a session exists it
  // fails (sessionOut=0) until the owner releases it via end(token).
  bool begin(uint8_t pin, uint32_t sampleRateHz, uint16_t samplesPerFrame, uint64_t* sessionOut = nullptr);
  // Idempotent and ownership-checked: a token that does not match the
  // live session (or 0) releases nothing and returns true, so a caller
  // can never stop another owner's session. false = lock timeout or
  // driver not confirmed released; caller keeps ownership and retries.
  bool end(uint32_t timeoutMs = 100, uint64_t sessionId = 0);
  // Lock-free status reads (atomics): safe from any task, never stall
  // the caller behind readSamples()/analogRead() holding the mutex.
  bool hasSession() const { return _hasSession.load(); }
  bool isRunning() const { return _state.load() == AdcState::RUNNING; }
  AdcState state() const { return _state.load(); }
  // Runtime health for the session owner: sampling and not failed.
  // Transient pauses (analogRead/overflow recycle) read unhealthy;
  // callers should require persistence before restarting the source.
  bool isHealthy() const { return isRunning() && !_sessionFailed.load(); }

  uint16_t readSamples(int16_t* buffer, uint16_t numSamples, uint32_t timeoutMs = 100);

  int analogRead(uint8_t pin);
  int analogReadMilliVolts(uint8_t pin);

private:
  WLEDAdcManager();
  ~WLEDAdcManager();
  WLEDAdcManager(const WLEDAdcManager&) = delete;
  WLEDAdcManager& operator=(const WLEDAdcManager&) = delete;

  static bool _pinToChannel(uint8_t pin, adc_channel_t* ch);

  bool _initContinuousADC();
  bool _endContinuousADC(); // false = driver not confirmed released, ctx/handle kept
  bool _releaseSessionLocked(); // mutex held: end driver + free ctx/session; false = kept for retry
  void _drainToCache();
  bool _oneshotRead(adc_channel_t ch, int* outRaw);
  int _analogReadLocked(uint8_t pin); // mutex held; analogReadMilliVolts must not nest analogRead()
  bool _initCali();                   // mutex held
  void _deleteCaliLocked();           // mutex held (or no mutex): delete only the created scheme
  // Which calibration scheme _cali was created with: the curve- and
  // line-fitting delete functions are not interchangeable, and a
  // chip may support both -- deleting via both (or the wrong one)
  // is a double/wrong free.
  enum class CalibScheme : uint8_t { None, CurveFitting, LineFitting };

  struct ContinuousCtx;          // forward declaration
  SemaphoreHandle_t _mutex;
  adc_cali_handle_t _cali;              // mutex-guarded
  CalibScheme       _caliScheme = CalibScheme::None; // mutex-guarded
  ContinuousCtx*    _ctx;        // nullptr when no session exists (mutex-guarded)
  std::atomic<AdcState> _state{AdcState::EMPTY};
  std::atomic<bool> _hasSession{false};
  std::atomic<bool> _sessionFailed{false}; // mirror of ctx->failed for lock-free health reads
  uint64_t          _sessionId = 0;     // token of the live session, 0 = none (mutex-guarded)
  uint64_t          _nextSessionId = 1; // monotonic 64-bit, wrap skips 0
};

// override of native Arduino functions for compatibility with external usermods

#undef analogRead
#define analogRead(pin) WLEDAdcManager::instance().analogRead(pin)
#undef analogReadMilliVolts
#define analogReadMilliVolts(pin) WLEDAdcManager::instance().analogReadMilliVolts(pin)
// ESP8266: do not override analogRead
// we could add analogReadMilliVolts() which would just return (int)(analogRead(pin) / 1023.0f);
#endif // ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
#endif // ARDUINO_ARCH_ESP32
