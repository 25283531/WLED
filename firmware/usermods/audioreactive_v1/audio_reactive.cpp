
#include "wled.h"
#include "lumi_log.h"

#ifdef ARDUINO_ARCH_ESP32
#include <freertos/FreeRTOS.h> // explicit: INCLUDE_eTaskGetState must be visible below
#include <freertos/task.h>

#if ESP_IDF_VERSION_MAJOR >= 5
#include <driver/i2s_std.h>   // new I2S driver - IDF v5.x and v6.x (legacy driver removed in IDF v6.0)
#else
#include <driver/i2s.h>       // legacy I2S driver - IDF v4.x only
#if defined(CONFIG_IDF_TARGET_ESP32)
#include <driver/adc.h>  // legacy ADC driver causes bootloops in V5
#endif
#endif

#endif

#if defined(ARDUINO_ARCH_ESP32) && (defined(WLED_DEBUG) || defined(SR_DEBUG))
#include <esp_timer.h>
#endif

#if defined(UM_AUDIOREACTIVE_BLE_SYNC) && defined(ARDUINO_ARCH_ESP32)
#define AR_BLE_SYNC_SUPPORTED
#include <NimBLEDevice.h>
#include "lumi_ble_shared.h"
#endif

/*
 * Usermods allow you to add own functionality to WLED more easily
 * See: https://github.com/wled-dev/WLED/wiki/Add-own-functionality
 * 
 * This is an audioreactive v2 usermod.
 * ....
 */

#define FFT_PREFER_EXACT_PEAKS  // use Blackman-Harris FFT windowing instead of Flat Top -> results in "sharper" peaks and less "leaking" into other frequencies (credits to @softhack)

/*
 * Note on FFT variants:
 * - ArduinoFFT: uses floating point calculations, very slow on S2 and C3 (no FPU)
 * - ESP-IDF DSP library:
     - faster but uses ~13k of extra flash on ESP32 and S3
 *   - uses integer math on S2 and C3: slightly less accurate but over 10x faster than ArduinoFFT and uses less flash
     - not available in IDF < 4.4
 * - ArduinoFFT is used by default on ESP32 and S3
 * - ESP-IDF DSP FFT with integer math is used by default on S2 and C3
 * - defines:
 *   - UM_AUDIOREACTIVE_USE_ARDUINO_FFT: use ArduinoFFT library for FFT
 *   - UM_AUDIOREACTIVE_USE_ESPDSP_FFT:  use ESP-IDF DSP for FFT
*/

//#define UM_AUDIOREACTIVE_USE_ESPDSP_FFT  // default on S2 and C3
//#define UM_AUDIOREACTIVE_USE_INTEGER_FFT // use integer FFT if using ESP-IDF DSP library, always used on chips with no FPU (UM_AUDIOREACTIVE_USE_ARDUINO_FFT takes priority)
//#define UM_AUDIOREACTIVE_USE_ARDUINO_FFT // default on ESP32 and S3

#if !defined(FFTTASK_PRIORITY)
#define FFTTASK_PRIORITY 1 // standard: looptask prio
//#define FFTTASK_PRIORITY 2 // above looptask, below asyc_tcp
//#define FFTTASK_PRIORITY 4 // above asyc_tcp
#endif

// Comment/Uncomment to toggle usb serial debugging
// #define MIC_LOGGER                   // MIC sampling & sound input debugging (serial plotter)
// #define FFT_SAMPLING_LOG             // FFT result debugging
// #define SR_DEBUG                     // generic SR DEBUG messages

#ifdef SR_DEBUG
  #define DEBUGSR_PRINT(x) DEBUGOUT.print(x)
  #define DEBUGSR_PRINTLN(x) DEBUGOUT.println(x)
  #define DEBUGSR_PRINTF(x...) DEBUGOUT.printf(x)
#else
  #define DEBUGSR_PRINT(x)
  #define DEBUGSR_PRINTLN(x)
  #define DEBUGSR_PRINTF(x...)
#endif

#if defined(MIC_LOGGER) || defined(FFT_SAMPLING_LOG)
  #define PLOT_PRINT(x) DEBUGOUT.print(x)
  #define PLOT_PRINTLN(x) DEBUGOUT.println(x)
  #define PLOT_PRINTF(x...) DEBUGOUT.printf(x)
#else
  #define PLOT_PRINT(x)
  #define PLOT_PRINTLN(x)
  #define PLOT_PRINTF(x...)
#endif

#define MAX_PALETTES 3

static volatile bool disableSoundProcessing = false;      // if true, sound processing (FFT, filters, AGC) will be suspended. "volatile" as its shared between tasks.
static uint8_t audioSyncEnabled = 0;          // bit field: bit 0 - send, bit 1 - receive (config value)
static bool udpSyncConnected = false;         // UDP connection status -> true if connected to multicast group

#define NUM_GEQ_CHANNELS 16                                           // number of frequency channels. Don't change !!

// audioreactive variables
#ifdef ARDUINO_ARCH_ESP32
    #ifndef SR_AGC // Automatic gain control mode
    #define SR_AGC 0 // default mode = off
    #endif
static float    micDataReal = 0.0f;             // MicIn data with full 24bit resolution - lowest 8bit after decimal point
static float    multAgc = 1.0f;                 // sample * multAgc = sampleAgc. Our AGC multiplier
static float    sampleAvg = 0.0f;               // Smoothed Average sample - sampleAvg < 1 means "quiet" (simple noise gate)
static float    sampleAgc = 0.0f;               // Smoothed AGC sample
static uint8_t  soundAgc = SR_AGC;              // Automatic gain control: 0 - off, 1 - normal, 2 - vivid, 3 - lazy (config value)
#endif
//static float    volumeSmth = 0.0f;              // either sampleAvg or sampleAgc depending on soundAgc; smoothed sample
static float FFT_MajorPeak = 1.0f;              // FFT: strongest (peak) frequency
static float FFT_Magnitude = 0.0f;              // FFT: volume (magnitude) of peak frequency
static bool samplePeak = false;      // Boolean flag for peak - used in effects. Responding routine may reset this flag. Auto-reset after strip.getFrameTime()
static bool udpSamplePeak = false;   // Boolean flag for peak. Set at the same time as samplePeak, but reset by transmitAudioData
static unsigned long timeOfPeak = 0; // time of last sample peak detection.
static uint8_t fftResult[NUM_GEQ_CHANNELS]= {0};// Our calculated freq. channel result table to be used by effects
static float   audioNormVol = 0.0f;  // 统一归一化层输出音量（本地麦克风 / 蓝牙 / WiFi 直通同一口径）

// TODO: probably best not used by receive nodes
//static float agcSensitivity = 128;            // AGC sensitivity estimation, based on agc gain (multAgc). calculated by getSensitivity(). range 0..255

// user settable parameters for limitSoundDynamics()
#ifdef UM_AUDIOREACTIVE_DYNAMICS_LIMITER_OFF
static bool limiterOn = false;                 // bool: enable / disable dynamics limiter
#else
static bool limiterOn = true;
#endif
static uint16_t attackTime =  80;             // int: attack time in milliseconds. Default 0.08sec
static uint16_t decayTime = 1400;             // int: decay time in milliseconds.  Default 1.40sec

// peak detection
#ifdef ARDUINO_ARCH_ESP32
static void detectSamplePeak(void);  // peak detection function (needs scaled FFT results in vReal[]) - no used for 8266 receive-only mode
#endif
static void autoResetPeak(void);     // peak auto-reset function
static uint8_t maxVol = 31;          // (was 10) Reasonable value for constant volume for 'peak detector', as it won't always trigger  (deprecated)
static uint8_t binNum = 8;           // Used to select the bin for FFT based beat detection  (deprecated)

#ifdef ARDUINO_ARCH_ESP32
#if !defined(UM_AUDIOREACTIVE_USE_ESPDSP_FFT) && (defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32))
#define UM_AUDIOREACTIVE_USE_ARDUINO_FFT // use ArduinoFFT library for FFT instead of ESP-IDF DSP library by default on ESP32 and S3
#endif

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(4, 4, 0)
#define UM_AUDIOREACTIVE_USE_ARDUINO_FFT // DSP FFT library is not available in ESP-IDF < 4.4
#endif

#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
#include <arduinoFFT.h> // ArduinoFFT library for FFT and window functions
#undef UM_AUDIOREACTIVE_USE_INTEGER_FFT // arduinoFFT has not integer support
#else
#include "dsps_fft2r.h" // ESP-IDF DSP library for FFT and window functions
#ifdef FFT_PREFER_EXACT_PEAKS
#include "dsps_wind_blackman_harris.h"
#else
#include "dsps_wind_flat_top.h"
#endif
#if !SOC_CPU_HAS_FPU
#define UM_AUDIOREACTIVE_USE_INTEGER_FFT // always use integer FFT on MCU's with no hardware float unit
#endif
#endif // UM_AUDIOREACTIVE_USE_ARDUINO_FFT

#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
using FFTsampleType = float;
using FFTmathType = float;
#define FFTabs fabsf
#else
using FFTsampleType = int16_t;
using FFTmathType = int32_t;
#define FFTabs abs
#endif
// These are the input and output vectors.  Input vectors receive computed results from FFT.
static FFTsampleType* valFFT = nullptr;
#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
static float* vImag = nullptr; // imaginary part of FFT results
#endif

// pre-computed window function
static FFTsampleType* windowFFT = nullptr;
// AI: below section was generated by an AI
// Raw allocation bases for the aligned float-DSP buffers. Keeping them
// lets lazy microphone shutdown actually return the FFT heap instead of
// only dropping the aligned view pointers.
static void* valFFTRaw = nullptr;
static void* windowFFTRaw = nullptr;
static volatile bool fftTaskStopRequested = false;
static volatile bool fftTaskExited = false; // task reports exit; owner deletes it
// AI: end

// use audio source class (ESP32 specific)
#include "audio_source.h"
constexpr int BLOCK_SIZE = 128;                  // I2S buffer size (samples)

// globals
static uint8_t inputLevel = 128;              // UI slider value
#ifndef SR_SQUELCH
  static uint8_t soundSquelch = 10;                  // squelch value for volume reactive routines (config value)
#else
  static uint8_t soundSquelch = SR_SQUELCH;          // squelch value for volume reactive routines (config value)
#endif
#ifndef SR_GAIN
  static uint8_t sampleGain = 60;                    // sample gain (config value)
#else
  static uint8_t sampleGain = SR_GAIN;               // sample gain (config value)
#endif
// user settable options for FFTResult scaling
static uint8_t FFTScalingMode = 3;            // 0 none; 1 optimized logarithmic; 2 optimized linear; 3 optimized square root

// 
// AGC presets
//  Note: in C++, "const" implies "static" - no need to explicitly declare everything as "static const"
// 
#define AGC_NUM_PRESETS 3 // AGC presets:          normal,   vivid,    lazy
const double agcSampleDecay[AGC_NUM_PRESETS]  = { 0.9994f, 0.9985f, 0.9997f}; // decay factor for sampleMax, in case the current sample is below sampleMax
const float agcZoneLow[AGC_NUM_PRESETS]       = {      32,      28,      36}; // low volume emergency zone
const float agcZoneHigh[AGC_NUM_PRESETS]      = {     240,     240,     248}; // high volume emergency zone
const float agcZoneStop[AGC_NUM_PRESETS]      = {     336,     448,     304}; // disable AGC integrator if we get above this level
const float agcTarget0[AGC_NUM_PRESETS]       = {     112,     144,     164}; // first AGC setPoint -> between 40% and 65%
const float agcTarget0Up[AGC_NUM_PRESETS]     = {      88,      64,     116}; // setpoint switching value (a poor man's bang-bang)
const float agcTarget1[AGC_NUM_PRESETS]       = {     220,     224,     216}; // second AGC setPoint -> around 85%
const double agcFollowFast[AGC_NUM_PRESETS]   = { 1/192.f, 1/128.f, 1/256.f}; // quickly follow setpoint - ~0.15 sec
const double agcFollowSlow[AGC_NUM_PRESETS]   = {1/6144.f,1/4096.f,1/8192.f}; // slowly follow setpoint  - ~2-15 secs
const double agcControlKp[AGC_NUM_PRESETS]    = {    0.6f,    1.5f,   0.65f}; // AGC - PI control, proportional gain parameter
const double agcControlKi[AGC_NUM_PRESETS]    = {    1.7f,   1.85f,    1.2f}; // AGC - PI control, integral gain parameter
const float agcSampleSmooth[AGC_NUM_PRESETS]  = {  1/12.f,   1/6.f,  1/16.f}; // smoothing factor for sampleAgc (use rawSampleAgc if you want the non-smoothed value)
// AGC presets end

static AudioSource *audioSource = nullptr;
static bool useBandPassFilter = false;                    // if true, enables a hard cutoff bandpass filter. Applies after FFT.
static bool useMicFilter = false;                         // if true, enables a IIR bandpass filter 80Hz-20Khz to remove noise. Applies before FFT.
////////////////////
// Begin FFT Code //
////////////////////

// some prototypes, to ensure consistent interfaces
static float fftAddAvg(int from, int to);   // average of several FFT result bins
void FFTcode(void * parameter);      // audio processing task: read samples, run FFT, fill GEQ channels from FFT results
static void runMicFilter(uint16_t numSamples, FFTsampleType *sampleBuffer);
static void postProcessFFTResults(bool noiseGateOpen, int numberOfChannels); // post-processing and post-amp of GEQ channels
static void audioNormUpdate(const float *lin);                               // 统一音频归一化层（三通道唯一出口）

static TaskHandle_t FFT_Task = nullptr;

// Table of multiplication factors so that we can even out the frequency response.
static float fftResultPink[NUM_GEQ_CHANNELS] = { 1.70f, 1.71f, 1.73f, 1.78f, 1.68f, 1.56f, 1.55f, 1.63f, 1.79f, 1.62f, 1.80f, 2.06f, 2.47f, 3.35f, 6.83f, 9.55f };

// globals and FFT Output variables shared with animations
#if defined(WLED_DEBUG) || defined(SR_DEBUG)
static uint64_t fftTime = 0;
static uint64_t sampleTime = 0;
#endif

// FFT Task variables (filtering and post-processing)
static float   fftCalc[NUM_GEQ_CHANNELS] = {0.0f};                    // Try and normalize fftBin values to a max of 4096, so that 4096/16 = 256.
static float   fftAvg[NUM_GEQ_CHANNELS] = {0.0f};                     // Calculated frequency channel results, with smoothing (used if dynamics limiter is ON)
#ifdef SR_DEBUG
static float   fftResultMax[NUM_GEQ_CHANNELS] = {0.0f};               // A table used for testing to determine how our post-processing is working.
#endif

// audio source parameters and constant
constexpr SRate_t SAMPLE_RATE = 22050;        // Base sample rate in Hz - 22Khz is a standard rate. Physical sample time -> 23ms
//constexpr SRate_t SAMPLE_RATE = 16000;        // 16kHz - use if FFTtask takes more than 20ms. Physical sample time -> 32ms
//constexpr SRate_t SAMPLE_RATE = 20480;        // Base sample rate in Hz - 20Khz is experimental.    Physical sample time -> 25ms
//constexpr SRate_t SAMPLE_RATE = 10240;        // Base sample rate in Hz - previous default.         Physical sample time -> 50ms
#define FFT_MIN_CYCLE 21                      // minimum time before FFT task is repeated. Use with 22Khz sampling
//#define FFT_MIN_CYCLE 30                      // Use with 16Khz sampling
//#define FFT_MIN_CYCLE 23                      // minimum time before FFT task is repeated. Use with 20Khz sampling
//#define FFT_MIN_CYCLE 46                      // minimum time before FFT task is repeated. Use with 10Khz sampling

// FFT Constants
constexpr uint16_t samplesFFT = 512;            // Samples in an FFT batch - This value MUST ALWAYS be a power of 2
constexpr uint16_t samplesFFT_2 = 256;          // meaningfull part of FFT results - only the "lower half" contains useful information.
// the following are observed values, supported by a bit of "educated guessing"
//#define FFT_DOWNSCALE 0.65f                             // 20kHz - downscaling factor for FFT results - "Flat-Top" window @20Khz, old freq channels 
#ifdef FFT_PREFER_EXACT_PEAKS
#define FFT_DOWNSCALE 0.40f                             // downscaling factor for FFT results, RMS averaging for "Blackman-Harris" Window @22kHz (credit to MM)
#else
#define FFT_DOWNSCALE 0.46f                             // downscaling factor for FFT results - for "Flat-Top" window @22Khz, new freq channels
#endif
#define LOG_256  5.54517744f                            // log(256)

// Create FFT object
// lib_deps += https://github.com/kosme/arduinoFFT#develop @ 1.9.2
// these options actually cause slow-downs on all esp32 processors, don't use them.
// #define FFT_SPEED_OVER_PRECISION     // enables use of reciprocals (1/x etc) - not faster on ESP32
// #define FFT_SQRT_APPROXIMATION       // enables "quake3" style inverse sqrt  - slower on ESP32
// Below options are forcing ArduinoFFT to use sqrtf() instead of sqrt()
// #define sqrt_internal sqrtf          // see https://github.com/kosme/arduinoFFT/pull/83 - since v2.0.0 this must be done in build_flags

// Helper functions

// compute average of several FFT result bins
static float fftAddAvg(int from, int to) {
  FFTmathType result = 0;
  for (int i = from; i <= to; i++) {
    result += valFFT[i];
  }
 #if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
  result = result * 0.0625; // divide by 16 to reduce magnitude. Want end result to be scaled linear and ~4096 max.
 #else
  result *= 32; // scale result to match float values. note: raw scaling value between float and int is 512, float version is scaled down by 16
#endif
  return float(result) / float(to - from + 1); // return average as float
}

// AI: below section was generated by an AI
// Allocate FFT work buffers only while the local microphone is selected.
// Network/BLE receive paths already carry 16 analysed bands, so they need
// neither these buffers nor the FFT task.
static bool allocateFFTBuffers()
{
  if (valFFT != nullptr) return true;
#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
  valFFT = (float*) calloc(samplesFFT, sizeof(float));
  vImag  = (float*) calloc(samplesFFT, sizeof(float));
  if ((valFFT == nullptr) || (vImag == nullptr)) {
    free(valFFT); valFFT = nullptr;
    free(vImag); vImag = nullptr;
    return false;
  }
#elif !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
  valFFTRaw = heap_caps_malloc((2 * samplesFFT * sizeof(float)) + 16, MALLOC_CAP_8BIT);
  windowFFTRaw = heap_caps_malloc((samplesFFT * sizeof(float)) + 16, MALLOC_CAP_8BIT);
  if ((valFFTRaw == nullptr) || (windowFFTRaw == nullptr)) {
    free(valFFTRaw); valFFTRaw = nullptr;
    free(windowFFTRaw); windowFFTRaw = nullptr;
    return false;
  }
  valFFT = (float*)(((uintptr_t)valFFTRaw + 15) & ~15);
  windowFFT = (float*)(((uintptr_t)windowFFTRaw + 15) & ~15);
  if (dsps_fft2r_init_fc32(NULL, samplesFFT) != ESP_OK) {
    free(valFFTRaw); valFFTRaw = nullptr; valFFT = nullptr;
    free(windowFFTRaw); windowFFTRaw = nullptr; windowFFT = nullptr;
    return false;
  }
#ifdef FFT_PREFER_EXACT_PEAKS
  dsps_wind_blackman_harris_f32(windowFFT, samplesFFT);
#else
  dsps_wind_flat_top_f32(windowFFT, samplesFFT);
#endif
#else
  valFFT = (int16_t*) calloc(sizeof(int16_t), samplesFFT * 2);
  windowFFT = (int16_t*) calloc(sizeof(int16_t), samplesFFT);
  float *windowFloat = (float*) calloc(sizeof(float), samplesFFT);
  if ((valFFT == nullptr) || (windowFFT == nullptr) || (windowFloat == nullptr)) {
    free(valFFT); valFFT = nullptr;
    free(windowFFT); windowFFT = nullptr;
    free(windowFloat);
    return false;
  }
  if (dsps_fft2r_init_sc16(NULL, samplesFFT) != ESP_OK) {
    free(valFFT); valFFT = nullptr;
    free(windowFFT); windowFFT = nullptr;
    free(windowFloat);
    return false;
  }
#ifdef FFT_PREFER_EXACT_PEAKS
  dsps_wind_blackman_harris_f32(windowFloat, samplesFFT);
#else
  dsps_wind_flat_top_f32(windowFloat, samplesFFT);
#endif
  for (int i = 0; i < samplesFFT; i++) windowFFT[i] = (int16_t)(windowFloat[i] * 32767.0f);
  free(windowFloat);
#endif
  return true;
}

static void freeFFTBuffers()
{
#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
  free(valFFT); valFFT = nullptr;
  free(vImag); vImag = nullptr;
#elif !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
  dsps_fft2r_deinit_fc32();
  free(valFFTRaw); valFFTRaw = nullptr; valFFT = nullptr;
  free(windowFFTRaw); windowFFTRaw = nullptr; windowFFT = nullptr;
#else
  dsps_fft2r_deinit_sc16();
  free(valFFT); valFFT = nullptr;
  free(windowFFT); windowFFT = nullptr;
#endif
}
// AI: end

//
// FFT main task
//
void FFTcode(void * parameter)
{
  DEBUGSR_PRINT("FFT started on core: "); DEBUGSR_PRINTLN(xPortGetCoreID());
  // AI: below section was generated by an AI
  if (valFFT == nullptr) {
    fftTaskExited = true;
    vTaskSuspend(nullptr); // owner (main loop) deletes the task
    return;
  }
#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
  ArduinoFFT<float> FFT = ArduinoFFT<float>(valFFT, vImag, samplesFFT, SAMPLE_RATE, true);
#endif
  // AI: end

  // see https://www.freertos.org/vtaskdelayuntil.html
  const TickType_t xFrequency = FFT_MIN_CYCLE * portTICK_PERIOD_MS;  

  TickType_t xLastWakeTime = xTaskGetTickCount();
  for(;;) {
    // AI: below section was generated by an AI
    if (fftTaskStopRequested) {
      // Cooperative exit: report and suspend; the owner deletes this
      // task and only then deinitialises ADC/I2S and frees buffers.
      // (Self-delete + clearing the shared handle raced the owner.)
      fftTaskExited = true;
      vTaskSuspend(nullptr);
      return;
    }
    // AI: end
    delay(1);           // DO NOT DELETE THIS LINE! It is needed to give the IDLE(0) task enough time and to keep the watchdog happy.
                        // taskYIELD(), yield(), vTaskDelay() and esp_task_wdt_feed() didn't seem to work.

    // Don't run FFT computing code if we're in Receive mode or in realtime mode
    if (disableSoundProcessing || (audioSyncEnabled & 0x02)) {
      vTaskDelayUntil( &xLastWakeTime, xFrequency);        // release CPU, and let I2S fill its buffers
      continue;
    }

#if defined(WLED_DEBUG) || defined(SR_DEBUG)
    uint64_t start = esp_timer_get_time();
    bool haveDoneFFT = false; // indicates if second measurement (FFT time) is valid
#endif

    // get a fresh batch of samples from I2S
    if (audioSource) audioSource->getSamples(valFFT, samplesFFT); // note: valFFT is used as a int16_t buffer on C3 and S2, could optimize RAM use by only allocating half the size (but makes code harder to read)

#if defined(WLED_DEBUG) || defined(SR_DEBUG)
    if (start < esp_timer_get_time()) { // filter out overflows
      uint64_t sampleTimeInMillis = (esp_timer_get_time() - start +5ULL) / 10ULL; // "+5" to ensure proper rounding
      sampleTime = (sampleTimeInMillis*3 + sampleTime*7)/10; // smooth
    }
    start = esp_timer_get_time(); // start measuring FFT time
#endif

    xLastWakeTime = xTaskGetTickCount();       // update "last unblocked time" for vTaskDelay

    // band pass filter - can reduce noise floor by a factor of 50 and avoid aliasing effects to base & high frequency bands
    // downside: frequencies below 100Hz will be ignored
    if (useMicFilter) runMicFilter(samplesFFT, valFFT);
    // find highest sample in the batch
    FFTsampleType maxSample = 0;                         // max sample from FFT batch
    for (int i=0; i < samplesFFT; i++) {
	    // pick our  our current mic sample - we take the max value from all samples that go into FFT
	    if ((valFFT[i] <= (INT16_MAX - 1024)) && (valFFT[i] >= (INT16_MIN + 1024)))  //skip extreme values - normally these are artefacts
        if (FFTabs(valFFT[i]) > maxSample) maxSample = FFTabs(valFFT[i]);
    }
    // release highest sample to volume reactive effects early - not strictly necessary here - could also be done at the end of the function
    // early release allows the filters (getSample() and agcAvg()) to work with fresh values - we will have matching gain and noise gate values when we want to process the FFT results.
    micDataReal = maxSample;

#ifdef SR_DEBUG
    if (true) {  // this allows measure FFT runtimes, as it disables the "only when needed" optimization 
#else
    if (sampleAvg > 0.25f) { // noise gate open means that FFT results will be used. Don't run FFT if results are not needed.
#endif

#ifdef UM_AUDIOREACTIVE_USE_ARDUINO_FFT
      // run Arduino FFT (takes 3-5ms on ESP32, ~12ms on ESP32-S2, ~20ms on ESP32-C3)
      memset(vImag, 0, samplesFFT * sizeof(float));               // set imaginary parts to 0
      FFT.dcRemoval();                                            // remove DC offset
#ifdef FFT_PREFER_EXACT_PEAKS
      FFT.windowing(FFTWindow::Blackman_Harris, FFTDirection::Forward);  // Weigh data using "Blackman- Harris" window - sharp peaks due to excellent sideband rejection
#else
      FFT.windowing( FFTWindow::Flat_top, FFTDirection::Forward); // Weigh data using "Flat Top" function - better amplitude accuracy
#endif
      FFT.compute( FFTDirection::Forward );                       // Compute FFT
      FFT.complexToMagnitude();                                   // Compute magnitudes
      valFFT[0] = 0;   // The remaining DC offset on the signal produces a strong spike on position 0 that should be eliminated to avoid issues.
      FFT.majorPeak(&FFT_MajorPeak, &FFT_Magnitude);              // let the effects know which freq was most dominant
      // note: scaling is done in fftAddAvg(), so we don't scale here
#else
      // run run float DSP FFT (takes ~x ms on ESP32, ~x ms on ESP32-S2, , ~x ms on ESP32-C3) TODO: test and fill in these values
      // remove DC offset
      FFTmathType sum = 0;
      for (int i = 0; i < samplesFFT; i++) sum += valFFT[i];
      FFTmathType mean = sum / (FFTmathType)samplesFFT;
      for (int i = 0; i < samplesFFT; i++) valFFT[i] -= mean;
#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
      //apply window function to samples and fill buffer with interleaved complex values [Re,Im,Re,Im,...]
      for (int i = samplesFFT - 1; i >= 0 ; i--) {
        // fill the buffer back to front to avoid overwriting samples
        float windowed_sample = valFFT[i] * windowFFT[i];
        valFFT[i * 2] = windowed_sample;
        valFFT[i * 2 + 1] = 0.0; // set imaginary part to zero
      }
#ifdef CONFIG_IDF_TARGET_ESP32S3
      dsps_fft2r_fc32_aes3(valFFT, samplesFFT); // ESP32 S3 optimized version of FFT
#elif defined(CONFIG_IDF_TARGET_ESP32)
      dsps_fft2r_fc32_ae32(valFFT, samplesFFT); // ESP32 optimized version of FFT
#else
      dsps_fft2r_fc32_ansi(valFFT, samplesFFT); // perform FFT using ANSI C implementation
#endif
      dsps_bit_rev_fc32(valFFT, samplesFFT);    // bit reverse
      valFFT[0] = 0;  // set DC bin to 0, as it is not needed and can cause issues
      // convert to magnitude & find FFT_MajorPeak and FFT_Magnitude
      FFT_MajorPeak = 0;
      FFT_Magnitude = 0;
      for (int i = 1; i < samplesFFT_2; i++) {  // skip [0] as it is DC offset
        float real_part = valFFT[i * 2];
        float imag_part = valFFT[i * 2 + 1];
        valFFT[i] = sqrtf(real_part * real_part + imag_part * imag_part);
        if (valFFT[i] > FFT_Magnitude) {
          FFT_Magnitude = valFFT[i];
          FFT_MajorPeak = i*(SAMPLE_RATE/samplesFFT);
        }
        // note: scaling is done in fftAddAvg(), so we don't scale here
      }
#else
      // run integer DSP FFT (takes ~x ms on ESP32, ~x ms on ESP32-S2, , ~1.5 ms on ESP32-C3) TODO: test and fill in these values
      //apply window function to samples and fill buffer with interleaved complex values [Re,Im,Re,Im,...]
      for (int i = samplesFFT - 1; i >= 0 ; i--) {
        // fill the buffer back to front to avoid overwriting samples
        int16_t windowed_sample = ((int32_t)valFFT[i] * (int32_t)windowFFT[i]) >> 15; // both values are ±15bit
        valFFT[i * 2] = windowed_sample;
        valFFT[i * 2 + 1] = 0; // set imaginary part to zero
      }
      dsps_fft2r_sc16_ansi(valFFT, samplesFFT); // perform FFT on complex value pairs (Re,Im)
      dsps_bit_rev_sc16_ansi(valFFT, samplesFFT);    // bit reverse i.e. "unshuffle" the results
      valFFT[0] = 0; // set DC bin to 0, as it is not needed and can cause issues
      // convert to magnitude, FFT returns interleaved complex values [Re,Im,Re,Im,...]
      int FFT_MajorPeak_int = 0;
      int FFT_Magnitude_int = 0;
      for (int i = 1; i < samplesFFT_2; i++) { // skip [0], it is DC offset
        int32_t real_part = valFFT[i * 2];
        int32_t imag_part = valFFT[i * 2 + 1];
        valFFT[i] = sqrt32_bw(real_part * real_part + imag_part * imag_part); // note: this should never overflow as Re and Im form a vector of maximum length 32767
        if (valFFT[i] > FFT_Magnitude_int) {
          FFT_Magnitude_int = valFFT[i]; 
          FFT_MajorPeak_int = ((i * SAMPLE_RATE)/samplesFFT);
        }
        // note: scaling is done in fftAddAvg(), so we don't scale here
      }
      FFT_Magnitude = FFT_Magnitude_int * 512; // scale to match raw float value
      FFT_MajorPeak = FFT_MajorPeak_int;
      FFT_Magnitude = FFT_Magnitude_int;
#endif
#endif
      FFT_MajorPeak = constrain(FFT_MajorPeak, 1.0f, 11025.0f);   // restrict value to range expected by effects
#if defined(WLED_DEBUG) || defined(SR_DEBUG)
      haveDoneFFT = true;
#endif
    } else { // noise gate closed - only clear results as FFT was skipped. MIC samples are still valid when we do this -> set all samples to 0
      memset(valFFT, 0, samplesFFT * sizeof(FFTsampleType));
      FFT_MajorPeak = 1;
      FFT_Magnitude = 0.001;
    }

    // mapping of FFT result bins to frequency channels
    if (fabsf(sampleAvg) > 0.5f) { // noise gate open
#if 0
    /* This FFT post processing is a DIY endeavour. What we really need is someone with sound engineering expertise to do a great job here AND most importantly, that the animations look GREAT as a result.
    *
    * Andrew's updated mapping of 256 bins down to the 16 result bins with Sample Freq = 10240, samplesFFT = 512 and some overlap.
    * Based on testing, the lowest/Start frequency is 60 Hz (with bin 3) and a highest/End frequency of 5120 Hz in bin 255.
    * Now, Take the 60Hz and multiply by 1.320367784 to get the next frequency and so on until the end. Then determine the bins.
    * End frequency = Start frequency * multiplier ^ 16
    * Multiplier = (End frequency/ Start frequency) ^ 1/16
    * Multiplier = 1.320367784
    */                                    //  Range
      fftCalc[ 0] = fftAddAvg(2,4);       // 60 - 100
      fftCalc[ 1] = fftAddAvg(4,5);       // 80 - 120
      fftCalc[ 2] = fftAddAvg(5,7);       // 100 - 160
      fftCalc[ 3] = fftAddAvg(7,9);       // 140 - 200
      fftCalc[ 4] = fftAddAvg(9,12);      // 180 - 260
      fftCalc[ 5] = fftAddAvg(12,16);     // 240 - 340
      fftCalc[ 6] = fftAddAvg(16,21);     // 320 - 440
      fftCalc[ 7] = fftAddAvg(21,29);     // 420 - 600
      fftCalc[ 8] = fftAddAvg(29,37);     // 580 - 760
      fftCalc[ 9] = fftAddAvg(37,48);     // 740 - 980
      fftCalc[10] = fftAddAvg(48,64);     // 960 - 1300
      fftCalc[11] = fftAddAvg(64,84);     // 1280 - 1700
      fftCalc[12] = fftAddAvg(84,111);    // 1680 - 2240
      fftCalc[13] = fftAddAvg(111,147);   // 2220 - 2960
      fftCalc[14] = fftAddAvg(147,194);   // 2940 - 3900
      fftCalc[15] = fftAddAvg(194,250);   // 3880 - 5000 // avoid the last 5 bins, which are usually inaccurate
#else
      /* new mapping, optimized for 22050 Hz by softhack007 */
      // bins frequency  range
      if (useBandPassFilter) {
        // skip frequencies below 100hz
        fftCalc[ 0] = 0.8f * fftAddAvg(3,4);
        fftCalc[ 1] = 0.9f * fftAddAvg(4,5);
        fftCalc[ 2] = fftAddAvg(5,6);
        fftCalc[ 3] = fftAddAvg(6,7);
        // don't use the last bins from 206 to 255. 
        fftCalc[15] = fftAddAvg(165,205) * 0.75f;   // 40 7106 - 8828 high             -- with some damping
      } else {
        fftCalc[ 0] = fftAddAvg(1,2);               // 1    43 - 86   sub-bass
        fftCalc[ 1] = fftAddAvg(2,3);               // 1    86 - 129  bass
        fftCalc[ 2] = fftAddAvg(3,5);               // 2   129 - 216  bass
        fftCalc[ 3] = fftAddAvg(5,7);               // 2   216 - 301  bass + midrange
        // don't use the last bins from 216 to 255. They are usually contaminated by aliasing (aka noise) 
        fftCalc[15] = fftAddAvg(165,215) * 0.70f;   // 50 7106 - 9259 high             -- with some damping
      }
      fftCalc[ 4] = fftAddAvg(7,10);                // 3   301 - 430  midrange
      fftCalc[ 5] = fftAddAvg(10,13);               // 3   430 - 560  midrange
      fftCalc[ 6] = fftAddAvg(13,19);               // 5   560 - 818  midrange
      fftCalc[ 7] = fftAddAvg(19,26);               // 7   818 - 1120 midrange -- 1Khz should always be the center !
      fftCalc[ 8] = fftAddAvg(26,33);               // 7  1120 - 1421 midrange
      fftCalc[ 9] = fftAddAvg(33,44);               // 9  1421 - 1895 midrange
      fftCalc[10] = fftAddAvg(44,56);               // 12 1895 - 2412 midrange + high mid
      fftCalc[11] = fftAddAvg(56,70);               // 14 2412 - 3015 high mid
      fftCalc[12] = fftAddAvg(70,86);               // 16 3015 - 3704 high mid
      fftCalc[13] = fftAddAvg(86,104);              // 18 3704 - 4479 high mid
      fftCalc[14] = fftAddAvg(104,165) * 0.88f;     // 61 4479 - 7106 high mid + high  -- with slight damping
#endif
    } else {  // noise gate closed - just decay old values
      for (int i=0; i < NUM_GEQ_CHANNELS; i++) {
        fftCalc[i] *= 0.85f;  // decay to zero
        if (fftCalc[i] < 4.0f) fftCalc[i] = 0.0f;
      }
    }

    // 粉噪补偿 + 手动增益；平滑 / AGC / 缩放 / 节拍检测统一交给归一化层
    postProcessFFTResults((fabsf(sampleAvg) > 0.25f)? true : false , NUM_GEQ_CHANNELS);
    audioNormUpdate(fftCalc);

#if defined(WLED_DEBUG) || defined(SR_DEBUG)
    if (haveDoneFFT && (start < esp_timer_get_time())) { // filter out overflows
      uint64_t fftTimeInMillis = ((esp_timer_get_time() - start) +5ULL) / 10ULL; // "+5" to ensure proper rounding
      fftTime  = (fftTimeInMillis*3 + fftTime*7)/10; // smooth
    }
#endif
    // 节拍检测已由 audioNormUpdate() 统一处理（autoResetPeak + 低频突变检测）

    #if !defined(I2S_GRAB_ADC1_COMPLETELY) && (ESP_IDF_VERSION_MAJOR < 5)
    if ((audioSource == nullptr) || (audioSource->getType() != AudioSource::Type_I2SAdc))  // the "delay trick" does not help for analog ADC
    #endif
      vTaskDelayUntil( &xLastWakeTime, xFrequency);        // release CPU, and let I2S fill its buffers

  } // for(;;)ever
} // FFTcode() task end


///////////////////////////
// Pre / Postprocessing  //
///////////////////////////

static void runMicFilter(uint16_t numSamples, FFTsampleType *sampleBuffer)          // pre-filtering of raw samples (band-pass)
{
#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
  // low frequency cutoff parameter - see https://dsp.stackexchange.com/questions/40462/exponential-moving-average-cut-off-frequency (alpha = 2π × fc / fs)
  //constexpr float alpha = 0.04f;   // 150Hz
  //constexpr float alpha = 0.03f;   // 110Hz
  //constexpr float alpha = 0.0285f; //100Hz
  constexpr float alpha = 0.0256f; //90Hz
  //constexpr float alpha = 0.0225f; // 80hz
  //constexpr float alpha = 0.01693f;// 60hz
  // high frequency cutoff  parameter
  //constexpr float beta1 = 0.75f;   // 11Khz
  //constexpr float beta1 = 0.82f;   // 15Khz
  //constexpr float beta1 = 0.8285f; // 18Khz
  constexpr float beta1 = 0.85f;  // 20Khz

  constexpr float beta2 = (1.0f - beta1) / 2.0f;
  static float last_vals[2] = { 0.0f }; // FIR high freq cutoff filter
  static float lowfilt = 0.0f;          // IIR low frequency cutoff filter

  for (int i=0; i < numSamples; i++) {
        // FIR lowpass, to remove high frequency noise
        float highFilteredSample;
        if (i < (numSamples-1)) highFilteredSample = beta1*sampleBuffer[i] + beta2*last_vals[0] + beta2*sampleBuffer[i+1];  // smooth out spikes
        else highFilteredSample = beta1*sampleBuffer[i] + beta2*last_vals[0]  + beta2*last_vals[1];                  // special handling for last sample in array
        last_vals[1] = last_vals[0];
        last_vals[0] = sampleBuffer[i];
        sampleBuffer[i] = highFilteredSample;
        // IIR highpass, to remove low frequency noise
        lowfilt += alpha * (sampleBuffer[i] - lowfilt);
        sampleBuffer[i] = sampleBuffer[i] - lowfilt;
  }
#else
  // low frequency cutoff parameter 17.15 fixed point format
  //constexpr int32_t ALPHA_FP = 1311;    // 0.04f * (1<<15) (150Hz)
  //constexpr int32_t ALPHA_FP = 983;     // 0.03f * (1<<15) (110Hz)
  //constexpr int32_t ALPHA_FP = 934;     // 0.0285f * (1<<15) (100Hz)
  constexpr int32_t ALPHA_FP = 840;       // 0.0256f * (1<<15) (90Hz)
  //constexpr int32_t ALPHA_FP = 737;     // 0.0225f * (1<<15) (80Hz)
  //constexpr int32_t ALPHA_FP = 555;     // 0.01693f * (1<<15) (60Hz)

  // high frequency cutoff parameters 16.16 fixed point format
  //constexpr int32_t BETA1_FP = 49152;   // 0.75f * (1<<16) (11KHz)
  //constexpr int32_t BETA1_FP = 53740;   // 0.82f * (1<<16) (15KHz)
  //constexpr int32_t BETA1_FP = 54297;   // 0.8285f * (1<<16) (18KHz)
  constexpr int32_t BETA1_FP = 55706;     // 0.85f * (1<<16) (20KHz)
  constexpr int32_t BETA2_FP = (65536 - BETA1_FP) / 2;  // ((1.0f - beta1) / 2.0f) * (1<<16)

  static int32_t last_vals[2] = { 0 };    // FIR high freq cutoff filter (scaled by sample range)
  static int32_t lowfilt_fp = 0;          // IIR low frequency cutoff filter (16.16 fixed point)

  for (int i = 0; i < numSamples; i++) {
    // FIR lowpass filter to remove high frequency noise
    int32_t highFilteredSample_fp;

    if (i < (numSamples - 1))
      highFilteredSample_fp = (BETA1_FP * (int32_t)sampleBuffer[i] + BETA2_FP * last_vals[0] + BETA2_FP * (int32_t)sampleBuffer[i + 1]) >> 16; // smooth out spikes
    else
      highFilteredSample_fp = (BETA1_FP * (int32_t)sampleBuffer[i] + BETA2_FP * last_vals[0] + BETA2_FP * last_vals[1]) >> 16; // special handling for last sample in array
    last_vals[1] = last_vals[0];
    last_vals[0] = (int32_t)sampleBuffer[i];
    lowfilt_fp += ALPHA_FP * (highFilteredSample_fp - (lowfilt_fp >> 15)); // low pass filter in 17.15 fixed point format
    sampleBuffer[i] = highFilteredSample_fp - (lowfilt_fp >> 15);
  }
#endif
}

static void postProcessFFTResults(bool noiseGateOpen, int numberOfChannels) // 只做粉噪补偿与手动增益，平滑/AGC/缩放统一交给 audioNormUpdate
{
    for (int i=0; i < numberOfChannels; i++) {
      if (noiseGateOpen) { // noise gate open
        fftCalc[i] *= fftResultPink[i];                        // 粉噪曲线补偿
        if (FFTScalingMode > 0) fftCalc[i] *= FFT_DOWNSCALE;   // 窗函数下缩放
        // 手动灵敏度改为统一层全局增益，这里只保留输入类型相关的固定增益
        fftCalc[i] *= ((float)sampleGain/40.0f + 1.0f/16.0f);
        if (fftCalc[i] < 0) fftCalc[i] = 0;
      } else {
        fftCalc[i] *= 0.85f;                                   // 噪声门关闭：衰减到零
        if (fftCalc[i] < 4.0f) fftCalc[i] = 0.0f;
      }
      fftCalc[i] = constrain(fftCalc[i], 0.0f, 1023.0f);
    }
}

//////////////////////////////
// 统一音频归一化层 Unified audio normalization
//////////////////////////////
// 本地麦克风 / 蓝牙 / WiFi 直通三通道的频谱输入都在这里收敛成唯一口径。
// 所有音律灯效只消费 fftResult / volumeSmth / samplePeak，不再各自做
// 增益、平滑、归一化或节拍检测，保证三通道观感一致、灯效只需调一套参数。
#define AUDIO_NORM_TARGET       200.0f    // AGC 目标峰值（线性域）
#define AUDIO_NORM_REMOTE_SCALE 300.0f    // 远程包 0~255 还原成线性幅度的标定系数

struct AudioNormState {
  float smth[NUM_GEQ_CHANNELS];   // 平滑后的 16 段线性幅度
  float agc;                      // 当前 AGC 增益
  float volSmth;                  // 统一音量 0~255
  float lowEnv;                   // 低频包络（供节拍检测）
  uint32_t lastMs;
  uint32_t lastPeakMs;
  uint32_t lastFeedMs;            // 最近一次收到音频数据（远程通道看门狗用）
  uint32_t lastIdleMs;            // 空闲衰减计时
  bool primed;
};
static AudioNormState audioNorm;

// 绝对音量等级：远程包 reserved1[0]（offset 6）携带 App 侧 AGC 之前的原始响度 0~255。
// 设备端 AGC 只归一化频谱形状，音量信息在那里被抹平；这个字节不进归一化层，
// 供"声量条"型灯效使用。老版本 App 不填该字节时回退到频谱均值（保持旧观感）。
uint8_t audioLoudness = 0;
static bool audioLoudnessValid = false;

static void audioNormUpdate(const float *lin) {
  uint32_t now = millis();
  audioNorm.lastFeedMs = now;                     // 看门狗计时：有数据流入
  if (!audioNorm.primed) {                        // 首帧只初始化，避免 dt 异常
    for (int i=0;i<NUM_GEQ_CHANNELS;i++) audioNorm.smth[i] = 0.0f;
    audioNorm.agc = 1.0f; audioNorm.volSmth = 0.0f; audioNorm.lowEnv = 0.0f;
    audioNorm.lastMs = now; audioNorm.lastPeakMs = 0; audioNorm.lastIdleMs = 0;
    audioNorm.primed = true;
    return;
  }
  float dt = (float)(now - audioNorm.lastMs) * 0.001f;
  audioNorm.lastMs = now;
  if (dt <= 0.0f) return;
  if (dt > 0.1f) dt = 0.1f;                       // 卡顿后不放大过冲

  // 1) 本帧峰值 → AGC（快攻慢放，消除三通道之间的电平差）
  float peak = 0.0f;
  for (int i=0;i<NUM_GEQ_CHANNELS;i++) if (lin[i] > peak) peak = lin[i];
  float target = (peak > 1.0f) ? (AUDIO_NORM_TARGET / peak) : audioNorm.agc;
  if (target < 0.25f) target = 0.25f; else if (target > 24.0f) target = 24.0f;
  audioNorm.agc += (target - audioNorm.agc) * (1.0f - expf(-dt / ((target > audioNorm.agc) ? 0.05f : 0.70f)));

  // 2) 快升慢降平滑（按 dt 归一化，22fps 蓝牙与 43fps 本地表现一致）
  const float aRise = 1.0f - expf(-dt / 0.016f);
  const float aFall = 1.0f - expf(-dt / 0.120f);
  float inGain = (float)inputLevel / 128.0f;      // 三通道共用的手动灵敏度
  if (inGain < 0.10f) inGain = 0.10f; else if (inGain > 2.0f) inGain = 2.0f;
  float sum = 0.0f, lowSum = 0.0f;
  for (int i=0;i<NUM_GEQ_CHANNELS;i++) {
    float v = lin[i] * audioNorm.agc * inGain;
    if (v < 0.0f) v = 0.0f; else if (v > 1023.0f) v = 1023.0f;
    audioNorm.smth[i] += (v - audioNorm.smth[i]) * ((v > audioNorm.smth[i]) ? aRise : aFall);
    float s = audioNorm.smth[i];
    float out = 0.0f;
    if (s > 6.0f) {                               // 软噪声门
      out = sqrtf(s / AUDIO_NORM_TARGET) * (200.0f + 4.0f * (float)i);
      if (out > 255.0f) out = 255.0f;
    }
    fftResult[i] = (uint8_t)out;
    sum += out;
    if (i < 4) lowSum += out;                     // 前 4 段 = 低频
  }

  // 3) 绝对音量等级：优先用远程包携带的原始响度；老版本 App 未发送时回退到频谱均值
  if (!audioLoudnessValid) {
    float fb = sum * (1.9f / (float)NUM_GEQ_CHANNELS);
    audioLoudness = (uint8_t)(fb > 255.0f ? 255.0f : fb);
  }

  // 4) 统一音量：16 段均值抬升，供音量型灯效使用
  float volTarget = sum * (1.9f / (float)NUM_GEQ_CHANNELS);
  if (volTarget > 255.0f) volTarget = 255.0f;
  audioNorm.volSmth += (volTarget - audioNorm.volSmth) * (1.0f - expf(-dt / ((volTarget > audioNorm.volSmth) ? 0.045f : 0.22f)));
  audioNormVol = audioNorm.volSmth;
  multAgc      = 1.0f;

  // 5) 统一节拍检测：低频能量相对包络的突变 + 冷却时间
  float low = lowSum * 0.25f;
  audioNorm.lowEnv += (low - audioNorm.lowEnv) * (1.0f - expf(-dt / 0.35f));
  autoResetPeak();
  if (!samplePeak && low > 60.0f && (low - audioNorm.lowEnv) > 18.0f && (now - audioNorm.lastPeakMs) > 200u) {
    samplePeak = true;
    timeOfPeak = now;
    audioNorm.lastPeakMs = now;
  }
}

// 远程音频看门狗：超过 1.5s 没有新数据时把频谱与音量平滑归零。
// 停止手机发送后，最后一帧不再冻结驱动灯效（原地闪烁会被误认为"音频还在工作"）。
// 恢复发送后 audioNormUpdate() 会立即接管，无需额外复位。
static void audioNormIdle() {
  if (audioNorm.lastFeedMs == 0) return;          // 从未收到远程数据
  uint32_t now = millis();
  if (now - audioNorm.lastFeedMs < 1500u) return; // 仍在正常接收
  float dt = (audioNorm.lastIdleMs == 0) ? 0.02f : (float)(now - audioNorm.lastIdleMs) * 0.001f;
  audioNorm.lastIdleMs = now;
  if (dt <= 0.0f) return;
  if (dt > 0.2f) dt = 0.2f;
  const float k = 1.0f - expf(-dt / 0.25f);       // 250ms 衰减时间常数
  for (int i=0;i<NUM_GEQ_CHANNELS;i++) {
    audioNorm.smth[i] -= audioNorm.smth[i] * k;
    if (audioNorm.smth[i] < 1.0f) audioNorm.smth[i] = 0.0f;
    float o = (float)fftResult[i] * (1.0f - k);
    if (o < 2.0f) o = 0.0f;
    fftResult[i] = (uint8_t)o;
  }
  audioNorm.volSmth -= audioNorm.volSmth * k;
  if (audioNorm.volSmth < 1.0f) audioNorm.volSmth = 0.0f;
  audioNormVol = audioNorm.volSmth;
  // 绝对音量等级同步衰减；归零后重新进入"未标定"状态，恢复发送时重新判定来源
  audioLoudness = (uint8_t)((float)audioLoudness * (1.0f - k));
  if (audioLoudness < 2u) { audioLoudness = 0; audioLoudnessValid = false; }
  samplePeak = false;
}
////////////////////
// Peak detection //
////////////////////

// peak detection is called from FFT task when vReal[] contains valid FFT results
static void detectSamplePeak(void) {
  bool havePeak = false;
  // softhack007: this code continuously triggers while amplitude in the selected bin is above a certain threshold. So it does not detect peaks - it detects high activity in a frequency bin.
  // Poor man's beat detection by seeing if sample > Average + some value.
  // This goes through ALL of the 255 bins - but ignores stupid settings
  // Then we got a peak, else we don't. The peak has to time out on its own in order to support UDP sound sync.
  if ((sampleAvg > 1) && (maxVol > 0) && (binNum > 4) && (valFFT != nullptr) && (valFFT[binNum] > maxVol) && ((millis() - timeOfPeak) > 100)) {
    havePeak = true;
  }

  if (havePeak) {
    samplePeak    = true;
    timeOfPeak    = millis();
    udpSamplePeak = true;
  }
}

#endif

static void autoResetPeak(void) {
  uint16_t peakDelay = max(uint16_t(50), strip.getFrameTime());
  if (millis() - timeOfPeak > peakDelay) {          // Auto-reset of samplePeak after at least one complete frame has passed.
    samplePeak = false;
    if (audioSyncEnabled == 0) udpSamplePeak = false;  // this is normally reset by transmitAudioData
  }
}


//////////////////////////////
// BLE sound sync (C01/G01) //
//////////////////////////////
#if defined(AR_BLE_SYNC_SUPPORTED)

// The phone sends the same 44-byte "v2" analysis packet that UDP sound sync uses.
// GATT writes arrive in the BT task, so only a copy is taken there; decoding happens
// in the usermod loop, where all audio state is owned.
#define BLE_AUDIO_SERVICE_UUID  "6b1d0001-3c2a-4f5e-9d8b-0a1b2c3d4e5f"
#define BLE_AUDIO_RX_UUID       "6b1d0002-3c2a-4f5e-9d8b-0a1b2c3d4e5f"
#define BLE_AUDIO_PACKET_SIZE   44

static portMUX_TYPE bleAudioMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t      bleAudioPacket[BLE_AUDIO_PACKET_SIZE];
static volatile bool     bleAudioPacketReady = false;
static volatile bool     bleAudioClientConnected = false;
static volatile uint32_t bleAudioLastPacketMs = 0;

void bleAudioOnConnect(NimBLEServer* server, NimBLEConnInfo& connInfo) {
  bleAudioClientConnected = true;
  server->updateConnParams(connInfo.getConnHandle(), 12, 24, 0, 180);
}
void bleAudioOnDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {
  bleAudioClientConnected = false;
  // Advertising restart is deferred to loop() by lumi_ble_shared
  // (owner-masked): never startAdvertising() in this callback, and
  // never re-open provisioning advertising after it has closed.
}

class BleAudioRxCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& connInfo) override {
    const NimBLEAttValue value = characteristic->getValue();
    const size_t len = value.size();
    if (len != BLE_AUDIO_PACKET_SIZE) return;   // drop anything that is not a complete v2 packet
    const uint8_t* data = value.data();
    if (data == nullptr) return;
    // Only a valid v2 packet may refresh BLE-active state; garbage
    // must not keep the local microphone pre-empted.
    if (memcmp(data, "00002\0", 6) != 0) return;
    portENTER_CRITICAL(&bleAudioMux);
    memcpy(bleAudioPacket, data, BLE_AUDIO_PACKET_SIZE);
    bleAudioPacketReady = true;
    bleAudioLastPacketMs = millis();
    portEXIT_CRITICAL(&bleAudioMux);
  }
};

#endif


////////////////////
// usermod class  //
////////////////////

//class name. Use something descriptive and leave the ": public Usermod" part :)
class AudioReactive : public Usermod {

  private:
#ifdef ARDUINO_ARCH_ESP32

    static constexpr uint8_t SR_DMTYPE_NETWORK_ONLY = 254;

    #ifndef AUDIOPIN
    int8_t audioPin = -1;
    #else
    int8_t audioPin = AUDIOPIN;
    #endif
    #ifndef SR_DMTYPE // I2S mic type
    uint8_t dmType = 1; // 0=none/disabled/analog; 1=generic I2S
    #define SR_DMTYPE 1 // default type = I2S
    #else
    uint8_t dmType = SR_DMTYPE;
    #endif
    #ifndef I2S_SDPIN // aka DOUT
    int8_t i2ssdPin = 32;
    #else
    int8_t i2ssdPin = I2S_SDPIN;
    #endif
    #ifndef I2S_WSPIN // aka LRCL
    int8_t i2swsPin = 15;
    #else
    int8_t i2swsPin = I2S_WSPIN;
    #endif
    #ifndef I2S_CKPIN // aka BCLK
    int8_t i2sckPin = 14; /*PDM: set to I2S_PIN_NO_CHANGE*/
    #else
    int8_t i2sckPin = I2S_CKPIN;
    #endif
    #ifndef MCLK_PIN
    int8_t mclkPin = I2S_PIN_NO_CHANGE;  /* ESP32: only -1, 0, 1, 3 allowed*/
    #else
    int8_t mclkPin = MCLK_PIN;
    #endif
#endif

    // new "V2" audiosync struct - 44 Bytes
    struct __attribute__ ((packed)) audioSyncPacket {  // "packed" ensures that there are no additional gaps
      char    header[6];      //  06 Bytes  offset 0
      uint8_t reserved1[2];   //  02 Bytes, offset 6  - gap required by the compiler - not used yet 
      float   sampleRaw;      //  04 Bytes  offset 8  - either "sampleRaw" or "rawSampleAgc" depending on soundAgc setting
      float   sampleSmth;     //  04 Bytes  offset 12 - either "sampleAvg" or "sampleAgc" depending on soundAgc setting
      uint8_t samplePeak;     //  01 Bytes  offset 16 - 0 no peak; >=1 peak detected. In future, this will also provide peak Magnitude
      uint8_t reserved2;      //  01 Bytes  offset 17 - for future extensions - not used yet
      uint8_t fftResult[16];  //  16 Bytes  offset 18
      uint16_t reserved3;     //  02 Bytes, offset 34 - gap required by the compiler - not used yet
      float  FFT_Magnitude;   //  04 Bytes  offset 36
      float  FFT_MajorPeak;   //  04 Bytes  offset 40
    };

    // old "V1" audiosync struct - 83 Bytes payload, 88 bytes total (with padding added by compiler) - for backwards compatibility
    struct audioSyncPacket_v1 {
      char header[6];         //  06 Bytes
      uint8_t myVals[32];     //  32 Bytes
      int sampleAgc;          //  04 Bytes
      int sampleRaw;          //  04 Bytes
      float sampleAvg;        //  04 Bytes
      bool samplePeak;        //  01 Bytes
      uint8_t fftResult[16];  //  16 Bytes
      double FFT_Magnitude;   //  08 Bytes
      double FFT_MajorPeak;   //  08 Bytes
    };

    #define UDPSOUND_MAX_PACKET 88 // max packet size for audiosync

    // set your config variables to their boot default value (this can also be done in readFromConfig() or a constructor if you prefer)
    #ifdef UM_AUDIOREACTIVE_ENABLE
    bool     enabled = true;
    #else
    bool     enabled = false;
    #endif

    bool     initDone = false;
    bool     addPalettes = false;
    int8_t   palettes = 0;

    // variables  for UDP sound sync
    WiFiUDP fftUdp;               // UDP object for sound sync (from WiFi UDP, not Async UDP!) 
    unsigned long lastTime = 0;   // last time of running UDP Microphone Sync
    const uint16_t delayMs = 10;  // I don't want to sample too often and overload WLED
    uint16_t audioSyncPort= 11988;// default port for UDP sound sync

    bool updateIsRunning = false; // true during OTA.
#ifdef ARDUINO_ARCH_ESP32
    // AI: below section was generated by an AI
    bool micActive = false;              // ADC/I2S + FFT task + buffers currently allocated
    unsigned long lastMicStartAttempt = 0;
    enum class MicState : uint8_t { STOPPED, RUNNING, STOPPING, STOP_FAILED };
    MicState micState = MicState::STOPPED;
    SemaphoreHandle_t micMutex = nullptr; // created once in setup(); serialises loop vs async_tcp (OTA)
    // Cross-task flags are events only: async_tcp sets them, loop()
    // consumes them. Lifecycle counters below are touched by loop()
    // alone (volatile would not make read-modify-write atomic anyway).
    volatile bool pendingMicReconfigure = false; // set on async_tcp (config), executed in loop
    volatile bool pendingMicFailureReset = false; // sync.mode value changed; loop resets the counter
    uint8_t micStartFailures = 0; // loop-only; stop retrying after 3, until source/config changes
    uint8_t micHealthRestarts = 0; // loop-only; runtime-failure restarts, NOT reset by start success
    unsigned long micUnhealthySinceMs = 0; // first unhealthy observation (persistence gate)
    uint32_t lastMicStartBlockingMs = 0;   // measured synchronous start cost (delays not yet split)
    unsigned long lastMicStopRetryMs = 0;  // STOP_FAILED release retry backoff
    uint32_t micStopHeapBefore = 0;
    // AI: end
#endif

#ifdef AR_BLE_SYNC_SUPPORTED
    bool          bleStarted = false;
    unsigned long last_BLETime = 0;   // time of the last decoded BLE packet
#endif

#ifdef ARDUINO_ARCH_ESP32
    // used for AGC
    int      last_soundAgc = -1;   // used to detect AGC mode change (for resetting AGC internal error buffers)
    double   control_integrated = 0.0;   // persistent across calls to agcAvg(); "integrator control" = accumulated error


    // variables used by getSample() and agcAvg()
    int16_t  micIn = 0;           // Current sample starts with negative values and large values, which is why it's 16 bit signed
    double   sampleMax = 0.0;     // Max sample over a few seconds. Needed for AGC controller.
    double   micLev = 0.0;        // Used to convert returned value to have '0' as minimum. A leveller
    float    expAdjF = 0.0f;      // Used for exponential filter.
    float    sampleReal = 0.0f;	  // "sampleRaw" as float, to provide bits that are lost otherwise (before amplification by sampleGain or inputLevel). Needed for AGC.
    int16_t  sampleRaw = 0;       // Current sample. Must only be updated ONCE!!! (amplified mic value by sampleGain and inputLevel)
    int16_t  rawSampleAgc = 0;    // not smoothed AGC sample
#endif

    // variables used in effects
    float   volumeSmth = 0.0f;    // either sampleAvg or sampleAgc depending on soundAgc; smoothed sample
    int16_t  volumeRaw = 0;       // either sampleRaw or rawSampleAgc depending on soundAgc
    float my_magnitude =0.0f;     // FFT_Magnitude, scaled by multAgc

    // used to feed "Info" Page
    unsigned long last_UDPTime = 0;    // time of last valid UDP sound sync datapacket
    int receivedFormat = 0;            // last received UDP sound sync format - 0=none, 1=v1 (0.13.x), 2=v2 (0.14.x)
    float maxSample5sec = 0.0f;        // max sample (after AGC) in last 5 seconds 
    unsigned long sampleMaxTimer = 0;  // last time maxSample5sec was reset
    #define CYCLE_SAMPLEMAX 3500       // time window for merasuring

    // strings to reduce flash memory usage (used more than twice)
    static const char _name[];
    static const char _enabled[];
    static const char _config[];
    static const char _dynamics[];
    static const char _frequency[];
    static const char _inputLvl[];
#if defined(AR_ANALOG_MIC_SUPPORTED)  // analog mic: legacy ADC-over-I2S on IDF v4, ADC continuous driver on IDF v5/v6
    static const char _analogmic[];
#endif
    static const char _digitalmic[];
    static const char _addPalettes[];
    static const char _palName0[];
    static const char _palName1[];
    static const char _palName2[];
    static const char UDP_SYNC_HEADER[];
    static const char UDP_SYNC_HEADER_v1[];

    // private methods
    void removeAudioPalettes(void);
    void createAudioPalettes(void);
    CRGB getCRGBForBand(int x, int pal);
    void fillAudioPalettes(void);

    ////////////////////
    // Debug support  //
    ////////////////////
    void logAudio()
    {
      if (disableSoundProcessing && (!udpSyncConnected || ((audioSyncEnabled & 0x02) == 0))) return;   // no audio availeable
    #ifdef MIC_LOGGER
      // Debugging functions for audio input and sound processing. Comment out the values you want to see
      PLOT_PRINT("micReal:");     PLOT_PRINT(micDataReal); PLOT_PRINT("\t");
      PLOT_PRINT("volumeSmth:");  PLOT_PRINT(volumeSmth);  PLOT_PRINT("\t");
      //PLOT_PRINT("volumeRaw:");   PLOT_PRINT(volumeRaw);   PLOT_PRINT("\t");
      PLOT_PRINT("DC_Level:");    PLOT_PRINT(micLev);      PLOT_PRINT("\t");
      //PLOT_PRINT("sampleAgc:");   PLOT_PRINT(sampleAgc);   PLOT_PRINT("\t");
      //PLOT_PRINT("sampleAvg:");   PLOT_PRINT(sampleAvg);   PLOT_PRINT("\t");
      //PLOT_PRINT("sampleReal:");  PLOT_PRINT(sampleReal);  PLOT_PRINT("\t");
    #ifdef ARDUINO_ARCH_ESP32
      //PLOT_PRINT("micIn:");       PLOT_PRINT(micIn);       PLOT_PRINT("\t");
      //PLOT_PRINT("sample:");      PLOT_PRINT(sample);      PLOT_PRINT("\t");
      //PLOT_PRINT("sampleMax:");   PLOT_PRINT(sampleMax);   PLOT_PRINT("\t");
      //PLOT_PRINT("samplePeak:");  PLOT_PRINT((samplePeak!=0) ? 128:0);   PLOT_PRINT("\t");
      //PLOT_PRINT("multAgc:");     PLOT_PRINT(multAgc, 4);  PLOT_PRINT("\t");
    #endif
      PLOT_PRINTLN();
    #endif

    #ifdef FFT_SAMPLING_LOG
      #if 0
        for(int i=0; i<NUM_GEQ_CHANNELS; i++) {
          PLOT_PRINT(fftResult[i]);
          PLOT_PRINT("\t");
        }
        PLOT_PRINTLN();
      #endif

      // OPTIONS are in the following format: Description \n Option
      //
      // Set true if wanting to see all the bands in their own vertical space on the Serial Plotter, false if wanting to see values in Serial Monitor
      const bool mapValuesToPlotterSpace = false;
      // Set true to apply an auto-gain like setting to to the data (this hasn't been tested recently)
      const bool scaleValuesFromCurrentMaxVal = false;
      // prints the max value seen in the current data
      const bool printMaxVal = false;
      // prints the min value seen in the current data
      const bool printMinVal = false;
      // if !scaleValuesFromCurrentMaxVal, we scale values from [0..defaultScalingFromHighValue] to [0..scalingToHighValue], lower this if you want to see smaller values easier
      const int defaultScalingFromHighValue = 256;
      // Print values to terminal in range of [0..scalingToHighValue] if !mapValuesToPlotterSpace, or [(i)*scalingToHighValue..(i+1)*scalingToHighValue] if mapValuesToPlotterSpace
      const int scalingToHighValue = 256;
      // set higher if using scaleValuesFromCurrentMaxVal and you want a small value that's also the current maxVal to look small on the plotter (can't be 0 to avoid divide by zero error)
      const int minimumMaxVal = 1;

      int maxVal = minimumMaxVal;
      int minVal = 0;
      for(int i = 0; i < NUM_GEQ_CHANNELS; i++) {
        if(fftResult[i] > maxVal) maxVal = fftResult[i];
        if(fftResult[i] < minVal) minVal = fftResult[i];
      }
      for(int i = 0; i < NUM_GEQ_CHANNELS; i++) {
        PLOT_PRINT(i); PLOT_PRINT(":");
        PLOT_PRINTF("%04ld ", map(fftResult[i], 0, (scaleValuesFromCurrentMaxVal ? maxVal : defaultScalingFromHighValue), (mapValuesToPlotterSpace*i*scalingToHighValue)+0, (mapValuesToPlotterSpace*i*scalingToHighValue)+scalingToHighValue-1));
      }
      if(printMaxVal) {
        PLOT_PRINTF("maxVal:%04d ", maxVal + (mapValuesToPlotterSpace ? 16*256 : 0));
      }
      if(printMinVal) {
        PLOT_PRINTF("%04d:minVal ", minVal);  // printed with value first, then label, so negative values can be seen in Serial Monitor but don't throw off y axis in Serial Plotter
      }
      if(mapValuesToPlotterSpace)
        PLOT_PRINTF("max:%04d ", (printMaxVal ? 17 : 16)*256); // print line above the maximum value we expect to see on the plotter to avoid autoscaling y axis
      else {
        PLOT_PRINTF("max:%04d ", 256);
      }
      PLOT_PRINTLN();
    #endif // FFT_SAMPLING_LOG
    } // logAudio()


#ifdef ARDUINO_ARCH_ESP32
    //////////////////////
    // Audio Processing //
    //////////////////////

    /*
    * A "PI controller" multiplier to automatically adjust sound sensitivity.
    * 
    * A few tricks are implemented so that sampleAgc does't only utilize 0% and 100%:
    * 0. don't amplify anything below squelch (but keep previous gain)
    * 1. gain input = maximum signal observed in the last 5-10 seconds
    * 2. we use two setpoints, one at ~60%, and one at ~80% of the maximum signal
    * 3. the amplification depends on signal level:
    *    a) normal zone - very slow adjustment
    *    b) emergency zone (<10% or >90%) - very fast adjustment
    */
    void agcAvg(unsigned long the_time)
    {
      const int AGC_preset = (soundAgc > 0)? (soundAgc-1): 0; // make sure the _compiler_ knows this value will not change while we are inside the function

      float lastMultAgc = multAgc;      // last multiplier used
      float multAgcTemp = multAgc;      // new multiplier
      float tmpAgc = sampleReal * multAgc;        // what-if amplified signal

      float control_error;                        // "control error" input for PI control

      if (last_soundAgc != soundAgc)
        control_integrated = 0.0;                // new preset - reset integrator

      // For PI controller, we need to have a constant "frequency"
      // so let's make sure that the control loop is not running at insane speed
      static unsigned long last_time = 0;
      unsigned long time_now = millis();
      if ((the_time > 0) && (the_time < time_now)) time_now = the_time;  // allow caller to override my clock

      if (time_now - last_time > 2)  {
        last_time = time_now;

        if((fabsf(sampleReal) < 2.0f) || (sampleMax < 1.0)) {
          // MIC signal is "squelched" - deliver silence
          tmpAgc = 0;
          // we need to "spin down" the intgrated error buffer
          if (fabs(control_integrated) < 0.01)  control_integrated  = 0.0;
          else                                  control_integrated *= 0.91;
        } else {
          // compute new setpoint
          if (tmpAgc <= agcTarget0Up[AGC_preset])
            multAgcTemp = agcTarget0[AGC_preset] / sampleMax;   // Make the multiplier so that sampleMax * multiplier = first setpoint
          else
            multAgcTemp = agcTarget1[AGC_preset] / sampleMax;   // Make the multiplier so that sampleMax * multiplier = second setpoint
        }
        // limit amplification
        if (multAgcTemp > 32.0f)      multAgcTemp = 32.0f;
        if (multAgcTemp < 1.0f/64.0f) multAgcTemp = 1.0f/64.0f;

        // compute error terms
        control_error = multAgcTemp - lastMultAgc;
        
        if (((multAgcTemp > 0.085f) && (multAgcTemp < 6.5f))    //integrator anti-windup by clamping
            && (multAgc*sampleMax < agcZoneStop[AGC_preset]))   //integrator ceiling (>140% of max)
          control_integrated += control_error * 0.002 * 0.25;   // 2ms = integration time; 0.25 for damping
        else
          control_integrated *= 0.9;                            // spin down that beasty integrator

        // apply PI Control 
        tmpAgc = sampleReal * lastMultAgc;                      // check "zone" of the signal using previous gain
        if ((tmpAgc > agcZoneHigh[AGC_preset]) || (tmpAgc < soundSquelch + agcZoneLow[AGC_preset])) {  // upper/lower energy zone
          multAgcTemp = lastMultAgc + agcFollowFast[AGC_preset] * agcControlKp[AGC_preset] * control_error;
          multAgcTemp += agcFollowFast[AGC_preset] * agcControlKi[AGC_preset] * control_integrated;
        } else {                                                                         // "normal zone"
          multAgcTemp = lastMultAgc + agcFollowSlow[AGC_preset] * agcControlKp[AGC_preset] * control_error;
          multAgcTemp += agcFollowSlow[AGC_preset] * agcControlKi[AGC_preset] * control_integrated;
        }

        // limit amplification again - PI controller sometimes "overshoots"
        //multAgcTemp = constrain(multAgcTemp, 0.015625f, 32.0f); // 1/64 < multAgcTemp < 32
        if (multAgcTemp > 32.0f)      multAgcTemp = 32.0f;
        if (multAgcTemp < 1.0f/64.0f) multAgcTemp = 1.0f/64.0f;
      }

      // NOW finally amplify the signal
      tmpAgc = sampleReal * multAgcTemp;                  // apply gain to signal
      if (fabsf(sampleReal) < 2.0f) tmpAgc = 0.0f;        // apply squelch threshold
      //tmpAgc = constrain(tmpAgc, 0, 255);
      if (tmpAgc > 255) tmpAgc = 255.0f;                  // limit to 8bit
      if (tmpAgc < 1)   tmpAgc = 0.0f;                    // just to be sure

      // update global vars ONCE - multAgc, sampleAGC, rawSampleAgc
      multAgc = multAgcTemp;
      rawSampleAgc = 0.8f * tmpAgc + 0.2f * (float)rawSampleAgc;
      // update smoothed AGC sample
      if (fabsf(tmpAgc) < 1.0f) 
        sampleAgc =  0.5f * tmpAgc + 0.5f * sampleAgc;    // fast path to zero
      else
        sampleAgc += agcSampleSmooth[AGC_preset] * (tmpAgc - sampleAgc); // smooth path

      sampleAgc = fabsf(sampleAgc);                                      // // make sure we have a positive value
      last_soundAgc = soundAgc;
    } // agcAvg()

    // post-processing and filtering of MIC sample (micDataReal) from FFTcode()
    void getSample()
    {
      float    sampleAdj;           // Gain adjusted sample value
      float    tmpSample;           // An interim sample variable used for calculations.
      const float weighting = 0.2f; // Exponential filter weighting. Will be adjustable in a future release.
      const int   AGC_preset = (soundAgc > 0)? (soundAgc-1): 0; // make sure the _compiler_ knows this value will not change while we are inside the function

      #ifdef WLED_DISABLE_SOUND
        #error "WLED_DISABLE_SOUND is not supported in regular builds. Please comment out this line in case you know exactly what you're doing"
        micIn = perlin8(millis(), millis());          // Simulated analog read
        micDataReal = micIn;
      #else
        #ifdef ARDUINO_ARCH_ESP32
        micIn = int(micDataReal);      // micDataSm = ((micData * 3) + micData)/4;
        #else
        // this is the minimal code for reading analog mic input on 8266.
        // warning!! Absolutely experimental code. Audio on 8266 is still not working. Expects a million follow-on problems. 
        static unsigned long lastAnalogTime = 0;
        static float lastAnalogValue = 0.0f;
        if (millis() - lastAnalogTime > 20) {
            micDataReal = analogRead(A0); // read one sample with 10bit resolution. This is a dirty hack, supporting volumereactive effects only.
            lastAnalogTime = millis();
            lastAnalogValue = micDataReal;
            yield();
        } else micDataReal = lastAnalogValue;
        micIn = int(micDataReal);
        #endif
      #endif

      micLev += (micDataReal-micLev) / 12288.0f;
      if(micIn < micLev) micLev = ((micLev * 31.0f) + micDataReal) / 32.0f; // align MicLev to lowest input signal

      micIn -= micLev;                                  // Let's center it to 0 now
      // Using an exponential filter to smooth out the signal. We'll add controls for this in a future release.
      float micInNoDC = fabsf(micDataReal - micLev);
      expAdjF = (weighting * micInNoDC + (1.0f-weighting) * expAdjF);
      expAdjF = fabsf(expAdjF);                         // Now (!) take the absolute value

      expAdjF = (expAdjF <= soundSquelch) ? 0: expAdjF; // simple noise gate
      if ((soundSquelch == 0) && (expAdjF < 0.25f)) expAdjF = 0; // do something meaningfull when "squelch = 0"

      tmpSample = expAdjF;
      micIn = abs(micIn);                               // And get the absolute value of each sample

      sampleAdj = tmpSample * sampleGain / 40.0f * inputLevel/128.0f + tmpSample / 16.0f; // Adjust the gain. with inputLevel adjustment
      sampleReal = tmpSample;

      sampleAdj = fmax(fmin(sampleAdj, 255), 0);        // Question: why are we limiting the value to 8 bits ???
      sampleRaw = (int16_t)sampleAdj;                   // ONLY update sample ONCE!!!!

      // keep "peak" sample, but decay value if current sample is below peak
      if ((sampleMax < sampleReal) && (sampleReal > 0.5f)) {
        sampleMax = sampleMax + 0.5f * (sampleReal - sampleMax);  // new peak - with some filtering
        // another simple way to detect samplePeak - cannot detect beats, but reacts on peak volume
        if (((binNum < 12) || ((maxVol < 1))) && (millis() - timeOfPeak > 80) && (sampleAvg > 1)) {
          samplePeak    = true;
          timeOfPeak    = millis();
          udpSamplePeak = true;
        }
      } else {
        if ((multAgc*sampleMax > agcZoneStop[AGC_preset]) && (soundAgc > 0))
          sampleMax += 0.5f * (sampleReal - sampleMax);        // over AGC Zone - get back quickly
        else
          sampleMax *= agcSampleDecay[AGC_preset];             // signal to zero --> 5-8sec
      }
      if (sampleMax < 0.5f) sampleMax = 0.0f;

      sampleAvg = ((sampleAvg * 15.0f) + sampleAdj) / 16.0f;   // Smooth it out over the last 16 samples.
      sampleAvg = fabsf(sampleAvg);                            // make sure we have a positive value
    } // getSample()

#endif

    /* Limits the dynamics of volumeSmth (= sampleAvg or sampleAgc). 
     * does not affect FFTResult[] or volumeRaw ( = sample or rawSampleAgc) 
    */
    // effects: Gravimeter, Gravcenter, Gravcentric, Noisefire, Plasmoid, Freqpixels, Freqwave, Gravfreq, (2D Swirl, 2D Waverly)
    void limitSampleDynamics(void) {
      const float bigChange = 196;                  // just a representative number - a large, expected sample value
      static unsigned long last_time = 0;
      static float last_volumeSmth = 0.0f;

      if (limiterOn == false) return;

      long delta_time = millis() - last_time;
      delta_time = constrain(delta_time , 1, 1000); // below 1ms -> 1ms; above 1sec -> sily lil hick-up
      float deltaSample = volumeSmth - last_volumeSmth;

      if (attackTime > 0) {                         // user has defined attack time > 0
        float maxAttack =   bigChange * float(delta_time) / float(attackTime);
        if (deltaSample > maxAttack) deltaSample = maxAttack;
      }
      if (decayTime > 0) {                          // user has defined decay time > 0
        float maxDecay  = - bigChange * float(delta_time) / float(decayTime);
        if (deltaSample < maxDecay) deltaSample = maxDecay;
      }

      volumeSmth = last_volumeSmth + deltaSample; 

      last_volumeSmth = volumeSmth;
      last_time = millis();
    }


    //////////////////////
    // UDP Sound Sync   //
    //////////////////////

    // try to establish UDP sound sync connection
    void connectUDPSoundSync(void) {
      // This function tries to establish a UDP sync connection if needed
      // necessary as we also want to transmit in "AP Mode", but the standard "connected()" callback only reacts on STA connection
      static unsigned long last_connection_attempt = 0;

      if ((audioSyncPort <= 0) || ((audioSyncEnabled & 0x03) == 0)) return;  // Sound Sync not enabled
      if (udpSyncConnected) return;                                          // already connected
      if (!(apActive || interfacesInited)) return;                           // neither AP nor other connections availeable
      if (millis() - last_connection_attempt < 15000) return;                // only try once in 15 seconds
      if (updateIsRunning) return; 

      // if we arrive here, we need a UDP connection but don't have one
      last_connection_attempt = millis();
      connected(); // try to start UDP
    }

#ifdef ARDUINO_ARCH_ESP32
    void transmitAudioData()
    {
      if (!udpSyncConnected) return;
      // Never broadcast empty packets: a sender without a working mic would
      // overwrite real audio on receivers in sync (S3 went silent this way).
      if (!audioSource || !audioSource->isInitialized() || disableSoundProcessing) return;
      //DEBUGSR_PRINTLN("Transmitting UDP Mic Packet");

      audioSyncPacket transmitData;
      memset(reinterpret_cast<void *>(&transmitData), 0, sizeof(transmitData)); // make sure that the packet - including "invisible" padding bytes added by the compiler - is fully initialized

      strncpy_P(transmitData.header, PSTR(UDP_SYNC_HEADER), 6);
      // transmit samples that were not modified by limitSampleDynamics()
      transmitData.sampleRaw   = (soundAgc) ? rawSampleAgc: sampleRaw;
      transmitData.sampleSmth  = (soundAgc) ? sampleAgc   : sampleAvg;
      transmitData.samplePeak  = udpSamplePeak ? 1:0;
      udpSamplePeak            = false;           // Reset udpSamplePeak after we've transmitted it

      for (int i = 0; i < NUM_GEQ_CHANNELS; i++) {
        transmitData.fftResult[i] = (uint8_t)constrain(fftResult[i], 0, 254);
      }

      transmitData.FFT_Magnitude = my_magnitude;
      transmitData.FFT_MajorPeak = FFT_MajorPeak;

      if (fftUdp.beginMulticastPacket() != 0) { // beginMulticastPacket returns 0 in case of error
        fftUdp.write(reinterpret_cast<uint8_t *>(&transmitData), sizeof(transmitData));
        fftUdp.endPacket();
      }
      return;
    } // transmitAudioData()

#endif

    static bool isValidUdpSyncVersion(const char *header) {
      return strncmp_P(header, UDP_SYNC_HEADER, 6) == 0;
    }
    static bool isValidUdpSyncVersion_v1(const char *header) {
      return strncmp_P(header, UDP_SYNC_HEADER_v1, 6) == 0;
    }

    void decodeAudioData(int packetSize, uint8_t *fftBuff) {
      audioSyncPacket receivedPacket;
      memset(&receivedPacket, 0, sizeof(receivedPacket));                                  // start clean
      memcpy(&receivedPacket, fftBuff, min((unsigned)packetSize, (unsigned)sizeof(receivedPacket))); // don't violate alignment - thanks @willmmiles#

      // reserved1[0]（offset 6）= App 侧 AGC 之前的原始响度 0~255（-60~0 dBFS 线性映射）。
      // 只有新版本 App 会填该字节；保持未标定状态时由 audioNormUpdate() 回退到频谱均值。
      uint8_t rawLoud = receivedPacket.reserved1[0];
      audioLoudness = rawLoud;
      if (rawLoud > 0) audioLoudnessValid = true;

      // 远程包只当作线性幅度输入：反 sqrt 还原后交给统一归一化层，
      // 与本地麦克风走完全相同的 AGC / 平滑 / 缩放 / 节拍处理。
      float lin[NUM_GEQ_CHANNELS];
      for (int i = 0; i < NUM_GEQ_CHANNELS; i++) {
        float v = (float)receivedPacket.fftResult[i] * (1.0f/255.0f);
        lin[i] = v * v * AUDIO_NORM_REMOTE_SCALE;
      }
      audioNormUpdate(lin);
      volumeSmth = audioNormVol;
      volumeRaw  = audioNormVol;
#ifdef ARDUINO_ARCH_ESP32
      // 保持内部样本量与统一音量同步，避免其它模块读到陈旧值
      sampleRaw    = audioNormVol;
      sampleAvg    = audioNormVol;
      rawSampleAgc = audioNormVol;
      sampleAgc    = audioNormVol;
#endif
      //These values are only computed by ESP32
      my_magnitude  = fmaxf(receivedPacket.FFT_Magnitude, 0.0f);
      FFT_Magnitude = my_magnitude;
      FFT_MajorPeak = constrain(receivedPacket.FFT_MajorPeak, 1.0f, 11025.0f);  // restrict value to range expected by effects
    }

    void decodeAudioData_v1(int packetSize, uint8_t *fftBuff) {
      audioSyncPacket_v1 *receivedPacket = reinterpret_cast<audioSyncPacket_v1*>(fftBuff);
      // 与 v2 包一致：只在设备端统一归一化层出结果
      float lin[NUM_GEQ_CHANNELS];
      for (int i = 0; i < NUM_GEQ_CHANNELS; i++) {
        float v = (float)receivedPacket->fftResult[i] * (1.0f/255.0f);
        lin[i] = v * v * AUDIO_NORM_REMOTE_SCALE;
      }
      audioNormUpdate(lin);
      volumeSmth = audioNormVol;
      volumeRaw  = audioNormVol;
#ifdef ARDUINO_ARCH_ESP32
      sampleRaw    = audioNormVol;
      sampleAvg    = audioNormVol;
      rawSampleAgc = audioNormVol;
      sampleAgc    = audioNormVol;
#endif
      my_magnitude  = fmaxf(receivedPacket->FFT_Magnitude, 0.0);
      FFT_Magnitude = my_magnitude;
      FFT_MajorPeak = constrain(receivedPacket->FFT_MajorPeak, 1.0, 11025.0);  // restrict value to range expected by effects
    }

    bool receiveAudioData()   // check & process new data. return TRUE in case that new audio data was received. 
    {
      if (!udpSyncConnected) return false;
      bool haveFreshData = false;

      // AI: drain queued packets and keep only the latest. The sender
      // streams faster than a single-core C3 loop (357 px render + WS)
      // consumes one packet per 10 ms check, so the socket queue held
      // stale audio and the lamp lagged the S3 lamp it syncs with.
      size_t packetSize = 0;
      uint8_t latestBuff[UDPSOUND_MAX_PACKET+1] = { 0 };
      size_t latestSize = 0;
      for (int drained = 0; drained < 16; drained++) {
        size_t sz = fftUdp.parsePacket();
        if (sz == 0) break;
        if (sz > 5 && sz <= UDPSOUND_MAX_PACKET) {
          fftUdp.read(latestBuff, sz);
          latestSize = sz;
        } else {
          fftUdp.read(latestBuff, sz <= UDPSOUND_MAX_PACKET ? sz : UDPSOUND_MAX_PACKET);
        }
      }
      packetSize = latestSize;
#ifdef ARDUINO_ARCH_ESP32
      if ((packetSize > 0) && ((packetSize < 5) || (packetSize > UDPSOUND_MAX_PACKET)))
        #if ESP_IDF_VERSION_MAJOR < 5
        fftUdp.flush(); // discard invalid packets (too small or too big) - only works on esp32
        #else
        fftUdp.clear(); // function was renamed in newer frameworks
        #endif
#endif
      if ((packetSize > 5) && (packetSize <= UDPSOUND_MAX_PACKET)) {
        //DEBUGSR_PRINTLN("Received UDP Sync Packet");
        uint8_t *fftBuff = latestBuff; // already read while draining above

        // VERIFY THAT THIS IS A COMPATIBLE PACKET
        if (packetSize == sizeof(audioSyncPacket) && (isValidUdpSyncVersion((const char *)fftBuff))) {
          decodeAudioData(packetSize, fftBuff);
          //DEBUGSR_PRINTLN("Finished parsing UDP Sync Packet v2");
          haveFreshData = true;
          receivedFormat = 2;
        } else {
          if (packetSize == sizeof(audioSyncPacket_v1) && (isValidUdpSyncVersion_v1((const char *)fftBuff))) {
            decodeAudioData_v1(packetSize, fftBuff);
            //DEBUGSR_PRINTLN("Finished parsing UDP Sync Packet v1");
            haveFreshData = true;
            receivedFormat = 1;
          } else receivedFormat = 0; // unknown format
        }
      }
      return haveFreshData;
    }

#ifdef AR_BLE_SYNC_SUPPORTED

    // Starts the BLE GATT peripheral that receives phone analysis packets.
    // Device name is derived from the STA MAC so multiple lamps stay distinguishable.
    void startBleAudioSync() {
      if (bleStarted) return;
      bleStarted = true;   // guard against re-entry from loop()

      uint8_t mac[6] = { 0, 0, 0, 0, 0, 0 };
      WiFi.macAddress(mac);
      if ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) == 0) {
        uint64_t efuseMac = ESP.getEfuseMac();
        mac[4] = (uint8_t)(efuseMac >> 8);
        mac[5] = (uint8_t)(efuseMac);
      }
      char deviceName[16];
      snprintf_P(deviceName, sizeof(deviceName), PSTR("%s-%02X%02X"), WLED_PRODUCT_NAME, mac[4], mac[5]);

      lumiBle::state().audioConnect = &bleAudioOnConnect;
      lumiBle::state().audioDisconnect = &bleAudioOnDisconnect;
      NimBLEServer* server = lumiBle::ensureServer(deviceName);
      if (server == nullptr) { bleStarted = false; return; }
      NimBLEService* service = server->createService(BLE_AUDIO_SERVICE_UUID);
      NimBLECharacteristic* rxChar = service->createCharacteristic(
          BLE_AUDIO_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
      static BleAudioRxCallbacks rxCallbacks; // no leaked new
      rxChar->setCallbacks(&rxCallbacks);
      service->start();

      NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
      advertising->addServiceUUID(BLE_AUDIO_SERVICE_UUID);
      advertising->enableScanResponse(true);   // device name travels in the scan response
      lumiBle::setDesired(lumiBle::OWNER_AUDIO, true);
      DEBUGSR_PRINT(F("AR: BLE sound sync ready as "));
      DEBUGSR_PRINTLN(deviceName);
    }

    bool bleAudioReceiving() const {
      unsigned long last = bleAudioLastPacketMs;
      return (last != 0) && ((millis() - last) < 2000);
    }

    // Picks up a packet queued by the GATT callback and decodes it in loop context.
    bool receiveAudioDataBLE() {
      uint8_t packet[BLE_AUDIO_PACKET_SIZE];
      bool ready = false;
      portENTER_CRITICAL(&bleAudioMux);
      if (bleAudioPacketReady) {
        memcpy(packet, bleAudioPacket, BLE_AUDIO_PACKET_SIZE);
        bleAudioPacketReady = false;
        ready = true;
      }
      portEXIT_CRITICAL(&bleAudioMux);
      if (!ready) return false;
      if (!isValidUdpSyncVersion((const char *)packet)) return false;
      decodeAudioData(BLE_AUDIO_PACKET_SIZE, packet);
      receivedFormat = 2;
      return true;
    }

#endif



#ifdef ARDUINO_ARCH_ESP32
    // AI: below section was generated by an AI
    // Lazy microphone lifecycle. The selected source is the only thing
    // that decides whether local capture exists:
    //   sync.mode receive (WiFi/BLE passthrough) -> no ADC/I2S, no FFT
    //     task/stack, no FFT buffers;
    //   device microphone -> allocate and initialise on entry, release
    //     on exit. Switching is therefore a config/state transition,
    //     never a reboot, and boot in receive mode touches no mic HW.
    bool microphoneWanted() const {
      if (!enabled || updateIsRunning) return false;
      if (dmType == SR_DMTYPE_NETWORK_ONLY || dmType == 255) return false;
      if (audioSyncEnabled & 0x02) return false;  // WiFi/BLE receive
#ifdef AR_BLE_SYNC_SUPPORTED
      // A live BLE stream pre-empts the mic. Keep it released for a
      // short hold-off after the last packet so a brief sender gap
      // does not thrash ADC/I2S + task creation.
      unsigned long last = bleAudioLastPacketMs;
      if (last != 0 && (millis() - last) < 5000) return false;
#endif
      return true;
    }

    // Failed-start rollback must obey the same ownership rule as the
    // normal stop path: only delete the source / free FFT buffers after
    // deinitialize() confirms the driver is released. On failure keep
    // the object and buffers and let stopMicrophoneStep() retry from
    // STOP_FAILED (reconcile finishes the release before any restart).
    // Sole delete site for audioSource, enforcing the owner-destruction
    // invariant in code rather than by convention: the object (and with
    // it the ADC session token / I2S handle / GPIO ownership) is only
    // destroyed after deinitialize() confirms the driver is released.
    // On failure the owner stays alive in STOP_FAILED for retry; no
    // other path may delete audioSource, or a residual ADC session
    // would lose its token and begin() could never reclaim it.
    bool destroyAudioSourceAfterRelease(uint32_t timeoutMs = 100) {
      if (!audioSource) return true;
      if (!audioSource->deinitialize(timeoutMs)) {
        micState = MicState::STOP_FAILED;
        lastMicStopRetryMs = millis();
        return false;
      }
      delete audioSource;
      audioSource = nullptr;
      return true;
    }

    void releaseAfterFailedStart() {
      disableSoundProcessing = true;
      micActive = false;
      if (!destroyAudioSourceAfterRelease()) {
        lumiLogf("[LumiAudio] lazy mic start rollback: driver release failed, keeping ownership for retry\n");
        return;
      }
      freeFFTBuffers();
      micState = MicState::STOPPED;
    }

    bool startMicrophone() {
      if (micState == MicState::RUNNING) return true;
      if (micState != MicState::STOPPED) return false; // stopping/failed: finish release first
      if (micStartFailures >= 3) return false; // give up until source/config change resets this
      unsigned long now = millis();
      if (lastMicStartAttempt != 0 && (now - lastMicStartAttempt) < 2000) return false;
      lastMicStartAttempt = now;
      const unsigned long startBlockingTs = now; // start is still synchronous (~350 ms of delays)
      const uint32_t heapBefore = ESP.getFreeHeap();
      const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
      if (heapBefore < 36 * 1024 || largest < 14 * 1024) {
        micStartFailures++;
        lumiLogf("[LumiAudio] lazy mic start refused: low heap free=%u largest=%u\n", heapBefore, (unsigned)largest);
        return false;
      }
      if (!allocateFFTBuffers()) {
        micStartFailures++;
        lumiLogf("[LumiAudio] lazy mic start failed: FFT buffers, freeHeap=%u\n", heapBefore);
        return false;
      }
#if ESP_IDF_VERSION_MAJOR < 5
      i2s_driver_uninstall(I2S_NUM_0);
      #if !defined(CONFIG_IDF_TARGET_ESP32C3)
        delay(100);
        periph_module_reset(PERIPH_I2S0_MODULE);
      #endif
#endif
      useBandPassFilter = false;
      useMicFilter = true;
      #if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S3)
        if ((i2sckPin == I2S_PIN_NO_CHANGE) && (i2ssdPin >= 0) && (i2swsPin >= 0) && ((dmType == 1) || (dmType == 4))) dmType = 5;
      #endif
      switch (dmType) {
      #if !defined(AR_ANALOG_MIC_SUPPORTED)
        case 0:
      #endif
      #if !defined(CONFIG_IDF_TARGET_ESP32) && !defined(CONFIG_IDF_TARGET_ESP32S3)
        case 5:
      #endif
        case 1:
          audioSource = new I2SSource(SAMPLE_RATE, BLOCK_SIZE);
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin, i2sckPin);
          break;
        case 2:
          audioSource = new ES7243(SAMPLE_RATE, BLOCK_SIZE);
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
          break;
        case 3:
          audioSource = new SPH0654(SAMPLE_RATE, BLOCK_SIZE);
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin, i2sckPin);
          break;
        case 4:
          #if defined(AR_ES7210)
          audioSource = new ES7210Source(SAMPLE_RATE, BLOCK_SIZE, 1.0f/24.0f);
          #else
          audioSource = new I2SSource(SAMPLE_RATE, BLOCK_SIZE, 1.0f/24.0f);
          #endif
          useMicFilter = false;
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
          break;
        #if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S3)
        case 5:
          audioSource = new I2SSource(SAMPLE_RATE, BLOCK_SIZE, 1.0f/4.0f);
          useBandPassFilter = true;
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin);
          break;
        #endif
        case 6:
          audioSource = new ES8388Source(SAMPLE_RATE, BLOCK_SIZE);
          useMicFilter = false;
          delay(100);
          if (audioSource) audioSource->initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
          break;
      #if defined(AR_ANALOG_MIC_SUPPORTED)
        case 0:
        #if defined(AR_ANALOG_MIC_I2S_ADC)
          audioSource = new I2SAdcSource(SAMPLE_RATE, BLOCK_SIZE);
        #else
          audioSource = new AdcContinuousSource(SAMPLE_RATE, samplesFFT);
        #endif
          delay(100);
          useBandPassFilter = true;
          if (audioSource) audioSource->initialize(audioPin);
          break;
      #endif
        default:
          audioSource = nullptr;
          break;
      }
      delay(250); // codec/ADC settling, as in the old boot-time path
      if (!audioSource || !audioSource->isInitialized()) {
        micStartFailures++;
        lumiLogf("[LumiAudio] lazy mic start failed: dmType=%u pin=%d freeHeap=%u\n", dmType, audioPin, ESP.getFreeHeap());
        releaseAfterFailedStart();
        lastMicStartBlockingMs = millis() - startBlockingTs;
        lumiLogf("[LumiAudio] lazy mic start blockingMs=%u (failed)\n", lastMicStartBlockingMs);
        return false;
      }
      fftTaskStopRequested = false;
      fftTaskExited = false;
      BaseType_t created = xTaskCreateUniversal(FFTcode, "FFT", 3592, NULL, FFTTASK_PRIORITY, &FFT_Task, 0);
      if (created != pdPASS || FFT_Task == nullptr) {
        micStartFailures++;
        FFT_Task = nullptr;
        releaseAfterFailedStart();
        lastMicStartBlockingMs = millis() - startBlockingTs;
        lumiLogf("[LumiAudio] lazy mic start failed: FFT task, freeHeap=%u blockingMs=%u\n", ESP.getFreeHeap(), lastMicStartBlockingMs);
        return false;
      }
      micActive = true;
      micState = MicState::RUNNING;
      micStartFailures = 0;
      disableSoundProcessing = false;
      lastMicStartBlockingMs = millis() - startBlockingTs;
      lumiLogf("[LumiAudio] lazy mic started dmType=%u pin=%d freeHeap %u -> %u blockingMs=%u\n", dmType, audioPin, heapBefore, ESP.getFreeHeap(), lastMicStartBlockingMs);
      return true;
    }

    // Non-blocking stop step, called from loop() via reconcile.
    // Returns true only when fully released. The old version busy-waited
    // up to 750 ms in the main loop, stalling LED refresh on the C3.
    bool stopMicrophoneStep(bool forceRetry = false, uint32_t releaseTimeoutMs = 100) {
      if (micState == MicState::STOPPED) { disableSoundProcessing = true; return true; }
      if (micState == MicState::RUNNING) {
        micStopHeapBefore = ESP.getFreeHeap();
        disableSoundProcessing = true;
        micActive = false;
        fftTaskStopRequested = true;
        micState = MicState::STOPPING;
        return false;
      }
      // STOPPING / STOP_FAILED: wait for the FFT task's exit report AND
      // confirm it actually suspended. On dual-core C01 the volatile
      // flag can be visible before vTaskSuspend() takes effect; deleting
      // a still-running task would race its buffer/driver access.
#if defined(INCLUDE_eTaskGetState) && INCLUDE_eTaskGetState
      if (FFT_Task != nullptr && (!fftTaskExited || eTaskGetState(FFT_Task) != eSuspended)) return false;
#else
      if (FFT_Task != nullptr && !fftTaskExited) return false; // no state query in this FreeRTOS config
#endif
      if (FFT_Task != nullptr) { vTaskDelete(FFT_Task); FFT_Task = nullptr; }
      // STOP_FAILED backoff: deinitialize() takes driver locks / I2C;
      // retrying every loop iteration hammers them and stalls LED
      // refresh. 200 ms between attempts (OTA blocking path forces).
      if (micState == MicState::STOP_FAILED && !forceRetry &&
          (millis() - lastMicStopRetryMs) < 200) return false;
      const bool wasStopFailed = (micState == MicState::STOP_FAILED);
      if (!destroyAudioSourceAfterRelease(releaseTimeoutMs)) {
        if (!wasStopFailed)
          lumiLogf("[LumiAudio] lazy mic stop failed: driver release, will retry\n");
        return false; // STOP_FAILED + backoff set by the helper
      }
      freeFFTBuffers();
      fftTaskStopRequested = false;
      fftTaskExited = false;
      micState = MicState::STOPPED;
      micDataReal = 0.0f;
      lumiLogf("[LumiAudio] lazy mic stopped, freeHeap %u -> %u\n", micStopHeapBefore, ESP.getFreeHeap());
      return true;
    }

    // Blocking stop for OTA only (async_tcp, before flash write starts):
    // loop() returns early during OTA, so the step machine would never
    // advance there. Bounded wait, then give up rather than hang OTA.
    bool stopMicrophoneBlocking(uint32_t budgetMs = 1000) {
      // True total budget, not iteration count and not just a loop
      // deadline: the remaining budget is passed into the release step
      // so the ADC end() lock wait shrinks as the deadline approaches
      // instead of adding a full 100 ms after it. The inter-step delay
      // is capped the same way. (Driver disable/delete and codec I2C
      // writes have no timeout parameter; they are short and bounded
      // by the bus, but they are the one part this budget cannot cap.)
      const uint32_t startMs = millis();
      while (true) {
        uint32_t elapsedMs = millis() - startMs;
        if (elapsedMs >= budgetMs) break;
        uint32_t remainingMs = budgetMs - elapsedMs;
        if (stopMicrophoneStep(true, remainingMs < 100 ? remainingMs : 100)) return true;
        elapsedMs = millis() - startMs;
        if (elapsedMs >= budgetMs) break;
        uint32_t napMs = budgetMs - elapsedMs;
        delay(napMs < 5 ? napMs : 5);
      }
      lumiLogf("[LumiAudio] lazy mic stop timed out before OTA (budget %u ms)\n", budgetMs);
      return false;
    }

    void reconcileMicrophone() {
      // micMutex is created once in setup(); never lazily here or in the
      // OTA callback (two contexts could create two different mutexes).
      if (micMutex == nullptr || xSemaphoreTake(micMutex, 0) != pdTRUE) return; // OTA path holds it
      // Post-OTA restart needs no flag: updateIsRunning clears and this
      // reconcile runs every loop, restarting the mic if still selected.
      if (pendingMicFailureReset) { pendingMicFailureReset = false; micStartFailures = 0; micHealthRestarts = 0; }
      if (micState == MicState::STOPPING || micState == MicState::STOP_FAILED) {
        stopMicrophoneStep(); // finish releasing before any restart, even if mic is wanted again
      } else if (pendingMicReconfigure) {
        if (micState == MicState::STOPPED) { pendingMicReconfigure = false; micStartFailures = 0; micHealthRestarts = 0; }
        else stopMicrophoneStep();
      } else if (microphoneWanted()) {
        // Runtime health closure: a driver that died mid-run (ADC
        // recycle/analogRead restart failure, overflow recovery
        // failure) must not leave micState RUNNING over silence.
        // Require 500 ms persistence so transient pauses (analogRead
        // one-shot, overflow stop-flush-start) do not trigger restarts.
        if (micState == MicState::RUNNING && audioSource && !audioSource->isHealthy()) {
          if (micUnhealthySinceMs == 0) micUnhealthySinceMs = millis();
          else if ((millis() - micUnhealthySinceMs) >= 500) {
            micUnhealthySinceMs = 0;
            if (micHealthRestarts < 3) {
              micHealthRestarts++;
              lumiLogf("[LumiAudio] mic unhealthy at runtime, restart %u/3\n", micHealthRestarts);
              stopMicrophoneStep(); // STOPPING -> release -> startMicrophone()
            } else {
              lumiLogf("[LumiAudio] mic unhealthy, health restarts exhausted, staying stopped\n");
              micStartFailures = 3; // no restart until source/config change
              stopMicrophoneStep();
            }
          }
        } else {
          micUnhealthySinceMs = 0;
          startMicrophone();
        }
      } else {
        micStartFailures = 0; // source changed away: next mic entry retries fresh
        micHealthRestarts = 0;
        micUnhealthySinceMs = 0;
        stopMicrophoneStep();
      }
      xSemaphoreGive(micMutex);
    }
    // AI: end
#endif

    //////////////////////
    // usermod functions//
    //////////////////////

  public:
    //Functions called by WLED or other usermods

    /*
     * setup() is called once at boot. WiFi is not yet connected at this point.
     * You can use it to initialize variables, sensors or similar.
     * It is called *AFTER* readFromConfig()
     */
    void setup() override
    {
      disableSoundProcessing = true; // just to be sure
      if (!initDone) {
        // usermod exchangeable data
        // we will assign all usermod exportable data here as pointers to original variables or arrays and allocate memory for pointers
        um_data = new um_data_t;
        um_data->u_size = 9;
        um_data->u_type = new um_types_t[um_data->u_size];
        um_data->u_data = new void*[um_data->u_size];
        um_data->u_data[0] = &volumeSmth;      //*used (New)
        um_data->u_type[0] = UMT_FLOAT;
        um_data->u_data[1] = &volumeRaw;      // used (New)
        um_data->u_type[1] = UMT_UINT16;
        um_data->u_data[2] = fftResult;        //*used (Blurz, DJ Light, Noisemove, GEQ_base, 2D Funky Plank, Akemi)
        um_data->u_type[2] = UMT_BYTE_ARR;
        um_data->u_data[3] = &samplePeak;      //*used (Puddlepeak, Ripplepeak, Waterfall)
        um_data->u_type[3] = UMT_BYTE;
        um_data->u_data[4] = &FFT_MajorPeak;   //*used (Ripplepeak, Freqmap, Freqmatrix, Freqpixels, Freqwave, Gravfreq, Rocktaves, Waterfall)
        um_data->u_type[4] = UMT_FLOAT;
        um_data->u_data[5] = &my_magnitude;   // used (New)
        um_data->u_type[5] = UMT_FLOAT;
        um_data->u_data[6] = &maxVol;          // assigned in effect function from UI element!!! (Puddlepeak, Ripplepeak, Waterfall)
        um_data->u_type[6] = UMT_BYTE;
        um_data->u_data[7] = &binNum;          // assigned in effect function from UI element!!! (Puddlepeak, Ripplepeak, Waterfall)
        um_data->u_type[7] = UMT_BYTE;
        um_data->u_data[8] = &audioLoudness;   // absolute loudness (pre-AGC), for volume-bar effects
        um_data->u_type[8] = UMT_BYTE;
      }


#ifdef ARDUINO_ARCH_ESP32
      // AI: below section was generated by an AI
      // Boot only brings up the selected source. In WiFi/BLE receive
      // mode reconcileMicrophone() is a no-op: no ADC/I2S driver, DMA,
      // FFT task/stack or FFT buffers are allocated at boot.
      if (dmType == SR_DMTYPE_NETWORK_ONLY) {
        audioSyncEnabled = 2;
        enabled = true;
      }
      if (micMutex == nullptr) micMutex = xSemaphoreCreateMutex(); // once in setup(), before async_tcp callbacks
      if (micMutex == nullptr) lumiLogf("[LumiAudio] micMutex creation failed: mic lifecycle disabled\n");
      if (enabled) reconcileMicrophone();
      // AI: end
#endif
      if (enabled) connectUDPSoundSync();
      if (enabled && addPalettes) createAudioPalettes();
#ifdef AR_BLE_SYNC_SUPPORTED
      if (enabled) startBleAudioSync();                  // BLE sound sync follows "audio reactive enabled"
#endif
      initDone = true;
    }


    /*
     * connected() is called every time the WiFi is (re)connected
     * Use it to initialize network interfaces
     */
    void connected() override
    {
      if (udpSyncConnected) {   // clean-up: if open, close old UDP sync connection
        udpSyncConnected = false;
        fftUdp.stop();
      }
      
      if (audioSyncPort > 0 && (audioSyncEnabled & 0x03)) {
      #ifdef ARDUINO_ARCH_ESP32
        udpSyncConnected = fftUdp.beginMulticast(IPAddress(239, 0, 0, 1), audioSyncPort);
      #else
        udpSyncConnected = fftUdp.beginMulticast(WiFi.localIP(), IPAddress(239, 0, 0, 1), audioSyncPort);
      #endif
      }
    }


    /*
     * loop() is called continuously. Here you can check for events, read sensors, etc.
     * 
     * Tips:
     * 1. You can use "if (WLED_CONNECTED)" to check for a successful network connection.
     *    Additionally, "if (WLED_MQTT_CONNECTED)" is available to check for a connection to an MQTT broker.
     * 
     * 2. Try to avoid using the delay() function. NEVER use delays longer than 10 milliseconds.
     *    Instead, use a timer check as shown here.
     */
    void loop() override
    {
      // AI: below section was generated by an AI
      if (updateIsRunning) return; // OTA in progress: no audio work at all
      // AI: end
      static unsigned long lastUMRun = millis();

      if (!enabled) {
#ifdef ARDUINO_ARCH_ESP32
        reconcileMicrophone();  // AI: disabled means release mic HW/FFT too
#endif
        disableSoundProcessing = true;
        lastUMRun = millis();            // update time keeping
        return;
      }
      // We cannot wait indefinitely before processing audio data
      if (strip.isUpdating() && (millis() - lastUMRun < 2)) return;   // be nice, but not too nice

#ifdef AR_BLE_SYNC_SUPPORTED
      if (!bleStarted) startBleAudioSync();   // audio reactive switched on at runtime -> bring BLE up
      lumiBle::poll(); // deferred advertising restart after disconnect
#endif
#ifdef ARDUINO_ARCH_ESP32
      // AI: source state machine. This also covers BLE pre-emption and
      // retrying a deferred stop / failed start (throttled in start).
      reconcileMicrophone();
#endif

      // suspend local sound processing when "real time mode" is active (E131, UDP, ADALIGHT, ARTNET, DDP, DMX)
      //  exception: sound input is still needed when useMainSegmentOnly - other segments are still running with local input.
      if (realtimeMode && !realtimeOverride && !useMainSegmentOnly) {
        #if defined(ARDUINO_ARCH_ESP32) && defined(WLED_DEBUG)
        if ((disableSoundProcessing == false) && (audioSyncEnabled == 0)) {  // we just switched to "disabled"
          DEBUG_PRINTLN(F("[AR userLoop]  realtime mode active - audio processing suspended."));
          DEBUG_PRINTF_P(PSTR("               RealtimeMode = %d; RealtimeOverride = %d\n"), int(realtimeMode), int(realtimeOverride));
        }
        #endif
        disableSoundProcessing = true;
      } else {
        #if defined(ARDUINO_ARCH_ESP32) && defined(WLED_DEBUG)
        if ((disableSoundProcessing == true) && (audioSyncEnabled == 0) && audioSource && audioSource->isInitialized()) {    // we just switched to "enabled"
          DEBUG_PRINTLN(F("[AR userLoop]  realtime mode ended - audio processing resumed."));
          DEBUG_PRINTF_P(PSTR("               RealtimeMode = %d; RealtimeOverride = %d\n"), int(realtimeMode), int(realtimeOverride));
        }
        #endif
        if ((disableSoundProcessing == true) && (audioSyncEnabled == 0)) lastUMRun = millis();  // just left "realtime mode" - update timekeeping
        disableSoundProcessing = false;
      }

      if (audioSyncEnabled & 0x02) disableSoundProcessing = true;   // make sure everything is disabled IF in audio Receive mode
      if (audioSyncEnabled & 0x01) disableSoundProcessing = false;  // keep running audio IF we're in audio Transmit mode
#ifdef ARDUINO_ARCH_ESP32
      if (!audioSource || !audioSource->isInitialized()) disableSoundProcessing = true;  // no audio source

#ifdef AR_BLE_SYNC_SUPPORTED
      if (bleAudioReceiving()) disableSoundProcessing = true;   // BLE stream has priority over the local microphone
#endif


      // Only run the sampling code IF we're not in Receive mode or realtime mode
      if (micActive && !(audioSyncEnabled & 0x02) && !disableSoundProcessing) {
        if (soundAgc > AGC_NUM_PRESETS) soundAgc = 0; // make sure that AGC preset is valid (to avoid array bounds violation)

        unsigned long t_now = millis();      // remember current time
        int userloopDelay = int(t_now - lastUMRun);
        if (lastUMRun == 0) userloopDelay=0; // startup - don't have valid data from last run.

        #ifdef WLED_DEBUG
          // complain when audio userloop has been delayed for long time. Currently we need userloop running between 500 and 1500 times per second. 
          // softhack007 disabled temporarily - avoid serial console spam with MANY leds and low FPS
          //if ((userloopDelay > 65) && !disableSoundProcessing && (audioSyncEnabled == 0)) {
          //  DEBUG_PRINTF_P(PSTR("[AR userLoop] hiccup detected -> was inactive for last %d millis!\n"), userloopDelay);
          //}
        #endif

        // run filters, and repeat in case of loop delays (hick-up compensation)
        if (userloopDelay <2) userloopDelay = 0;      // minor glitch, no problem
        if (userloopDelay >200) userloopDelay = 200;  // limit number of filter re-runs  
        do {
          getSample();                        // run microphone sampling filters
          agcAvg(t_now - userloopDelay);      // Calculated the PI adjusted value as sampleAvg
          userloopDelay -= 2;                 // advance "simulated time" by 2ms
        } while (userloopDelay > 0);
        lastUMRun = t_now;                    // update time keeping

        // 统一归一化层输出：三通道同一口径，灯效无需再做通道补偿
        volumeSmth = audioNormVol;
        volumeRaw  = audioNormVol;
        // update FFTMagnitude, taking into account AGC amplification
        my_magnitude = FFT_Magnitude; // / 16.0f, 8.0f, 4.0f done in effects
        if (soundAgc) my_magnitude *= multAgc;
        if (volumeSmth < 1 ) my_magnitude = 0.001f;  // noise gate closed - mute

        limitSampleDynamics();
      }  // if (!disableSoundProcessing)
#endif

      // 远程接收模式：停止发送后由看门狗把频谱平滑归零，音量同步统一层出口
      if (audioSyncEnabled & 0x02) {
        audioNormIdle();
        volumeSmth = audioNormVol;
        volumeRaw  = audioNormVol;
      }

      autoResetPeak();          // auto-reset sample peak after strip minShowDelay
      if (!udpSyncConnected) udpSamplePeak = false;  // reset UDP samplePeak while UDP is unconnected

      connectUDPSoundSync();  // ensure we have a connection - if needed

      // UDP Microphone Sync  - receive mode
      if ((audioSyncEnabled & 0x02) && udpSyncConnected) {
          // Only run the audio listener code if we're in Receive mode
          static float syncVolumeSmth = 0;
          bool have_new_sample = false;
          if (millis() - lastTime > delayMs) {
            have_new_sample = receiveAudioData();
            if (have_new_sample) last_UDPTime = millis();
#ifdef ARDUINO_ARCH_ESP32
            #if ESP_IDF_VERSION_MAJOR < 5
            else fftUdp.flush(); // Flush udp input buffers if we haven't read it - avoids hickups in receive mode. Does not work on 8266.
            #else
            else fftUdp.clear(); // function was renamed in newer frameworks
            #endif
#endif
            lastTime = millis();
          }
          if (have_new_sample) syncVolumeSmth = volumeSmth;   // remember received sample
          else volumeSmth = syncVolumeSmth;                   // restore originally received sample for next run of dynamics limiter
          limitSampleDynamics();                              // run dynamics limiter on received volumeSmth, to hide jumps and hickups
      }

#ifdef AR_BLE_SYNC_SUPPORTED
      // BLE Microphone Sync - receive mode. Independent of the UDP socket state, so the phone can
      // feed analysis data over BLE even when UDP multicast is unavailable.
      if (receiveAudioDataBLE()) {
        last_BLETime = millis();
        limitSampleDynamics();
      }
#endif

      #if defined(MIC_LOGGER) || defined(MIC_SAMPLING_LOG) || defined(FFT_SAMPLING_LOG)
      static unsigned long lastMicLoggerTime = 0;
      if (millis()-lastMicLoggerTime > 20) {
        lastMicLoggerTime = millis();
        logAudio();
      }
      #endif

      // Info Page: keep max sample from last 5 seconds
#ifdef ARDUINO_ARCH_ESP32
      if ((millis() -  sampleMaxTimer) > CYCLE_SAMPLEMAX) {
        sampleMaxTimer = millis();
        maxSample5sec = (0.15f * maxSample5sec) + 0.85f *((soundAgc) ? sampleAgc : sampleAvg); // reset, and start with some smoothing
        if (sampleAvg < 1) maxSample5sec = 0; // noise gate 
      } else {
         if ((sampleAvg >= 1)) maxSample5sec = fmaxf(maxSample5sec, (soundAgc) ? rawSampleAgc : sampleRaw); // follow maximum volume
      }
#else  // similar functionality for 8266 receive only - use VolumeSmth instead of raw sample data
      if ((millis() -  sampleMaxTimer) > CYCLE_SAMPLEMAX) {
        sampleMaxTimer = millis();
        maxSample5sec = (0.15 * maxSample5sec) + 0.85 * volumeSmth; // reset, and start with some smoothing
        if (volumeSmth < 1.0f) maxSample5sec = 0; // noise gate
        if (maxSample5sec < 0.0f) maxSample5sec = 0; // avoid negative values
      } else {
         if (volumeSmth >= 1.0f) maxSample5sec = fmaxf(maxSample5sec, volumeRaw); // follow maximum volume
      }
#endif

#ifdef ARDUINO_ARCH_ESP32
      //UDP Microphone Sync  - transmit mode
    #ifdef LUMI_G01
      {
        // AI: below section was generated by an AI
        // 30 s heartbeat instead of 5 s: the old rate flooded the
        // serial log and hid the lines that matter.
        static unsigned long lastAudioLog = 0;
        if (millis() - lastAudioLog > 30000) {
        // AI: end
          lastAudioLog = millis();
          lumiLogf("[LumiAudio] source=%s micActive=%u dmType=%u pin=%d syncMode=%u peak5s=%.1f vol=%.1f micPeak=%.0f squelch=%u freeHeap=%u\n",
            (audioSyncEnabled & 0x02) ? "network" : "mic", micActive ? 1 : 0, dmType, audioPin,
            audioSyncEnabled, (double)maxSample5sec, (double)volumeSmth, (double)micDataReal, soundSquelch, ESP.getFreeHeap());
        }
      }
    #endif
      if ((audioSyncEnabled & 0x01) && (millis() - lastTime > 20)) {
        // Only run the transmit code IF we're in Transmit mode
        transmitAudioData();
        lastTime = millis();
      }
#endif

      fillAudioPalettes();
    }


    bool getUMData(um_data_t **data) override
    {
      if (!data || !enabled) return false; // no pointer provided by caller or not enabled -> exit
      *data = um_data;
      return true;
    }

#ifdef ARDUINO_ARCH_ESP32
    void onUpdateBegin(bool init) override
    {
#ifdef WLED_DEBUG
      fftTime = sampleTime = 0;
#endif
      // gracefully suspend FFT task (if running)
      disableSoundProcessing = true;

      // reset sound data
      micDataReal = 0.0f;
      volumeRaw = 0; volumeSmth = 0;
      sampleAgc = 0; sampleAvg = 0;
      sampleRaw = 0; rawSampleAgc = 0;
      my_magnitude = 0; FFT_Magnitude = 0; FFT_MajorPeak = 1;
      multAgc = 1;
      // reset FFT data
      memset(fftCalc, 0, sizeof(fftCalc)); 
      memset(fftAvg, 0, sizeof(fftAvg)); 
      memset(fftResult, 0, sizeof(fftResult)); 
      for(int i=(init?0:1); i<NUM_GEQ_CHANNELS; i+=2) fftResult[i] = 16; // make a tiny pattern
      inputLevel = 128;                                    // reset level slider to default
      autoResetPeak();

      // AI: below section was generated by an AI
      updateIsRunning = init;
      if (init) {
        // OTA: fully release ADC/I2S, FFT task/stack and buffers so
        // flash writing gets the heap and the single C3 core. This runs
        // on async_tcp: take the same mutex loop() uses (bounded).
        bool micStopped = false;
        if (micMutex && xSemaphoreTake(micMutex, pdMS_TO_TICKS(2000)) == pdTRUE) {
          micStopped = stopMicrophoneBlocking();
          xSemaphoreGive(micMutex);
        } else {
          lumiLogf("[LumiAudio] OTA: micMutex unavailable/timeout, cannot confirm mic release\n");
        }
        if (!micStopped) {
          // Explicit failure, not silent success: onUpdateBegin() cannot
          // abort the OTA, so keep audio processing off, request FFT
          // exit, and leave state STOPPING/STOP_FAILED for loop() to
          // finish releasing after OTA. Buffers/driver may still be
          // allocated during flash write; that risk is logged, not hidden.
          disableSoundProcessing = true;
          fftTaskStopRequested = true;
          lumiLogf("[LumiAudio] OTA WARNING: mic not confirmed released (state=%u), proceeding with audio stopped\n", (unsigned)micState);
        }
        if (udpSyncConnected) {
          udpSyncConnected = false;
          fftUdp.stop();
        }
#ifdef AR_BLE_SYNC_SUPPORTED
        lumiBle::setOtaSuppressed(true); // stop adv + drop client, even if bleStarted false
#endif
      } else {
#ifdef AR_BLE_SYNC_SUPPORTED
        lumiBle::setOtaSuppressed(false);
#endif
        connected();       // resume UDP
        // loop() reconcile restarts mic if selected; never start drivers on async_tcp
      }
      // AI: end
      micDataReal = 0.0f;                     // just to be sure
      // AI: below section was generated by an AI
      // During OTA keep audio fully stopped: previously this
      // re-enabled processing right after suspending the FFT task,
      // and loop() kept sampling/filtering on the single C3 core,
      // starving the OTA flash write (field: 20 s for <20%).
      if (enabled && !init && micActive) disableSoundProcessing = false;
      // AI: end
    }

#else // reduced function for 8266
    void onUpdateBegin(bool init)
    {
      // gracefully suspend audio (if running)
      disableSoundProcessing = true;
      // reset sound data
      volumeRaw = 0; volumeSmth = 0;
      for(int i=(init?0:1); i<NUM_GEQ_CHANNELS; i+=2) fftResult[i] = 16; // make a tiny pattern
      autoResetPeak();
      if (init) {
        if (udpSyncConnected) {   // close UDP sync connection (if open)
          udpSyncConnected = false;
          fftUdp.stop();
          DEBUGSR_PRINTLN(F("AR onUpdateBegin(true): UDP connection closed."));
          receivedFormat = 0;
        }
      }
      if (enabled) disableSoundProcessing = init; // init = true means that OTA is just starting --> don't process audio
      updateIsRunning = init;
    }
#endif

#ifdef ARDUINO_ARCH_ESP32
    /**
     * handleButton() can be used to override default button behaviour. Returning true
     * will prevent button working in a default way.
     */
    bool handleButton(uint8_t b) override {
      yield();
      // crude way of determining if audio input is analog
      // better would be for AudioSource to implement getType()
      if (enabled
          && dmType == 0 && audioPin>=0
          && (buttons[b].type == BTN_TYPE_ANALOG || buttons[b].type == BTN_TYPE_ANALOG_INVERTED)
         ) {
        return true;
      }
      return false;
    }

#endif
    ////////////////////////////
    // Settings and Info Page //
    ////////////////////////////

    /*
     * addToJsonInfo() can be used to add custom entries to the /json/info part of the JSON API.
     * Creating an "u" object allows you to add custom key/value pairs to the Info section of the WLED web UI.
     * Below it is shown how this could be used for e.g. a light sensor
     */
    void addToJsonInfo(JsonObject& root) override
    {
#ifdef ARDUINO_ARCH_ESP32
      char myStringBuffer[16]; // buffer for snprintf() - not used yet on 8266
#endif
      JsonObject user = root["u"];
      if (user.isNull()) user = root.createNestedObject("u");

      JsonArray infoArr = user.createNestedArray(FPSTR(_name));

      String uiDomString = F("<button class=\"btn btn-xs\" onclick=\"requestJson({");
      uiDomString += FPSTR(_name);
      uiDomString += F(":{");
      uiDomString += FPSTR(_enabled);
      uiDomString += enabled ? F(":false}});\">") : F(":true}});\">");
      uiDomString += F("<i class=\"icons");
      uiDomString += enabled ? F(" on") : F(" off");
      uiDomString += F("\">&#xe08f;</i>");
      uiDomString += F("</button>");
      infoArr.add(uiDomString);

      if (enabled) {
#ifdef ARDUINO_ARCH_ESP32
        // Input Level Slider
        if (disableSoundProcessing == false) {                                 // only show slider when audio processing is running
          if (soundAgc > 0) {
            infoArr = user.createNestedArray(F("GEQ Input Level"));           // if AGC is on, this slider only affects fftResult[] frequencies
          } else {
            infoArr = user.createNestedArray(F("Audio Input Level"));
          }
          uiDomString = F("<div class=\"slider\"><div class=\"sliderwrap il\"><input class=\"noslide\" onchange=\"requestJson({");
          uiDomString += FPSTR(_name);
          uiDomString += F(":{");
          uiDomString += FPSTR(_inputLvl);
          uiDomString += F(":parseInt(this.value)}});\" oninput=\"updateTrail(this);\" max=255 min=0 type=\"range\" value=");
          uiDomString += inputLevel;
          uiDomString += F(" /><div class=\"sliderdisplay\"></div></div></div>"); //<output class=\"sliderbubble\"></output>
          infoArr.add(uiDomString);
        } 
#endif
        // The following can be used for troubleshooting user errors and is so not enclosed in #ifdef WLED_DEBUG

        // current Audio input
        infoArr = user.createNestedArray(F("Audio Source"));
        if (audioSyncEnabled & 0x02) {
#if defined(AR_BLE_SYNC_SUPPORTED)
          if (bleAudioClientConnected) {
            // BLE sound sync - receive mode (phone analysis packets over GATT)
            infoArr.add(F("BLE sound sync"));
            if (millis() - last_BLETime < 2500)
              infoArr.add(F(" - receiving"));
            else
              infoArr.add(F(" - idle"));
          } else
#endif
          {
            // UDP sound sync - receive mode
            infoArr.add(F("UDP sound sync"));
            if (udpSyncConnected) {
              if (millis() - last_UDPTime < 2500)
                infoArr.add(F(" - receiving"));
              else
                infoArr.add(F(" - idle"));
            } else {
              infoArr.add(F(" - no connection"));
            }
          }
#ifndef ARDUINO_ARCH_ESP32  // substitute for 8266
        } else {
          infoArr.add(F("sound sync Off"));
        }
#else  // ESP32 only
        } else {
          // Analog or I2S digital input
          if (audioSource && (audioSource->isInitialized())) {
            // audio source successfully configured
            if (audioSource->getType() == AudioSource::Type_I2SAdc) {
              infoArr.add(F("ADC analog"));
            } else {
              if (dmType == 5) infoArr.add(F("PDM digital")); // dmType 5 => generic PDM microphone
              else infoArr.add(F("I2S digital"));
            }
            // input level or "silence"
            if (maxSample5sec > 1.0f) {
              float my_usage = 100.0f * (maxSample5sec / 255.0f);
              snprintf_P(myStringBuffer, 15, PSTR(" - peak %3d%%"), int(my_usage));
              infoArr.add(myStringBuffer);
            } else {
              infoArr.add(F(" - quiet"));
            }
          } else if (!microphoneWanted()) {
            // AI: intentionally unallocated in receive/disabled mode.
            infoArr.add(F("microphone idle"));
            infoArr.add(F(" - lazy, not allocated"));
          } else {
            infoArr.add(F("not initialized"));
            infoArr.add(F(" - check pin settings"));
          }
        }

        // Sound processing (FFT and input filters)
        infoArr = user.createNestedArray(F("Sound Processing"));
        if (micActive && audioSource && (disableSoundProcessing == false)) {
          infoArr.add(F("running"));
        } else {
          infoArr.add(F("suspended"));
        }

        // AGC or manual Gain
        if ((soundAgc==0) && (disableSoundProcessing == false) && !(audioSyncEnabled & 0x02)) {
          infoArr = user.createNestedArray(F("Manual Gain"));
          float myGain = ((float)sampleGain/40.0f * (float)inputLevel/128.0f) + 1.0f/16.0f;     // non-AGC gain from presets
          infoArr.add(roundf(myGain*100.0f) / 100.0f);
          infoArr.add("x");
        }
        if (soundAgc && (disableSoundProcessing == false) && !(audioSyncEnabled & 0x02)) {
          infoArr = user.createNestedArray(F("AGC Gain"));
          infoArr.add(roundf(multAgc*100.0f) / 100.0f);
          infoArr.add("x");
        }
#endif
        // UDP Sound Sync status
        infoArr = user.createNestedArray(F("UDP Sound Sync"));
        if (audioSyncEnabled) {
          if (audioSyncEnabled & 0x01) {
            infoArr.add(F("send mode"));
            if ((udpSyncConnected) && (millis() - lastTime < 2500)) infoArr.add(F(" v2"));
          } else if (audioSyncEnabled & 0x02) {
              infoArr.add(F("receive mode"));
          }
        } else
          infoArr.add("off");
        if (audioSyncEnabled && !udpSyncConnected) infoArr.add(" <i>(unconnected)</i>");
        if (audioSyncEnabled && udpSyncConnected && (millis() - last_UDPTime < 2500)) {
            if (receivedFormat == 1) infoArr.add(F(" v1"));
            if (receivedFormat == 2) infoArr.add(F(" v2"));
        }

        #if defined(WLED_DEBUG) || defined(SR_DEBUG)
        #ifdef ARDUINO_ARCH_ESP32
        infoArr = user.createNestedArray(F("Sampling time"));
        infoArr.add(float(sampleTime)/100.0f);
        infoArr.add(" ms");

        infoArr = user.createNestedArray(F("FFT time"));
        infoArr.add(float(fftTime)/100.0f);
        if ((fftTime/100) >= FFT_MIN_CYCLE) // FFT time over budget -> I2S buffer will overflow 
          infoArr.add("<b style=\"color:red;\">! ms</b>");
        else if ((fftTime/80 + sampleTime/80) >= FFT_MIN_CYCLE) // FFT time >75% of budget -> risk of instability
          infoArr.add("<b style=\"color:orange;\"> ms!</b>");
        else
          infoArr.add(" ms");

        DEBUGSR_PRINTF("AR Sampling time: %5.2f ms\n", float(sampleTime)/100.0f);
        DEBUGSR_PRINTF("AR FFT time     : %5.2f ms\n", float(fftTime)/100.0f);
        #endif
        #endif
      }
    }


    /*
     * addToJsonState() can be used to add custom entries to the /json/state part of the JSON API (state object).
     * Values in the state object may be modified by connected clients
     */
    void addToJsonState(JsonObject& root) override
    {
      if (!initDone) return;  // prevent crash on boot applyPreset()
      JsonObject usermod = root[FPSTR(_name)];
      if (usermod.isNull()) {
        usermod = root.createNestedObject(FPSTR(_name));
      }
      usermod["on"] = enabled;
    }


    /*
     * readFromJsonState() can be used to receive data clients send to the /json/state part of the JSON API (state object).
     * Values in the state object may be modified by connected clients
     */
    void readFromJsonState(JsonObject& root) override
    {
      if (!initDone) return;  // prevent crash on boot applyPreset()
      bool prevEnabled = enabled;
      JsonObject usermod = root[FPSTR(_name)];
      if (!usermod.isNull()) {
        if (usermod[FPSTR(_enabled)].is<bool>()) {
          enabled = usermod[FPSTR(_enabled)].as<bool>();
          if (prevEnabled != enabled) {
            // Enabling/disabling is a lazy-source transition; loop()
            // reconciles it (no driver start/stop on async_tcp).
            if (enabled) connectUDPSoundSync();
          }
          if (addPalettes) {
            // add/remove custom/audioreactive palettes
            if (prevEnabled && !enabled) removeAudioPalettes();
            if (!prevEnabled && enabled) createAudioPalettes();
          }
        }
#ifdef ARDUINO_ARCH_ESP32
        if (usermod[FPSTR(_inputLvl)].is<int>()) {
          inputLevel = min(255,max(0,usermod[FPSTR(_inputLvl)].as<int>()));
        }
#endif
      }
    }

    void onStateChange(uint8_t callMode) override {
      if (initDone && enabled && addPalettes && palettes==0) {
        // if palettes were removed during JSON call re-add them
        createAudioPalettes();
      }
    }

    /*
     * addToConfig() can be used to add custom persistent settings to the cfg.json file in the "um" (usermod) object.
     * It will be called by WLED when settings are actually saved (for example, LED settings are saved)
     * If you want to force saving the current state, use serializeConfig() in your loop().
     * 
     * CAUTION: serializeConfig() will initiate a filesystem write operation.
     * It might cause the LEDs to stutter and will cause flash wear if called too often.
     * Use it sparingly and always in the loop, never in network callbacks!
     * 
     * addToConfig() will make your settings editable through the Usermod Settings page automatically.
     *
     * Usermod Settings Overview:
     * - Numeric values are treated as floats in the browser.
     *   - If the numeric value entered into the browser contains a decimal point, it will be parsed as a C float
     *     before being returned to the Usermod.  The float data type has only 6-7 decimal digits of precision, and
     *     doubles are not supported, numbers will be rounded to the nearest float value when being parsed.
     *     The range accepted by the input field is +/- 1.175494351e-38 to +/- 3.402823466e+38.
     *   - If the numeric value entered into the browser doesn't contain a decimal point, it will be parsed as a
     *     C int32_t (range: -2147483648 to 2147483647) before being returned to the usermod.
     *     Overflows or underflows are truncated to the max/min value for an int32_t, and again truncated to the type
     *     used in the Usermod when reading the value from ArduinoJson.
     * - Pin values can be treated differently from an integer value by using the key name "pin"
     *   - "pin" can contain a single or array of integer values
     *   - On the Usermod Settings page there is simple checking for pin conflicts and warnings for special pins
     *     - Red color indicates a conflict.  Yellow color indicates a pin with a warning (e.g. an input-only pin)
     *   - Tip: use int8_t to store the pin value in the Usermod, so a -1 value (pin not set) can be used
     *
     * See usermod_v2_auto_save.h for an example that saves Flash space by reusing ArduinoJson key name strings
     * 
     * If you need a dedicated settings page with custom layout for your Usermod, that takes a lot more work.  
     * You will have to add the setting to the HTML, xml.cpp and set.cpp manually.
     * See the WLED Soundreactive fork (code and wiki) for reference.  https://github.com/atuline/WLED
     * 
     * I highly recommend checking out the basics of ArduinoJson serialization and deserialization in order to use custom settings!
     */
    void addToConfig(JsonObject& root) override
    {
      JsonObject top = root.createNestedObject(FPSTR(_name));
      top[FPSTR(_enabled)] = enabled;
      top[FPSTR(_addPalettes)] = addPalettes;

#ifdef ARDUINO_ARCH_ESP32
    #if defined(AR_ANALOG_MIC_SUPPORTED)  // analog mic: legacy ADC-over-I2S on IDF v4, ADC continuous driver on IDF v5/v6
      JsonObject amic = top.createNestedObject(FPSTR(_analogmic));
      amic["pin"] = audioPin;
    #endif

      JsonObject dmic = top.createNestedObject(FPSTR(_digitalmic));
      dmic["type"] = dmType;
      JsonArray pinArray = dmic.createNestedArray("pin");
      pinArray.add(i2ssdPin);
      pinArray.add(i2swsPin);
      pinArray.add(i2sckPin);
      pinArray.add(mclkPin);

      JsonObject cfg = top.createNestedObject(FPSTR(_config));
      cfg[F("squelch")] = soundSquelch;
      cfg[F("gain")] = sampleGain;
      cfg[F("AGC")] = soundAgc;

      JsonObject freqScale = top.createNestedObject(FPSTR(_frequency));
      freqScale[F("scale")] = FFTScalingMode;
#endif

      JsonObject dynLim = top.createNestedObject(FPSTR(_dynamics));
      dynLim[F("limiter")] = limiterOn;
      dynLim[F("rise")] = attackTime;
      dynLim[F("fall")] = decayTime;

      JsonObject sync = top.createNestedObject("sync");
      sync["port"] = audioSyncPort;
      sync["mode"] = audioSyncEnabled;
    }


    /*
     * readFromConfig() can be used to read back the custom settings you added with addToConfig().
     * This is called by WLED when settings are loaded (currently this only happens immediately after boot, or after saving on the Usermod Settings page)
     * 
     * readFromConfig() is called BEFORE setup(). This means you can use your persistent values in setup() (e.g. pin assignments, buffer sizes),
     * but also that if you want to write persistent values to a dynamic buffer, you'd need to allocate it here instead of in setup.
     * If you don't know what that is, don't fret. It most likely doesn't affect your use case :)
     * 
     * Return true in case the config values returned from Usermod Settings were complete, or false if you'd like WLED to save your defaults to disk (so any missing values are editable in Usermod Settings)
     * 
     * getJsonValue() returns false if the value is missing, or copies the value into the variable provided and returns true if the value is present
     * The configComplete variable is true only if the "exampleUsermod" object and all values are present.  If any values are missing, WLED will know to call addToConfig() to save them
     * 
     * This function is guaranteed to be called on boot, but could also be called every time settings are updated
     */
    bool readFromConfig(JsonObject& root) override
    {
      JsonObject top = root[FPSTR(_name)];
      bool configComplete = !top.isNull();
      bool oldEnabled = enabled;
      auto oldSyncMode = audioSyncEnabled;
      auto oldSyncPort = audioSyncPort;
      bool oldAddPalettes = addPalettes;
    #ifdef ARDUINO_ARCH_ESP32
      auto oldDMType = dmType;
      auto oldAudioPin = audioPin;
      auto oldI2SsdPin = i2ssdPin;
      auto oldI2swsPin = i2swsPin;
      auto oldI2SckPin = i2sckPin;
      auto oldI2SmclkPin = mclkPin;
    #endif

      configComplete &= getJsonValue(top[FPSTR(_enabled)], enabled);
      configComplete &= getJsonValue(top[FPSTR(_addPalettes)], addPalettes);

#ifdef ARDUINO_ARCH_ESP32
    #if defined(AR_ANALOG_MIC_SUPPORTED)  // analog mic: legacy ADC-over-I2S on IDF v4, ADC continuous driver on IDF v5/v6
      configComplete &= getJsonValue(top[FPSTR(_analogmic)]["pin"], audioPin);
    #else
      audioPin = -1; // MCU does not support analog mic
    #endif

      configComplete &= getJsonValue(top[FPSTR(_digitalmic)]["type"],   dmType);
    #ifdef LUMI_G01
      // G01 has an analog MEMS mic on GPIO4 only; older app versions wrote
      // digitalmic.type=4 (ES7210, C01) which left the mic dead. Self-heal.
      if (dmType != 0) {
        lumiLogf("[LumiAudio] G01 analog mic: ignoring digitalmic.type=%u, forcing type=0 pin=4\n", dmType);
        dmType = 0;
      }
      audioPin = 4;
    #endif
    #if defined(AR_ES7210)
      // C01: ES7210 is the only mic. Force the type, but initialise it
      // lazily only while the device-microphone source is selected.
      if (dmType != 4) {
        lumiLogf("[LumiAudio] ES7210 mic: ignoring digitalmic.type=%u, forcing type=4\n", dmType);
        dmType = 4;
      }
    #endif
    #if !defined(AR_ANALOG_MIC_SUPPORTED)  // no analog mic support on this MCU / IDF version
      if (dmType == 0) dmType = SR_DMTYPE;   // MCU does not support analog
    #endif
    #if !defined(CONFIG_IDF_TARGET_ESP32) && !defined(CONFIG_IDF_TARGET_ESP32S3)  // PDM is only supported on S3 and classic esp32
      if (dmType == 5) dmType = SR_DMTYPE;   // MCU does not support PDM
    #endif

      configComplete &= getJsonValue(top[FPSTR(_digitalmic)]["pin"][0], i2ssdPin);
      configComplete &= getJsonValue(top[FPSTR(_digitalmic)]["pin"][1], i2swsPin);
      configComplete &= getJsonValue(top[FPSTR(_digitalmic)]["pin"][2], i2sckPin);
      configComplete &= getJsonValue(top[FPSTR(_digitalmic)]["pin"][3], mclkPin);

      configComplete &= getJsonValue(top[FPSTR(_config)][F("squelch")], soundSquelch);
    #ifdef LUMI_G01
      // Analog MEMS amplitude is far below ES7210 digital levels; the
      // default squelch=10 gated ambient sound out after a few seconds.
      if (soundSquelch > 4) soundSquelch = 4;
    #endif
      configComplete &= getJsonValue(top[FPSTR(_config)][F("gain")],    sampleGain);
      configComplete &= getJsonValue(top[FPSTR(_config)][F("AGC")],     soundAgc);

      configComplete &= getJsonValue(top[FPSTR(_frequency)][F("scale")], FFTScalingMode);

      configComplete &= getJsonValue(top[FPSTR(_dynamics)][F("limiter")], limiterOn);
      configComplete &= getJsonValue(top[FPSTR(_dynamics)][F("rise")],  attackTime);
      configComplete &= getJsonValue(top[FPSTR(_dynamics)][F("fall")],  decayTime);
#endif
      configComplete &= getJsonValue(top["sync"]["port"], audioSyncPort);
      {
        bool syncModeReceived = getJsonValue(top["sync"]["mode"], audioSyncEnabled);
        configComplete &= syncModeReceived;
        // Only an actual value change is a new user selection. A full
        // config re-save that merely contains the same sync.mode must
        // not resurrect a mic that already gave up after 3 failures.
        // Event only: loop() owns micStartFailures and does the reset.
#ifdef ARDUINO_ARCH_ESP32
        if (syncModeReceived && oldSyncMode != audioSyncEnabled) pendingMicFailureReset = true;
#endif
      }

      if (initDone) {
        // add/remove custom/audioreactive palettes
        if ((oldAddPalettes && !addPalettes) || (oldAddPalettes && !enabled)) removeAudioPalettes();
        if ((addPalettes && !oldAddPalettes && enabled) || (addPalettes && !oldEnabled && enabled)) createAudioPalettes();
        // AI: below section was generated by an AI
        // Hot source switch without reboot: receive mode releases the
        // mic driver/DMA/FFT entirely; device-mic mode creates them on
        // entry. Type/pin changes restart only the local source.
        if (oldSyncMode != audioSyncEnabled || oldSyncPort != audioSyncPort) {
          lumiLogf("[LumiAudio] hot switch syncMode %u -> %u port %u\n",
                        oldSyncMode, audioSyncEnabled, audioSyncPort);
          if (enabled) connected();
        }
        #ifdef ARDUINO_ARCH_ESP32
        {
          bool micConfigChanged = (oldEnabled != enabled) || (oldDMType != dmType) ||
            (oldAudioPin != audioPin) || (oldI2SsdPin != i2ssdPin) ||
            (oldI2swsPin != i2swsPin) || (oldI2SckPin != i2sckPin) ||
            (oldI2SmclkPin != mclkPin);
          // Do not start/stop drivers on the async_tcp task: flag it
          // and let loop()'s reconcile do the transition.
          if (micConfigChanged) pendingMicReconfigure = true;
        }
        #endif
        // AI: end
      } // else setup() will create palettes
      return configComplete;
    }


    void appendConfigData(Print& uiScript) override
    {
      uiScript.print(F("ux='AudioReactive';"));         // ux = shortcut for Audioreactive - fingers crossed that "ux" isn't already used as JS var, html post parameter or css style
#ifdef ARDUINO_ARCH_ESP32
      uiScript.print(F("uxp=ux+':digitalmic:pin[]';")); // uxp = shortcut for AudioReactive:digitalmic:pin[]
      uiScript.print(F("dd=addDropdown(ux,'digitalmic:type');"));
    #if defined(AR_ANALOG_MIC_SUPPORTED)  // analog mic: legacy ADC-over-I2S on IDF v4, ADC continuous driver on IDF v5/v6
      uiScript.print(F("addOption(dd,'Generic Analog',0);"));
    #endif
      uiScript.print(F("addOption(dd,'Generic I2S',1);"));
      uiScript.print(F("addOption(dd,'ES7243',2);"));
      uiScript.print(F("addOption(dd,'SPH0654',3);"));
      uiScript.print(F("addOption(dd,'Generic I2S with Mclk',4);"));
    #if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S3)  // PDM is only supported on S3 and classic esp32
      uiScript.print(F("addOption(dd,'Generic PDM',5);"));
    #endif
    uiScript.print(F("addOption(dd,'ES8388',6);"));
      uiScript.print(F("addOption(dd,'None - network receive only',"));
      uiScript.print(SR_DMTYPE_NETWORK_ONLY);
      uiScript.print(F(");"));
    
      uiScript.print(F("dd=addDropdown(ux,'config:AGC');"));
      uiScript.print(F("addOption(dd,'Off',0);"));
      uiScript.print(F("addOption(dd,'Normal',1);"));
      uiScript.print(F("addOption(dd,'Vivid',2);"));
      uiScript.print(F("addOption(dd,'Lazy',3);"));

      uiScript.print(F("dd=addDropdown(ux,'dynamics:limiter');"));
      uiScript.print(F("addOption(dd,'Off',0);"));
      uiScript.print(F("addOption(dd,'On',1);"));
      uiScript.print(F("addInfo(ux+':dynamics:limiter',0,' On ');"));  // 0 is field type, 1 is actual field
      uiScript.print(F("addInfo(ux+':dynamics:rise',1,'ms <i>(&#x266A; effects only)</i>');"));
      uiScript.print(F("addInfo(ux+':dynamics:fall',1,'ms <i>(&#x266A; effects only)</i>');"));

      uiScript.print(F("dd=addDropdown(ux,'frequency:scale');"));
      uiScript.print(F("addOption(dd,'None',0);"));
      uiScript.print(F("addOption(dd,'Linear (Amplitude)',2);"));
      uiScript.print(F("addOption(dd,'Square Root (Energy)',3);"));
      uiScript.print(F("addOption(dd,'Logarithmic (Loudness)',1);"));
#endif

      uiScript.print(F("dd=addDropdown(ux,'sync:mode');"));
      uiScript.print(F("addOption(dd,'Off',0);"));
#ifdef ARDUINO_ARCH_ESP32
      uiScript.print(F("addOption(dd,'Send',1);"));
#endif
      uiScript.print(F("addOption(dd,'Receive',2);"));
#ifdef ARDUINO_ARCH_ESP32
      uiScript.print(F("addInfo(ux+':digitalmic:type',1,'<i>requires reboot!</i>');"));  // 0 is field type, 1 is actual field
      uiScript.print(F("addInfo(uxp,0,'<i>sd/data/dout</i>','I2S SD');"));
      uiScript.print(F("addInfo(uxp,1,'<i>ws/clk/lrck</i>','I2S WS');"));
      uiScript.print(F("addInfo(uxp,2,'<i>sck/bclk</i>','I2S SCK');"));
      #if defined(CONFIG_IDF_TARGET_ESP32)
        uiScript.print(F("addInfo(uxp,3,'<i>only use -1, 0, 1 or 3</i>','I2S MCLK');"));
      #else
        uiScript.print(F("addInfo(uxp,3,'<i>master clock</i>','I2S MCLK');"));
      #endif
#endif
    }


    /*
     * handleOverlayDraw() is called just before every show() (LED strip update frame) after effects have set the colors.
     * Use this to blank out some LEDs or set them to a different color regardless of the set effect mode.
     * Commonly used for custom clocks (Cronixie, 7 segment)
     */
    //void handleOverlayDraw() override
    //{
      //strip.setPixelColor(0, RGBW32(0,0,0,0)) // set the first pixel to black
    //}

   
    /*
     * getId() allows you to optionally give your V2 usermod an unique ID (please define it in const.h!).
     * This could be used in the future for the system to determine whether your usermod is installed.
     */
    uint16_t getId() override
    {
      return USERMOD_ID_AUDIOREACTIVE;
    }
};

void AudioReactive::removeAudioPalettes(void) {
  DEBUG_PRINTLN(F("Removing audio palettes."));
  palettes -= (int8_t)removeUsermodPalettes(_name);
  if (palettes < 0) palettes = 0; // safeguard
}

void AudioReactive::createAudioPalettes(void) {
  if (palettes) return;
  DEBUG_PRINTLN(F("Adding audio palettes."));
  static const char *const palNames[MAX_PALETTES] PROGMEM = {_palName0, _palName1, _palName2};
  for (int i=0; i<MAX_PALETTES; i++) {
    if (usermodPalettes.size() < WLED_MAX_USERMOD_PALETTES) {
      usermodPalettes.push_back({CRGBPalette16(CRGB(BLACK)), _name, (uint8_t)i, palNames[i]}); // start black, filled each loop by fillAudioPalettes()
      palettes++;
      DEBUG_PRINTLN(palettes);
    } else break;
  }
}

// credit @netmindz ar palette, adapted for usermod @blazoncek
CRGB AudioReactive::getCRGBForBand(int x, int pal) {
  CRGB value;
  CHSV hsv;
  int b;
  switch (pal) {
    case 2:
      b = map(x, 0, 255, 0, NUM_GEQ_CHANNELS/2); // convert palette position to lower half of freq band
      hsv = CHSV(fftResult[b], 255, x);
      value = hsv;  // convert to R,G,B
      break;
    case 1:
      b = map(x, 1, 255, 0, 10); // convert palette position to lower half of freq band
      hsv = CHSV(fftResult[b], 255, map(fftResult[b], 0, 255, 30, 255));  // pick hue
      value = hsv;  // convert to R,G,B
      break;
    default:
      if (x == 1) {
        value = CRGB(fftResult[10]/2, fftResult[4]/2, fftResult[0]/2);
      } else if(x == 255) {
        value = CRGB(fftResult[10]/2, fftResult[0]/2, fftResult[4]/2);
      } else {
        value = CRGB(fftResult[0]/2, fftResult[4]/2, fftResult[10]/2);
      }
      break;
  }
  return value;
}

void AudioReactive::fillAudioPalettes() {
  if (!palettes) return;
  // Scan by name pointer identity to find the palettes we added, palIndex = 0/1/2... selects the getCRGBForBand variant, matching how the entries were created.
  for (auto &ump : usermodPalettes) {
    if (ump.name != _name) continue;
    const int pal = ump.palIndex;
    uint8_t tcp[16];  // Needs to be 4 times however many colors are being used.
                      // 3 colors = 12, 4 colors = 16, etc.

    tcp[0] = 0;  // anchor of first color - must be zero
    tcp[1] = 0;
    tcp[2] = 0;
    tcp[3] = 0;

    CRGB rgb = getCRGBForBand(1, pal);
    tcp[4] = 1;  // anchor of first color
    tcp[5] = rgb.r;
    tcp[6] = rgb.g;
    tcp[7] = rgb.b;

    rgb = getCRGBForBand(128, pal);
    tcp[8] = 128;
    tcp[9] = rgb.r;
    tcp[10] = rgb.g;
    tcp[11] = rgb.b;

    rgb = getCRGBForBand(255, pal);
    tcp[12] = 255;  // anchor of last color - must be 255
    tcp[13] = rgb.r;
    tcp[14] = rgb.g;
    tcp[15] = rgb.b;

    ump.palette.loadDynamicGradientPalette(tcp);
  }
}

// strings to reduce flash memory usage (used more than twice)
const char AudioReactive::_name[]       PROGMEM = "AudioReactive";
const char AudioReactive::_enabled[]    PROGMEM = "enabled";
const char AudioReactive::_config[]     PROGMEM = "config";
const char AudioReactive::_dynamics[]   PROGMEM = "dynamics";
const char AudioReactive::_frequency[]  PROGMEM = "frequency";
const char AudioReactive::_inputLvl[]   PROGMEM = "inputLevel";
#if defined(AR_ANALOG_MIC_SUPPORTED)  // analog mic: legacy ADC-over-I2S on IDF v4, ADC continuous driver on IDF v5/v6
const char AudioReactive::_analogmic[]  PROGMEM = "analogmic";
#endif
const char AudioReactive::_digitalmic[] PROGMEM = "digitalmic";
const char AudioReactive::_addPalettes[]          PROGMEM = "add-palettes";
const char AudioReactive::_palName0[]              PROGMEM = "Ratio";
const char AudioReactive::_palName1[]              PROGMEM = "Hue";
const char AudioReactive::_palName2[]              PROGMEM = "Spectrum";
const char AudioReactive::UDP_SYNC_HEADER[]    PROGMEM = "00002"; // new sync header version, as format no longer compatible with previous structure
const char AudioReactive::UDP_SYNC_HEADER_v1[] PROGMEM = "00001"; // old sync header version - need to add backwards-compatibility feature

static AudioReactive ar_module;
REGISTER_USERMOD(ar_module);
