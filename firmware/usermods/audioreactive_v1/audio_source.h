#pragma once
#ifdef ARDUINO_ARCH_ESP32
#include "wled.h"

#if ESP_IDF_VERSION_MAJOR >= 5
#include <driver/i2s_std.h>
#include <driver/i2s_pdm.h>
#if defined(CONFIG_IDF_TARGET_ESP32)
#include <soc/i2s_reg.h>  // needed for SPH0645 timing workaround (classic ESP32 only)
#endif

#else
#include <driver/i2s.h>
#if defined(CONFIG_IDF_TARGET_ESP32) && (ESP_IDF_VERSION_MAJOR < 5)
#include <driver/adc.h>  // legacy ADC driver causes bootloops in V5
#endif
#include <soc/i2s_reg.h>  // needed for SPH0465 timing workaround (classic ESP32)
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)
#if defined(CONFIG_IDF_TARGET_ESP32) && (ESP_IDF_VERSION_MAJOR < 5)
#include <driver/adc_deprecated.h>  // legacy ADC driver is not available any more in esp-idf V5.x.y
#include <driver/adc_types_deprecated.h>
#endif
#endif
#endif


#ifndef I2S_PIN_NO_CHANGE
#define I2S_PIN_NO_CHANGE (-1)  // common "pin unused" marker (not defined in IDF V5 driver so define it here)
#endif

// IDF V5 renamed the PDM RX slot config macro (raw PDM format support) - map back to the classic name
#if (ESP_IDF_VERSION_MAJOR >= 5) && !defined(I2S_PDM_RX_SLOT_DEFAULT_CONFIG) && defined(I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG)
#define I2S_PDM_RX_SLOT_DEFAULT_CONFIG I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG
#endif

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)
// type of i2s_config_t.SampleRate was changed from "int" to "unsigned" in IDF 4.4.x
// also matches i2s_std_clk_config_t.sample_rate_hz of the IDF V5 driver
#define SRate_t uint32_t
#else
#define SRate_t int
#endif

// analog microphone support
#if defined(CONFIG_IDF_TARGET_ESP32) && (ESP_IDF_VERSION_MAJOR < 5)
#define AR_ANALOG_MIC_I2S_ADC          // legacy ADC-over-I2S (classic ESP32, IDF v4 only)
#endif
#if (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)) && defined(SOC_ADC_SUPPORTED)
#define AR_ANALOG_MIC_ADC_CONTINUOUS   // ADC manager is used to take care of continuous DMA ADC sampling, compatible with analogRead()
#endif
#if defined(AR_ANALOG_MIC_I2S_ADC) || defined(AR_ANALOG_MIC_ADC_CONTINUOUS)
#define AR_ANALOG_MIC_SUPPORTED
#endif

// see https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/hw-reference/chip-series-comparison.html#related-documents
// and https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/i2s.html#overview-of-all-modes
#if defined(CONFIG_IDF_TARGET_ESP32C2) || defined(CONFIG_IDF_TARGET_ESP32C61) || defined(CONFIG_IDF_TARGET_ESP32H2) || defined(ESP8266) || defined(ESP8265)
  // there are two things in these MCUs that could lead to problems with audio processing:
  // * no floating point hardware (FPU) support - FFT uses float calculations. If done in software, a strong slow-down can be expected (between 8x and 20x)
  // * single core, so FFT task might slow down other things like LED updates
  #if !defined(SOC_I2S_NUM) || (SOC_I2S_NUM < 1)
  #error This audio reactive usermod does not support your MCU yet.
  #else
  #warning This audio reactive usermod does not support your MCU yet.
  #endif
#endif

/* ToDo: remove. ES7243 is controlled via compiler defines
   Until this configuration is moved to the webinterface
*/

// if you have problems to get your microphone work on the left channel, uncomment the following line
//#define I2S_USE_RIGHT_CHANNEL    // (experimental) define this to use right channel (digital mics only)

// IDF v4.x only: Uncomment the line below to utilize ADC1 _exclusively_ for I2S sound input.
// benefit: analog mic inputs will be sampled contiously -> better response times and less "glitches"
// WARNING: this option WILL lock-up your device in case that any other analogRead() operation is performed; 
//          for example if you want to read "analog buttons"
//#define I2S_GRAB_ADC1_COMPLETELY // (experimental) continuously sample analog ADC microphone. WARNING will cause analogRead() lock-up
// note: IDF V5 has the ADC manager that allows to "grab ADC1 completely" without loosing the ability for single shot analogRead()

// data type requested from the I2S driver - currently we always use 32bit
//#define I2S_USE_16BIT_SAMPLES   // (experimental) define this to request 16bit - more efficient but possibly less compatible

#ifdef I2S_USE_16BIT_SAMPLES
#define I2S_datatype int16_t
#define I2S_unsigned_datatype uint16_t
#undef  I2S_SAMPLE_DOWNSCALE_TO_16BIT
#else
#define I2S_datatype int32_t
#define I2S_unsigned_datatype uint32_t
#define I2S_SAMPLE_DOWNSCALE_TO_16BIT
#endif

#if ESP_IDF_VERSION_MAJOR < 5
// legacy driver constants (IDF v4.x only)
#ifdef I2S_USE_16BIT_SAMPLES
#define I2S_SAMPLE_RESOLUTION I2S_BITS_PER_SAMPLE_16BIT
#define I2S_data_size I2S_BITS_PER_CHAN_16BIT
#else
#define I2S_SAMPLE_RESOLUTION I2S_BITS_PER_SAMPLE_32BIT
//#define I2S_SAMPLE_RESOLUTION I2S_BITS_PER_SAMPLE_24BIT
#define I2S_data_size I2S_BITS_PER_CHAN_32BIT
#endif
#endif

/* There are several (confusing) options  in IDF 4.4.x:
 * I2S_CHANNEL_FMT_RIGHT_LEFT, I2S_CHANNEL_FMT_ALL_RIGHT and I2S_CHANNEL_FMT_ALL_LEFT stands for stereo mode, which means two channels will transport different data.
 * I2S_CHANNEL_FMT_ONLY_RIGHT and I2S_CHANNEL_FMT_ONLY_LEFT they are mono mode, both channels will only transport same data.
 * I2S_CHANNEL_FMT_MULTIPLE means TDM channels, up to 16 channel will available, and they are stereo as default.
 * if you want to receive two channels, one is the actual data from microphone and another channel is suppose to receive 0, it's different data in two channels, you need to choose I2S_CHANNEL_FMT_RIGHT_LEFT in this case.
*/

#if ESP_IDF_VERSION_MAJOR < 5

#if (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)) && (ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(4, 5, 0))
// espressif bug: only_left has no sound, left and right are swapped 
// https://github.com/espressif/esp-idf/issues/9635  I2S mic not working since 4.4 (IDFGH-8138)
// https://github.com/espressif/esp-idf/issues/8538  I2S channel selection issue? (IDFGH-6918)
// https://github.com/espressif/esp-idf/issues/6625  I2S: left/right channels are swapped for read (IDFGH-4826)
#ifdef I2S_USE_RIGHT_CHANNEL
#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_LEFT
#define I2S_MIC_CHANNEL_TEXT "right channel only (work-around swapped channel bug in IDF 4.4)."
#define I2S_PDM_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_RIGHT
#define I2S_PDM_MIC_CHANNEL_TEXT "right channel only"
#else
//#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_ALL_LEFT
//#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_RIGHT_LEFT
#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_RIGHT
#define I2S_MIC_CHANNEL_TEXT "left channel only (work-around swapped channel bug in IDF 4.4)."
#define I2S_PDM_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_LEFT
#define I2S_PDM_MIC_CHANNEL_TEXT "left channel only."
#endif

#else
// not swapped
#ifdef I2S_USE_RIGHT_CHANNEL
#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_RIGHT
#define I2S_MIC_CHANNEL_TEXT "right channel only."
#else
#define I2S_MIC_CHANNEL I2S_CHANNEL_FMT_ONLY_LEFT
#define I2S_MIC_CHANNEL_TEXT "left channel only."
#endif
#define I2S_PDM_MIC_CHANNEL I2S_MIC_CHANNEL
#define I2S_PDM_MIC_CHANNEL_TEXT I2S_MIC_CHANNEL_TEXT

#endif

#else // ESP_IDF_VERSION_MAJOR >= 5 - I2S driver channel selection is done via slot mask (no swapped-channel bug in V5)

#ifdef I2S_USE_RIGHT_CHANNEL
#define AR_MIC_SLOT_MASK I2S_STD_SLOT_RIGHT
#define I2S_MIC_CHANNEL_TEXT "right channel only."
#else
#define AR_MIC_SLOT_MASK I2S_STD_SLOT_LEFT
#define I2S_MIC_CHANNEL_TEXT "left channel only."
#endif
#define I2S_PDM_MIC_CHANNEL_TEXT I2S_MIC_CHANNEL_TEXT

#endif // ESP_IDF_VERSION_MAJOR


/* Interface class
   AudioSource serves as base class for all microphone types
   This enables accessing all microphones with one single interface
   which simplifies the caller code
*/
class AudioSource {
  public:
    /* All public methods are virtual, so they can be overridden
       Everything but the destructor is also removed, to make sure each mic
       Implementation provides its version of this function
    */
    virtual ~AudioSource() {};

    /* Initialize
       This function needs to take care of anything that needs to be done
       before samples can be obtained from the microphone.
    */
    virtual void initialize(int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE) = 0;

    /* Deinitialize
       Release all resources and deactivate any functionality that is used
       by this microphone
    */
    virtual bool deinitialize(uint32_t timeoutMs = 100) = 0; // false = release failed, caller keeps ownership and retries; timeoutMs bounds lock waits (OTA budget)

    /* getSamples
       Read num_samples from the microphone, and store them in the provided
       buffer
    */
    virtual void getSamples(FFTsampleType *buffer, uint16_t num_samples) = 0;

    /* check if the audio source driver was initialized successfully */
    virtual bool isInitialized(void) {return(_initialized);}

    /* runtime health: initialized AND still producing samples.
       A driver that died mid-run (ADC recycle failure) must not look
       healthy forever while the lifecycle state stays RUNNING. */
    virtual bool isHealthy(void) const {return(_initialized);}

    /* identify Audiosource type - I2S-ADC or I2S-digital */
    typedef enum{Type_unknown=0, Type_I2SAdc=1, Type_I2SDigital=2} AudioSourceType;  // note: Type_I2SAdc also covers the ADC-continuous source (IDF v5/v6), TODO: should be renamed to Type_Analog
    virtual AudioSourceType getType(void) {return(Type_I2SDigital);}               // default is "I2S digital source" - ADC type overrides this method
 
  protected:
    /* Post-process audio sample - currently on needed for I2SAdcSource*/
    virtual I2S_datatype postProcessSample(I2S_datatype sample_in) {return(sample_in);}   // default method can be overriden by instances (ADC) that need sample postprocessing

    // Private constructor, to make sure it is not callable except from derived classes
    AudioSource(SRate_t sampleRate, int blockSize, float sampleScale) :
      _sampleRate(sampleRate),
      _blockSize(blockSize),
      _initialized(false),
      _sampleScale(sampleScale)
    {};

    SRate_t _sampleRate;            // Microphone sampling rate
    int _blockSize;                 // I2S block size
    bool _initialized;              // Gets set to true if initialization is successful
    float _sampleScale;             // pre-scaling factor for I2S samples
};

/* Basic I2S microphone source
   All functions are marked virtual, so derived classes can replace them
*/
class I2SSource : public AudioSource {
  public:
    I2SSource(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      AudioSource(sampleRate, blockSize, sampleScale) {
#if ESP_IDF_VERSION_MAJOR >= 5
  #ifdef I2S_USE_16BIT_SAMPLES
      _dataBitWidth = I2S_DATA_BIT_WIDTH_16BIT;
  #else
      _dataBitWidth = I2S_DATA_BIT_WIDTH_32BIT;
  #endif
#else
      // legacy I2S driver (IDF v4.x)
      _config = {
        .mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = _sampleRate,
        .bits_per_sample = I2S_SAMPLE_RESOLUTION,
        .channel_format = I2S_MIC_CHANNEL,
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 2, 0)
        .communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_STAND_I2S),
        //.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL2,
        .dma_buf_count = 8,
        .dma_buf_len = _blockSize,
        .use_apll = 0,
        .bits_per_chan = I2S_data_size,
#else
        .communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_I2S | I2S_COMM_FORMAT_I2S_MSB),
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = _blockSize,
        .use_apll = false
#endif
      };
#endif
    }

    virtual void initialize(int8_t i2swsPin = I2S_PIN_NO_CHANGE, int8_t i2ssdPin = I2S_PIN_NO_CHANGE, int8_t i2sckPin = I2S_PIN_NO_CHANGE, int8_t mclkPin = I2S_PIN_NO_CHANGE) {
      DEBUGSR_PRINTLN(F("I2SSource:: initialize()."));
      // AI: record pins before allocation so a partial failure can be
      // rolled back by deinitialize() during lazy start/stop cycles.
#if ESP_IDF_VERSION_MAJOR >= 5
      _wsPin = i2swsPin; _sdPin = i2ssdPin; _ckPin = i2sckPin; _mclkPin = mclkPin;
#endif
      if (i2swsPin != I2S_PIN_NO_CHANGE && i2ssdPin != I2S_PIN_NO_CHANGE) {
        if (!PinManager::allocatePin(i2swsPin, true, PinOwner::UM_Audioreactive) ||
            !PinManager::allocatePin(i2ssdPin, false, PinOwner::UM_Audioreactive)) { // #206
          DEBUGSR_PRINTF("\nAR: Failed to allocate I2S pins: ws=%d, sd=%d\n",  i2swsPin, i2ssdPin);
          deinitialize(); // roll back whichever pin was allocated
          return;
        }
      }

      // i2ssckPin needs special treatment, since it might be unused on PDM mics
      if (i2sckPin != I2S_PIN_NO_CHANGE) {
        if (!PinManager::allocatePin(i2sckPin, true, PinOwner::UM_Audioreactive)) {
          DEBUGSR_PRINTF("\nAR: Failed to allocate I2S pins: sck=%d\n",  i2sckPin);
          deinitialize();
          return;
        }
      }

      // Reserve the master clock pin if provided
      if (mclkPin != I2S_PIN_NO_CHANGE) {
        if(!PinManager::allocatePin(mclkPin, true, PinOwner::UM_Audioreactive)) { 
          DEBUGSR_PRINTF("\nAR: Failed to allocate I2S pin: MCLK=%d\n",  mclkPin);
          deinitialize();
          return;
        }
      }

#if ESP_IDF_VERSION_MAJOR >= 5
      _wsPin = i2swsPin; _sdPin = i2ssdPin; _ckPin = i2sckPin; _mclkPin = mclkPin;

      bool usePDM = false;
      if (i2sckPin == I2S_PIN_NO_CHANGE) {
        // This is an I2S PDM microphone, these microphones only use a clock and
        // data line, to make it simpler to debug, use the WS pin as CLK and SD pin as DATA
        // TODO: see the note below for V4 drivers: do the issues for S3 and C3 persist in V5 or is was there a fix / workaround?
              // also check which ICs have SOC_I2S_SUPPORTS_PDM_RX defined (C6 does not)
#if defined(SOC_I2S_SUPPORTS_PDM_RX)
        usePDM = true;
#else
        #warning this MCU does not support PDM microphones
        DEBUGSR_PRINTLN(F("AR: PDM microphone requested, but this MCU does not support PDM RX."));
        deinitialize();
        return;
#endif
      }

      // aPLL clock source improves sampling quality (only on MCUs that have one, and only when a MCLK pin is used)
      bool wantAPLL = false;
      if (mclkPin != I2S_PIN_NO_CHANGE) {
        #if !defined(WLED_USE_ETHERNET)  // fix for #5391 aPLL resource conflict - aPLL is needed for ethernet boards with internal RMII clock
        wantAPLL = true;
        #endif
        #if !defined(SOC_I2S_SUPPORTS_APLL)
        // S3: not supported; S2: supported; C3: not supported
        wantAPLL = false; // APLL not supported on this MCU
        #endif
        #if defined(CONFIG_IDF_TARGET_ESP32)
        if (ESP.getChipRevision() == 0) wantAPLL = false; // APLL is broken on ESP32 revision 0
        #endif
      }

      i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER); // note: I2S_NUM_AUTO might fail on some targets (AI warned about it, might not be true), V4 uses I2S_NUM_0 unconditionally
      chan_cfg.dma_desc_num  = 8;           // matches legacy dma_buf_count
      chan_cfg.dma_frame_num = _blockSize;  // matches legacy dma_buf_len
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 1, 0)
      chan_cfg.intr_priority = 2;           // matches legacy ESP_INTR_FLAG_LEVEL2
#endif
      esp_err_t err = i2s_new_channel(&chan_cfg, nullptr, &_rx_handle);  // RX only channel
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to allocate I2S channel: %d\n", err);
        deinitialize(); // release pins allocated above
        return;
      }

      if (usePDM) {
#if defined(SOC_I2S_SUPPORTS_PDM_RX)
        i2s_pdm_rx_config_t pdm_cfg = {
          .clk_cfg  = I2S_PDM_RX_CLK_DEFAULT_CONFIG(_sampleRate),       // note: no aPLL for PDM (fix for #5391)
          .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO), // PDM RX always delivers 16bit PCM
          .gpio_cfg = {
            .clk = (gpio_num_t)i2swsPin,   // legacy driver used the WS pin as PDM clock
            .din = (gpio_num_t)i2ssdPin,   // single data line (din is a union with dins[] in the driver)
            .invert_flags = { .clk_inv = false },
          },
        };
        err = i2s_channel_init_pdm_rx_mode(_rx_handle, &pdm_cfg);
        _bytesPerSample = 2;
#endif
      } else {
        i2s_std_clk_config_t clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(_sampleRate);
        clk_cfg.mclk_multiple = _mclkMultiple;   // ES8388 uses 256, ES7210 uses 512
#if defined(SOC_I2S_SUPPORTS_APLL)
        if (wantAPLL) clk_cfg.clk_src = I2S_CLK_SRC_APLL;
#endif
        i2s_std_slot_config_t slot_cfg;
        if (_useMSBFormat) slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(_dataBitWidth, I2S_SLOT_MODE_MONO);     // MSB format mics (SPH0645)  note: the "narrowing conversion" error still compiles fine
        else               slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(_dataBitWidth, I2S_SLOT_MODE_MONO); // standard I2S mics
        slot_cfg.slot_mask = _slotMask;                    // left / right channel selection
        i2s_std_config_t std_cfg = {
          .clk_cfg  = clk_cfg,
          .slot_cfg = slot_cfg,
          .gpio_cfg = {
            .mclk = (mclkPin == I2S_PIN_NO_CHANGE) ? I2S_GPIO_UNUSED : (gpio_num_t)mclkPin,  // "classic" ESP32 supports MCK on GPIO0/GPIO1/GPIO3 only
            .bclk = (gpio_num_t)i2sckPin,
            .ws   = (gpio_num_t)i2swsPin,
            .dout = I2S_GPIO_UNUSED,
            .din  = (gpio_num_t)i2ssdPin,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
          },
        };
        err = i2s_channel_init_std_mode(_rx_handle, &std_cfg);
        _bytesPerSample = (_dataBitWidth == I2S_DATA_BIT_WIDTH_32BIT) ? 4 : 2;
      }
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to configure I2S channel: %d\n", err);
        if (i2s_del_channel(_rx_handle) == ESP_OK) _rx_handle = nullptr;
        deinitialize(); // retries disable/delete if the channel survived
        return;
      }

      err = i2s_channel_enable(_rx_handle);
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to enable I2S channel: %d\n", err);
        if (i2s_del_channel(_rx_handle) == ESP_OK) _rx_handle = nullptr;
        deinitialize(); // retries disable/delete if the channel survived
        return;
      }

      DEBUGSR_PRINTF("AR: I2S driver %s aPLL.\n", wantAPLL ? "uses":"without");
      DEBUGSR_PRINTF("AR: %d bits, Sample scaling factor = %6.4f\n",  int(_bytesPerSample) * 8, _sampleScale);
      if (usePDM) {
          DEBUGSR_PRINTLN(F("AR: I2S driver installed in PDM MASTER mode."));
      } else { 
          DEBUGSR_PRINTLN(F("AR: I2S driver installed in MASTER mode."));
      }
      // Heap sample buffer: a 512-sample VLA on the 3592-byte FFT task
      // stack left almost no headroom. Allocated with the driver,
      // released in deinitialize() (lazy mic lifecycle).
      _rawBuf = (uint8_t*)malloc(512 * sizeof(int32_t));
      if (_rawBuf == nullptr) { deinitialize(); return; }
      _initialized = true;

#else // IDF V4
      if (i2sckPin == I2S_PIN_NO_CHANGE) {
        #if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 2, 0)
          #if !defined(SOC_I2S_SUPPORTS_PDM_RX)
          #warning this MCU does not support PDM microphones
          #endif
        #endif
        #if !defined(CONFIG_IDF_TARGET_ESP32S2) && !defined(CONFIG_IDF_TARGET_ESP32C3)
        // This is an I2S PDM microphone, these microphones only use a clock and
        // data line, to make it simpler to debug, use the WS pin as CLK and SD pin as DATA
        // example from espressif: https://github.com/espressif/esp-idf/blob/release/v4.4/examples/peripherals/i2s/i2s_audio_recorder_sdcard/main/i2s_recorder_main.c

        // note to self: PDM has known bugs on S3, and does not work on C3 
        //  * S3: PDM sample rate only at 50% of expected rate: https://github.com/espressif/esp-idf/issues/9893
        //  * S3: I2S PDM has very low amplitude: https://github.com/espressif/esp-idf/issues/8660
        //  * C3: does not support PDM to PCM input. SoC would allow PDM RX, but there is no hardware to directly convert to PCM so it will not work. https://github.com/espressif/esp-idf/issues/8796

        _config.mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_PDM); // Change mode to pdm if clock pin not provided. PDM is not supported on ESP32-S2. PDM RX not supported on ESP32-C3
        _config.channel_format =I2S_PDM_MIC_CHANNEL;                             // seems that PDM mono mode always uses left channel.
        _config.use_apll = false;                                                // don't use aPLL clock source (fix for #5391)
        #endif
      }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 2, 0)
      if (mclkPin != I2S_PIN_NO_CHANGE) {
        #if !defined(WLED_USE_ETHERNET)  // fix for #5391 aPLL resource conflict - aPLL is needed for ethernet boards with internal RMII clock
        _config.use_apll = true; // experimental - use aPLL clock source to improve sampling quality, and to avoid glitches.
        // //_config.fixed_mclk = 512 * _sampleRate;
        // //_config.fixed_mclk = 256 * _sampleRate;
        #endif
      }
      
      #if !defined(SOC_I2S_SUPPORTS_APLL)
        #warning this MCU does not have an APLL high accuracy clock for audio
        // S3: not supported; S2: supported; C3: not supported
        _config.use_apll = false; // APLL not supported on this MCU
      #endif
      #if defined(ARDUINO_ARCH_ESP32) && !defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(CONFIG_IDF_TARGET_ESP32S2) && !defined(CONFIG_IDF_TARGET_ESP32C3)
      if (ESP.getChipRevision() == 0) _config.use_apll = false; // APLL is broken on ESP32 revision 0
      #endif
#endif

      _mclkPin = mclkPin;
      if (mclkPin != I2S_PIN_NO_CHANGE) _routeMclk(mclkPin);

      _pinConfig = {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)
        .mck_io_num = mclkPin,            // "classic" ESP32 supports setting MCK on GPIO0/GPIO1/GPIO3 only. i2s_set_pin() will fail if wrong mck_io_num is provided.
#endif
        .bck_io_num = i2sckPin,
        .ws_io_num = i2swsPin,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = i2ssdPin
      };

      //DEBUGSR_PRINTF("[AR] I2S: SD=%d, WS=%d, SCK=%d, MCLK=%d\n", i2ssdPin, i2swsPin, i2sckPin, mclkPin);

      esp_err_t err = i2s_driver_install(I2S_NUM_0, &_config, 0, nullptr);
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to install i2s driver: %d\n", err);
        return;
      }

      DEBUGSR_PRINTF("AR: I2S#0 driver %s aPLL; fixed_mclk=%d.\n", _config.use_apll? "uses":"without", _config.fixed_mclk);
      DEBUGSR_PRINTF("AR: %d bits, Sample scaling factor = %6.4f\n",  _config.bits_per_sample, _sampleScale);
      if (_config.mode & I2S_MODE_PDM) {
          DEBUGSR_PRINTLN(F("AR: I2S#0 driver installed in PDM MASTER mode."));
      } else { 
          DEBUGSR_PRINTLN(F("AR: I2S#0 driver installed in MASTER mode."));
      }

      err = i2s_set_pin(I2S_NUM_0, &_pinConfig);
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to set i2s pin config: %d\n", err);
        i2s_driver_uninstall(I2S_NUM_0);  // uninstall already-installed driver
        return;
      }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 2, 0)
      err = i2s_set_clk(I2S_NUM_0, _sampleRate, I2S_SAMPLE_RESOLUTION, I2S_CHANNEL_MONO);  // set bit clocks. Also takes care of MCLK routing if needed.
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("AR: Failed to configure i2s clocks: %d\n", err);
        i2s_driver_uninstall(I2S_NUM_0);  // uninstall already-installed driver
        return;
      }
#endif
      _initialized = true;
#endif
    }

    virtual bool deinitialize(uint32_t timeoutMs = 100) override {
      (void)timeoutMs; // I2S disable/delete have no timeout parameter
      _initialized = false;
#if ESP_IDF_VERSION_MAJOR >= 5
      if (_rx_handle != nullptr) {
        esp_err_t err = i2s_channel_disable(_rx_handle);
        // INVALID_STATE = never enabled (partial init): safe to delete.
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
          DEBUGSR_PRINTF("AR: i2s_channel_disable failed: %d\n", err);
          return false; // keep handle + GPIO ownership, caller retries
        }
        err = i2s_del_channel(_rx_handle);
        if (err != ESP_OK) {
          DEBUGSR_PRINTF("AR: i2s_del_channel failed: %d\n", err);
          return false; // keep handle + GPIO ownership, caller retries
        }
        _rx_handle = nullptr;
      }
      free(_rawBuf); _rawBuf = nullptr;
      // release the pins (idempotent: lazy cycles may call this after
      // a failed initialise as well as after a successful one)
      if (_wsPin != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_wsPin, PinOwner::UM_Audioreactive);
      if (_sdPin != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_sdPin, PinOwner::UM_Audioreactive);
      if (_ckPin != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_ckPin, PinOwner::UM_Audioreactive);
      if (_mclkPin != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_mclkPin, PinOwner::UM_Audioreactive);
      _wsPin = _sdPin = _ckPin = _mclkPin = I2S_PIN_NO_CHANGE;
      return true;
#else
      free(_rawBuf); _rawBuf = nullptr;
      esp_err_t err = i2s_driver_uninstall(I2S_NUM_0);
      if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        DEBUGSR_PRINTF("Failed to uninstall i2s driver: %d\n", err);
        return false;
      }
      if (_pinConfig.ws_io_num   != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_pinConfig.ws_io_num,   PinOwner::UM_Audioreactive);
      if (_pinConfig.data_in_num != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_pinConfig.data_in_num, PinOwner::UM_Audioreactive);
      if (_pinConfig.bck_io_num  != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_pinConfig.bck_io_num,  PinOwner::UM_Audioreactive);
      // Release the master clock pin
      if (_mclkPin != I2S_PIN_NO_CHANGE) PinManager::deallocatePin(_mclkPin, PinOwner::UM_Audioreactive);
      return true;
#endif
    }

    virtual void getSamples(FFTsampleType *buffer, uint16_t num_samples) {
      if (_initialized) {
        esp_err_t err;
        size_t bytes_read = 0;        /* Counter variable to check if we actually got enough data */

#if ESP_IDF_VERSION_MAJOR >= 5
        const size_t bytes_wanted = (size_t)num_samples * _bytesPerSample;
        if (_rawBuf == nullptr || bytes_wanted > 512 * sizeof(int32_t)) return;
        uint8_t* rawBuf = _rawBuf; // heap buffer, not a VLA on the FFT stack
        // Bounded reads (50 ms) instead of portMAX_DELAY: if the codec
        // clock dies, the FFT task must still reach its stop check so
        // lazy shutdown cannot hang forever.
        size_t got_total = 0;
        err = ESP_OK;
        while (got_total < bytes_wanted) {
          size_t chunk = 0;
          err = i2s_channel_read(_rx_handle, rawBuf + got_total, bytes_wanted - got_total, &chunk, pdMS_TO_TICKS(50));
          got_total += chunk;
          if (err != ESP_OK || chunk == 0) break;
        }
        bytes_read = got_total;
        if (err != ESP_OK) {
          DEBUGSR_PRINTF("Failed to get samples: %d\n", err);
          return;
        }

        // For correct operation, we need to read exactly sizeof(samples) bytes from i2s
        if (bytes_read != bytes_wanted) {
          DEBUGSR_PRINTF("Failed to get enough samples: wanted: %d read: %d\n", bytes_wanted, bytes_read);
          return;
        }

        // Store samples in sample buffer
        for (int i = 0; i < num_samples; i++) {
          I2S_datatype newSample;
          if (_bytesPerSample == 4) newSample = ((const int32_t *)rawBuf)[i];
          else                      newSample = (I2S_datatype)((const int16_t *)rawBuf)[i];
          newSample = postProcessSample(newSample);  // perform postprocessing (needed for ADC samples)

#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
          float currSample = (_bytesPerSample == 4) ? ((float)newSample / 65536.0f) : (float)newSample;  // 32bit input -> 16bit, keeping lower 16bits as decimal places
          buffer[i] = currSample;
          buffer[i] *= _sampleScale;                               // scale samples
#else
          // note on sample scaling: scaling is only used for inputs with master clock and those are better suited for ESP32 or S3
          // execution speed is critical on single core MCUs
          int16_t currSample = (_bytesPerSample == 4) ? (int16_t)(newSample >> 16) : (int16_t)newSample;  // no sample scaling, just shift down to 16bit
          buffer[i] = currSample;
#endif
        }

#else // IDF V4
        I2S_datatype newSamples[num_samples]; /* Intermediary sample storage */

        err = i2s_read(I2S_NUM_0, (void *)newSamples, sizeof(newSamples), &bytes_read, pdMS_TO_TICKS(50)); // bounded: FFT task must reach its stop check
        if (err != ESP_OK) {
          DEBUGSR_PRINTF("Failed to get samples: %d\n", err);
          return;
        }

        // For correct operation, we need to read exactly sizeof(samples) bytes from i2s
        if (bytes_read != sizeof(newSamples)) {
          DEBUGSR_PRINTF("Failed to get enough samples: wanted: %d read: %d\n", sizeof(newSamples), bytes_read);
          return;
        }

        // Store samples in sample buffer
#if defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
        //constexpr int32_t FIXEDSHIFT = 8; // shift by 8 bits for fixed point math (no loss at 24bit input sample resolution)
        //int32_t intSampleScale = _sampleScale * (1<<FIXEDSHIFT); // _sampleScale <= 1.0f, shift for fixed point math
#endif

        for (int i = 0; i < num_samples; i++) {
          newSamples[i] = postProcessSample(newSamples[i]);  // perform postprocessing (needed for ADC samples)

#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
  #ifdef I2S_SAMPLE_DOWNSCALE_TO_16BIT
          float currSample = (float) newSamples[i] / 65536.0f;      // 32bit input -> 16bit; keeping lower 16bits as decimal places
  #else
          float currSample = (float) newSamples[i];                 // 16bit input -> use as-is
  #endif
          buffer[i] = currSample;
          buffer[i] *= _sampleScale;                               // scale samples
#else
  #ifdef I2S_SAMPLE_DOWNSCALE_TO_16BIT
          // note on sample scaling: scaling is only used for inputs with master clock and those are better suited for ESP32 or S3
          // execution speed is critical on single core MCUs
          //int32_t currSample = newSamples[i] >> FIXEDSHIFT;   // shift to avoid overlow in multiplication
          //currSample = (currSample * intSampleScale) >> 16;   // scale samples, shift down to 16bit
          int16_t currSample = newSamples[i] >> 16;           // no sample scaling, just shift down to 16bit (not scaling saves ~0.4ms on C3)
  #else
          //int32_t currSample = (newSamples[i] * intSampleScale) >> FIXEDSHIFT;   // scale samples, shift back down to 16bit
          int16_t currSample = newSamples[i];                 // 16bit input -> use as-is
  #endif
          buffer[i] = (int16_t)currSample;
#endif
        }
#endif
      }
    }

  protected:
    void _routeMclk(int8_t mclkPin) {
#if ESP_IDF_VERSION_MAJOR < 5
#if !defined(CONFIG_IDF_TARGET_ESP32S2) && !defined(CONFIG_IDF_TARGET_ESP32C3) && !defined(CONFIG_IDF_TARGET_ESP32S3)
  // MCLK routing by writing registers is not needed any more with IDF > 4.4.0
  #if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(4, 4, 0)
    // this way of MCLK routing only works on "classic" ESP32
      /* Enable the mclk routing depending on the selected mclk pin (ESP32: only 0,1,3)
          Only I2S_NUM_0 is supported
      */
      if (mclkPin == GPIO_NUM_0) {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_GPIO0_U, FUNC_GPIO0_CLK_OUT1);
        WRITE_PERI_REG(PIN_CTRL,0xFFF0);
      } else if (mclkPin == GPIO_NUM_1) {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_U0TXD_U, FUNC_U0TXD_CLK_OUT3);
        WRITE_PERI_REG(PIN_CTRL, 0xF0F0);
      } else {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_U0RXD_U, FUNC_U0RXD_CLK_OUT2);
        WRITE_PERI_REG(PIN_CTRL, 0xFF00);
      }
  #endif
#endif
#endif
      // note: in IDF V5 I2S driver, MCLK routing is done by i2s_channel_init_std_mode() via gpio_cfg.mclk
    }

#if ESP_IDF_VERSION_MAJOR >= 5
    i2s_chan_handle_t _rx_handle = nullptr;
    i2s_data_bit_width_t _dataBitWidth = I2S_DATA_BIT_WIDTH_32BIT;
    i2s_std_slot_mask_t _slotMask = AR_MIC_SLOT_MASK;
    uint8_t _bytesPerSample = 4;
    bool _useMSBFormat = false;          // set by SPH0645 - selects MSB slot format instead of Philips
    i2s_mclk_multiple_t _mclkMultiple = I2S_MCLK_MULTIPLE_256;   // overridden by codecs that need another MCLK/LRCK ratio
    int8_t _wsPin = I2S_PIN_NO_CHANGE;
    int8_t _sdPin = I2S_PIN_NO_CHANGE;
    int8_t _ckPin = I2S_PIN_NO_CHANGE;
    int8_t _mclkPin = I2S_PIN_NO_CHANGE;
    uint8_t* _rawBuf = nullptr;
#else
    uint8_t* _rawBuf = nullptr;
    i2s_config_t _config;
    i2s_pin_config_t _pinConfig;
    int8_t _mclkPin;
#endif
};

/* ES7243 Microphone
   This is an I2S microphone that requires initialization over
   I2C before I2S data can be received
*/
class ES7243 : public I2SSource {
  private:

    void _es7243I2cWrite(uint8_t reg, uint8_t val) {
      #ifndef ES7243_ADDR
        #define ES7243_ADDR 0x13   // default address
      #endif
      Wire.beginTransmission(ES7243_ADDR);
      Wire.write((uint8_t)reg);
      Wire.write((uint8_t)val);
      uint8_t i2cErr = Wire.endTransmission();  // i2cErr == 0 means OK
      if (i2cErr != 0) {
        DEBUGSR_PRINTF("AR: ES7243 I2C write failed with error=%d  (addr=0x%X, reg 0x%X, val 0x%X).\n", i2cErr, ES7243_ADDR, reg, val);
      }
    }

    void _es7243InitAdc() {
      _es7243I2cWrite(0x00, 0x01);
      _es7243I2cWrite(0x06, 0x00);
      _es7243I2cWrite(0x05, 0x1B);
      _es7243I2cWrite(0x01, 0x00); // 0x00 for 24 bit to match INMP441 - not sure if this needs adjustment to get 16bit samples from I2S
      _es7243I2cWrite(0x08, 0x43);
      _es7243I2cWrite(0x05, 0x13);
    }

public:
    ES7243(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      I2SSource(sampleRate, blockSize, sampleScale) {
#if ESP_IDF_VERSION_MAJOR >= 5
      _slotMask = I2S_STD_SLOT_RIGHT;   // right channel via slot mask
#else
      _config.channel_format = I2S_CHANNEL_FMT_ONLY_RIGHT;
#endif
    };

    void initialize(int8_t i2swsPin, int8_t i2ssdPin, int8_t i2sckPin, int8_t mclkPin) {
      DEBUGSR_PRINTLN(F("ES7243:: initialize();"));
      if ((i2sckPin < 0) || (mclkPin < 0)) {
        DEBUGSR_PRINTF("\nAR: invalid I2S pin: SCK=%d, MCLK=%d\n", i2sckPin, mclkPin); 
        return;
      }

      // First route mclk, then configure ADC over I2C, then configure I2S
      _es7243InitAdc();
      I2SSource::initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
    }

    bool deinitialize(uint32_t timeoutMs = 100) override {
      return I2SSource::deinitialize(timeoutMs);
    }
};

/* ES8388 Sound Module
   This is an I2S sound processing unit that requires initialization over
   I2C before I2S data can be received. 
*/
class ES8388Source : public I2SSource {
  private:

    void _es8388I2cWrite(uint8_t reg, uint8_t val) {
#ifndef ES8388_ADDR
      Wire.beginTransmission(0x10);
      #define ES8388_ADDR 0x10   // default address
#else
      Wire.beginTransmission(ES8388_ADDR);
#endif
      Wire.write((uint8_t)reg);
      Wire.write((uint8_t)val);
      uint8_t i2cErr = Wire.endTransmission();  // i2cErr == 0 means OK
      if (i2cErr != 0) {
        DEBUGSR_PRINTF("AR: ES8388 I2C write failed with error=%d  (addr=0x%X, reg 0x%X, val 0x%X).\n", i2cErr, ES8388_ADDR, reg, val);
      }
    }

    void _es8388InitAdc() {
      // https://dl.radxa.com/rock2/docs/hw/ds/ES8388%20user%20Guide.pdf Section 10.1
      // http://www.everest-semi.com/pdf/ES8388%20DS.pdf Better spec sheet, more clear. 
      // https://docs.google.com/spreadsheets/d/1CN3MvhkcPVESuxKyx1xRYqfUit5hOdsG45St9BCUm-g/edit#gid=0 generally
      // Sets ADC to around what AudioReactive expects, and loops line-in to line-out/headphone for monitoring.
      // Registries are decimal, settings are binary as that's how everything is listed in the docs
      // ...which makes it easier to reference the docs.
      //
      _es8388I2cWrite( 8,0b00000000); // I2S to slave
      _es8388I2cWrite( 2,0b11110011); // Power down DEM and STM
      _es8388I2cWrite(43,0b10000000); // Set same LRCK
      _es8388I2cWrite( 0,0b00000101); // Set chip to Play & Record Mode
      _es8388I2cWrite(13,0b00000010); // Set MCLK/LRCK ratio to 256
      _es8388I2cWrite( 1,0b01000000); // Power up analog and lbias
      _es8388I2cWrite( 3,0b00000000); // Power up ADC, Analog Input, and Mic Bias
      _es8388I2cWrite( 4,0b11111100); // Power down DAC, Turn on LOUT1 and ROUT1 and LOUT2 and ROUT2 power
      _es8388I2cWrite( 2,0b01000000); // Power up DEM and STM and undocumented bit for "turn on line-out amp"

      // #define use_es8388_mic

    #ifdef use_es8388_mic
      // The mics *and* line-in are BOTH connected to LIN2/RIN2 on the AudioKit
      // so there's no way to completely eliminate the mics. It's also hella noisy. 
      // Line-in works OK on the AudioKit, generally speaking, as the mics really need
      // amplification to be noticeable in a quiet room. If you're in a very loud room, 
      // the mics on the AudioKit WILL pick up sound even in line-in mode. 
      // TL;DR: Don't use the AudioKit for anything, use the LyraT. 
      //
      // The LyraT does a reasonable job with mic input as configured below.

      // Pick one of these. If you have to use the mics, use a LyraT over an AudioKit if you can:
      _es8388I2cWrite(10,0b00000000); // Use Lin1/Rin1 for ADC input (mic on LyraT)
      //_es8388I2cWrite(10,0b01010000); // Use Lin2/Rin2 for ADC input (mic *and* line-in on AudioKit)
      
      _es8388I2cWrite( 9,0b10001000); // Select Analog Input PGA Gain for ADC to +24dB (L+R)
      _es8388I2cWrite(16,0b00000000); // Set ADC digital volume attenuation to 0dB (left)
      _es8388I2cWrite(17,0b00000000); // Set ADC digital volume attenuation to 0dB (right)
      _es8388I2cWrite(38,0b00011011); // Mixer - route LIN1/RIN1 to output after mic gain

      _es8388I2cWrite(39,0b01000000); // Mixer - route LIN to mixL, +6dB gain
      _es8388I2cWrite(42,0b01000000); // Mixer - route RIN to mixR, +6dB gain
      _es8388I2cWrite(46,0b00100001); // LOUT1VOL - 0b00100001 = +4.5dB
      _es8388I2cWrite(47,0b00100001); // ROUT1VOL - 0b00100001 = +4.5dB
      _es8388I2cWrite(48,0b00100001); // LOUT2VOL - 0b00100001 = +4.5dB
      _es8388I2cWrite(49,0b00100001); // ROUT2VOL - 0b00100001 = +4.5dB

      // Music ALC - the mics like Auto Level Control
      // You can also use this for line-in, but it's not really needed.
      //
      _es8388I2cWrite(18,0b11111000); // ALC: stereo, max gain +35.5dB, min gain -12dB 
      _es8388I2cWrite(19,0b00110000); // ALC: target -1.5dB, 0ms hold time
      _es8388I2cWrite(20,0b10100110); // ALC: gain ramp up = 420ms/93ms, gain ramp down = check manual for calc
      _es8388I2cWrite(21,0b00000110); // ALC: use "ALC" mode, no zero-cross, window 96 samples
      _es8388I2cWrite(22,0b01011001); // ALC: noise gate threshold, PGA gain constant, noise gate enabled 
    #else
      _es8388I2cWrite(10,0b01010000); // Use Lin2/Rin2 for ADC input ("line-in")
      _es8388I2cWrite( 9,0b00000000); // Select Analog Input PGA Gain for ADC to 0dB (L+R)
      _es8388I2cWrite(16,0b01000000); // Set ADC digital volume attenuation to -32dB (left)
      _es8388I2cWrite(17,0b01000000); // Set ADC digital volume attenuation to -32dB (right)
      _es8388I2cWrite(38,0b00001001); // Mixer - route LIN2/RIN2 to output

      _es8388I2cWrite(39,0b01010000); // Mixer - route LIN to mixL, 0dB gain
      _es8388I2cWrite(42,0b01010000); // Mixer - route RIN to mixR, 0dB gain
      _es8388I2cWrite(46,0b00011011); // LOUT1VOL - 0b00011110 = +0dB, 0b00011011 = LyraT balance fix
      _es8388I2cWrite(47,0b00011110); // ROUT1VOL - 0b00011110 = +0dB
      _es8388I2cWrite(48,0b00011110); // LOUT2VOL - 0b00011110 = +0dB
      _es8388I2cWrite(49,0b00011110); // ROUT2VOL - 0b00011110 = +0dB
    #endif

    }

  public:
    ES8388Source(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f, bool i2sMaster=true) :
      I2SSource(sampleRate, blockSize, sampleScale) {
#if ESP_IDF_VERSION_MAJOR >= 5
      _slotMask = I2S_STD_SLOT_LEFT;    // left channel via slot mask
#else
      _config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
#endif
    };

    void initialize(int8_t i2swsPin, int8_t i2ssdPin, int8_t i2sckPin, int8_t mclkPin) {
      DEBUGSR_PRINTLN(F("ES8388Source:: initialize();"));
      if ((i2sckPin < 0) || (mclkPin < 0)) {
        DEBUGSR_PRINTF("\nAR: invalid I2S pin: SCK=%d, MCLK=%d\n", i2sckPin, mclkPin); 
        return;
      }

      // First route mclk, then configure ADC over I2C, then configure I2S
      _es8388InitAdc();
      I2SSource::initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
    }

    bool deinitialize(uint32_t timeoutMs = 100) override {
      return I2SSource::deinitialize(timeoutMs);
    }

};

/* ES7210 four-channel audio ADC
   Requires I2C initialization before I2S data is available. Used on the
   Lichuang ESP32-S3 practice board (two ZTS6216 analog microphones).
   MCLK/LRCK ratio is 512 (11.2896 MHz at 22.05 kHz), not 256 like ES8388.
*/
#ifndef ES7210_ADDR
  #define ES7210_ADDR 0x41
#endif
#ifndef ES7210_SDA
  #define ES7210_SDA 1
#endif
#ifndef ES7210_SCL
  #define ES7210_SCL 2
#endif

class ES7210Source : public I2SSource {
  private:
    bool _codecConfigured = false; // only sleep-write the codec if init actually configured it
    bool _es7210I2cWrite(uint8_t reg, uint8_t val) {
      Wire.beginTransmission(ES7210_ADDR);
      Wire.write(reg);
      Wire.write(val);
      uint8_t i2cErr = Wire.endTransmission();
      if (i2cErr != 0) {
        DEBUGSR_PRINTF("AR: ES7210 I2C write failed with error=%d  (addr=0x%X, reg 0x%X, val 0x%X).\n", i2cErr, ES7210_ADDR, reg, val);
        return false;
      }
      return true;
    }

    // Read must report failure separately from a legit 0x00 register
    // value: UpdateBits computing from a fabricated 0 and then ACKing
    // the write would report a successful read-modify-write that never
    // read the codec.
    bool _es7210I2cRead(uint8_t reg, uint8_t* value) {
      if (value == nullptr) return false;
      Wire.beginTransmission(ES7210_ADDR);
      Wire.write(reg);
      if (Wire.endTransmission(false) != 0) return false;
      if (Wire.requestFrom((uint8_t)ES7210_ADDR, (uint8_t)1) != 1) return false;
      int v = Wire.read();
      if (v < 0) return false;
      *value = (uint8_t)v;
      return true;
    }

    bool _es7210UpdateBits(uint8_t reg, uint8_t mask, uint8_t data) {
      uint8_t regv = 0;
      if (!_es7210I2cRead(reg, &regv)) return false; // no write on failed read
      return _es7210I2cWrite(reg, (regv & ~mask) | (mask & data));
    }

    bool _es7210InitAdc() {
      bool ok = true;
      // Clock coefficient for 22.05 kHz with MCLK = 11.2896 MHz (see ES7210 datasheet):
      // adc_div = 1, dll = 1, doubler = 0, osr = 0x20, lrck divider = 0x0200
      ok = _es7210I2cWrite(0x00, 0xFF) && ok;      // software reset
      ok = _es7210I2cWrite(0x00, 0x32) && ok;
      ok = _es7210I2cWrite(0x01, 0x3F) && ok;      // turn ADC clocks off during setup
      ok = _es7210I2cWrite(0x09, 0x30) && ok;      // chip power-up time
      ok = _es7210I2cWrite(0x0A, 0x30) && ok;      // power-up state time
      ok = _es7210I2cWrite(0x23, 0x2A) && ok;      // high-pass filters (ADC1/2 + ADC3/4)
      ok = _es7210I2cWrite(0x22, 0x0A) && ok;
      ok = _es7210I2cWrite(0x20, 0x0A) && ok;
      ok = _es7210I2cWrite(0x21, 0x2A) && ok;
      ok = _es7210UpdateBits(0x08, 0x01, 0x00) && ok;  // secondary (slave) I2S mode
      ok = _es7210I2cWrite(0x40, 0xC3) && ok;      // analog power
      ok = _es7210I2cWrite(0x41, 0x70) && ok;      // mic 1/2 bias
      ok = _es7210I2cWrite(0x42, 0x70) && ok;      // mic 3/4 bias
      ok = _es7210I2cWrite(0x11, 0x00) && ok;      // 24-bit samples
      ok = _es7210I2cWrite(0x12, 0x00) && ok;      // mic1/2 on SDOUT1, mic3/4 on SDOUT2
      ok = _es7210I2cWrite(0x02, 0x81) && ok;      // adc_div = 1 plus DLL
      ok = _es7210I2cWrite(0x07, 0x20) && ok;      // OSR
      ok = _es7210I2cWrite(0x04, 0x02) && ok;      // LRCK divider high
      ok = _es7210I2cWrite(0x05, 0x00) && ok;      // LRCK divider low
      // PGA gain 24 dB on all four channels (register value 8)
      for (uint8_t i = 0; i < 4; i++) { bool w = _es7210UpdateBits(0x43 + i, 0x10, 0x00); ok = ok && w; }
      ok = _es7210I2cWrite(0x4B, 0xFF) && ok;
      ok = _es7210I2cWrite(0x4C, 0xFF) && ok;
      for (uint8_t i = 0; i < 4; i++) {
        ok = _es7210UpdateBits(0x01, 0x0B, 0x00) && ok;
        ok = _es7210I2cWrite((i < 2) ? 0x4B : 0x4C, 0x00) && ok;
        ok = _es7210UpdateBits(0x43 + i, 0x10, 0x10) && ok;
        ok = _es7210UpdateBits(0x43 + i, 0x0F, 0x08) && ok;
      }
      for (uint8_t i = 0; i < 4; i++) { bool w = _es7210I2cWrite(0x47 + i, 0x08); ok = ok && w; }  // power on mics 1..4
      ok = _es7210I2cWrite(0x06, 0x04) && ok;      // power down DLL
      ok = _es7210I2cWrite(0x4B, 0x0F) && ok;      // mic bias + ADC + PGA power
      ok = _es7210I2cWrite(0x4C, 0x0F) && ok;
      ok = _es7210I2cWrite(0x00, 0x71) && ok;      // enable device
      ok = _es7210I2cWrite(0x00, 0x41) && ok;
      return ok;
    }

  public:
    ES7210Source(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      I2SSource(sampleRate, blockSize, sampleScale) {
      _mclkMultiple = I2S_MCLK_MULTIPLE_512;   // ES7210 @22.05 kHz needs 11.2896 MHz MCLK
#if ESP_IDF_VERSION_MAJOR >= 5
      _slotMask = I2S_STD_SLOT_LEFT;
#else
      _config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
#endif
    };

    void initialize(int8_t i2swsPin, int8_t i2ssdPin, int8_t i2sckPin, int8_t mclkPin) {
      DEBUGSR_PRINTLN(F("ES7210Source:: initialize();"));
      if ((i2sckPin < 0) || (mclkPin < 0)) {
        DEBUGSR_PRINTF("\nAR: invalid I2S pin: SCK=%d, MCLK=%d\n", i2sckPin, mclkPin);
        return;
      }

      // ES7210 is on the board I2C bus. Begin Wire once per boot:
      // re-beginning on every lazy start can reset a bus shared with
      // other devices. Pins are compile-time board defines.
      static bool wireBegun = false;
      if (!wireBegun) { Wire.begin(ES7210_SDA, ES7210_SCL); wireBegun = true; }
      delay(10);
      // Probe first: a missing codec must fail init, not report
      // initialized with silent samples forever.
      Wire.beginTransmission(ES7210_ADDR);
      if (Wire.endTransmission() != 0) {
        DEBUGSR_PRINTF("\nAR: ES7210 not responding at 0x%X\n", ES7210_ADDR);
        return;
      }
      bool codecOk = _es7210InitAdc();
      _codecConfigured = true; // writes were attempted: sleep-write on deinit regardless
      if (!codecOk) {
        // Probe ACKed but config writes failed: do not start I2S on an
        // unconfigured codec and report initialized/silent forever.
        // Caller rollback deinitialize() sleep-writes the codec.
        DEBUGSR_PRINTF("\nAR: ES7210 config write failed\n");
        return;
      }
      I2SSource::initialize(i2swsPin, i2ssdPin, i2sckPin, mclkPin);
    }

    bool deinitialize(uint32_t timeoutMs = 100) override {
      bool ok = I2SSource::deinitialize(timeoutMs);
      if (!ok) return false; // driver still alive: keep codec configured, retry whole release
      if (!_codecConfigured) return ok; // never probed/configured: do not write I2C to an absent codec
      // Codec sleep (ES7210 datasheet): 0x4B/0x4C MIC1/2+3/4 power-down
      // default 0xFF = bias/ADC/PGA off (init writes 0x0F to power on);
      // 0x01 clock-off 0x3F = all ADC clocks off (init's setup value).
      // Next initialize() does a full reset+init, so wake is covered.
      // Sleep state is only confirmed when every write ACKs. On I2C
      // failure keep _codecConfigured set (and log) instead of claiming
      // the codec slept; release itself is not blocked, because the
      // next initialize() full-resets the codec anyway and a dead codec
      // must not wedge STOP_FAILED retries forever.
      bool slept = _es7210I2cWrite(0x4B, 0xFF);
      slept = _es7210I2cWrite(0x4C, 0xFF) && slept;
      slept = _es7210I2cWrite(0x01, 0x3F) && slept;
      if (slept) _codecConfigured = false;
      else DEBUGSR_PRINTLN(F("AR: ES7210 sleep write not confirmed"));
      return ok;
    }
};

/* Analog input using ADC continuous sampling  (IDF V5 and up only)
   uses one ADC1 pin sampled by the ADC digital controller with DMA
   notes:
   - on "classic" ESP32 the ADC uses the I2S0 DMA path
   - the conversion frame contains channel + sample, similar to the legacy driver,
     so the "rogue sample" filtering from the original driver can be kept (TODO: should it? or was that a workaround for a bug? Or is it to support analogRead() between samples?)
*/
#if defined(AR_ANALOG_MIC_ADC_CONTINUOUS)
class AdcContinuousSource : public AudioSource {
  public:
    AdcContinuousSource(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      AudioSource(sampleRate, blockSize, sampleScale) {}

    /* identify Audiosource type - ADC analog (same type as legacy I2S-ADC, so callers treat it identically) */
    AudioSourceType getType(void) {return(Type_I2SAdc);}

    /* healthy only while the manager session is actually sampling;
       a failed recycle/analogRead restart must reach the lifecycle */
    bool isHealthy(void) const override {
      return _initialized && WLEDAdcManager::instance().isHealthy();
    }

    void initialize(int8_t audioPin, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE) {
      DEBUGSR_PRINTLN(F("AdcContinuousSource:: initialize()."));
      if(!PinManager::allocatePin(audioPin, false, PinOwner::UM_Audioreactive)) {
        DEBUGSR_PRINTF("failed to allocate GPIO for audio analog input: %d\n", audioPin);
        return;
      }
      _audioPin = audioPin;

      // Heap sample buffer (512 x int16 = 1 KB): a VLA here ate a third
      // of the 3592-byte FFT task stack on the single-core C3.
      _rawBuf = (int16_t*)malloc((size_t)_blockSize * sizeof(int16_t));
      _rawBufSamples = _rawBuf ? (uint16_t)_blockSize : 0;
      if (_rawBuf == nullptr) {
        DEBUGSR_PRINTF("Failed to allocate ADC sample buffer for analog audio input: %d\n", _audioPin);
        PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
        _audioPin = -1;
        return;
      }
      uint64_t sessionId = 0;
      if (!WLEDAdcManager::instance().begin((uint8_t)_audioPin, (uint32_t)_sampleRate, (uint16_t)_blockSize, &sessionId)) {
        DEBUGSR_PRINTF("Failed to initialize ADC manager for analog audio input: %d\n", _audioPin);
        if (sessionId != 0) {
          // begin() failed but a residual driver is retained under our
          // token (STOP_FAILED): the DMA may still own the pin. Keep
          // GPIO + buffer + ownership; the caller's rollback calls
          // deinitialize(), which retries the release before freeing.
          _managerSessionId = sessionId;
          _adcOwned = true;
          return;
        }
        // Nothing residual and nothing owned: safe to free pin/buffer.
        free(_rawBuf); _rawBuf = nullptr; _rawBufSamples = 0;
        PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
        _audioPin = -1;
        return;
      }
      _managerSessionId = sessionId;
      _adcOwned = (sessionId != 0);
      _initialized = true;
    }

    void getSamples(FFTsampleType *buffer, uint16_t num_samples) {
      if (_initialized && num_samples > 0 && _rawBuf != nullptr && num_samples <= _rawBufSamples) {
        int16_t* rawBuf = _rawBuf; // heap buffer, not a VLA on the FFT stack
        // One FFT frame is 512 samples @22.05kHz = 23ms, but a single
        // readSamples() call waits at most 9ms (mutex lock cap). Loop in
        // chunks until the frame is full or 30ms elapse; a single 5ms
        // call returned partial frames on C3 and the mic faded to silence.
        uint16_t samplesRead = 0;
        const uint32_t deadline = millis() + 30;
        while (samplesRead < num_samples && (int32_t)(millis() - deadline) < 0) {
          uint16_t got = WLEDAdcManager::instance().readSamples(
              rawBuf + samplesRead, num_samples - samplesRead, 9);
          if (got == 0) break;
          samplesRead += got;
        }
        if (samplesRead != num_samples) {
          memset(buffer, 0, num_samples * sizeof(FFTsampleType)); // clear the buffer, it contains FFT data from last round
          DEBUGSR_PRINTF("AR partial ADC read (requested %d, got %d)\n", num_samples, samplesRead);
        }

        for (int i = 0; i < samplesRead; i++) {
          int16_t finalSample = _postProcessAdcSample(rawBuf[i]);

#if !defined(UM_AUDIOREACTIVE_USE_INTEGER_FFT)
          float currSample = (float)finalSample;
          buffer[i] = currSample;
          buffer[i] *= _sampleScale;                          // scale samples (1.0f for ADC source)
#else
          buffer[i] = finalSample;
#endif
        }
      }
    }

    bool deinitialize(uint32_t timeoutMs = 100) override {
      // Only end() a session this source actually owns. An initialize()
      // that failed at pin allocation owns nothing: calling the global
      // end() there could stop another owner's ADC session.
      if (_adcOwned) {
        // Stop DMA first, then release the pin. If release is not
        // confirmed the driver may still run: report failure and keep
        // pin/buffer/token so the caller retries instead of leaking DMA
        // or freeing a GPIO the DMA still drives.
        if (!WLEDAdcManager::instance().end(timeoutMs, _managerSessionId)) return false;
        _adcOwned = false;
        _managerSessionId = 0;
      }
      free(_rawBuf); _rawBuf = nullptr; _rawBufSamples = 0;
      if (_audioPin >= 0) PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
      _audioPin = -1;
      _initialized = false;
      return true; // idempotent: a second call releases nothing again
    }

  private:
    /* decode one ADC conversion frame, filter rogue samples, apply low-pass filter.
       Mimics the scaling of the legacy I2S-ADC driver: 12bit unsigned -> signed 10bit range */
    int16_t _postProcessAdcSample(int16_t rawSample) {
      int finalSample = (int(rawSample) - 2048);  // center at 0 TODO: the original ESP32 adc driver scales down to 10bits but that makes MAX9814 mic very insensitive, I see no noise using all bits (we got squelch if its an issue)

      finalSample = (3 * finalSample + _lastADCsample) >> 2;  // apply low-pass filter (2-tap FIR) gets rid of high freqency noise and aliasing
#ifdef LUMI_G01
      // G01 analog MEMS has no preamp: at ADC_ATTEN_DB_12 (widest range)
      // normal speech is only tens of counts, so even inputLevel=255 was
      // too quiet vs C01's ES7210 with 24dB PGA. Apply 8x software
      // pre-gain with soft clipping above ~512 counts to avoid harsh
      // saturation on loud sounds.
      {
        int32_t boosted = (int32_t)finalSample * 8;
        const int32_t knee = 4096;
        if (boosted > knee)       boosted = knee + (boosted - knee) / 4;
        else if (boosted < -knee) boosted = -knee + (boosted + knee) / 4;
        if (boosted > 16000)  boosted = 16000;
        if (boosted < -16000) boosted = -16000;
        _lastADCsample = finalSample;  // filter state stays unboosted
        return (int16_t)boosted;
      }
#endif
      //finalSample = (finalSample + _lastADCsample) >> 1;      // apply stronger low-pass filter (2-tap FIR)
      // TODO: IDF V5 ADC sampling supports doing on-the-fly IIR filtering while sampling, the minimum filter may already be too strong though

      _lastADCsample = finalSample;                            // update ADC last sample
      return (int16_t)finalSample;
    }

    int8_t _audioPin = -1;
    int16_t* _rawBuf = nullptr;
    uint16_t _rawBufSamples = 0;
    bool _adcOwned = false; // true only while we hold a manager token
    uint64_t _managerSessionId = 0;
    int _lastADCsample = 0; // for filtering
};
#endif // AR_ANALOG_MIC_ADC_CONTINUOUS

#if defined(AR_ANALOG_MIC_I2S_ADC)
// ADC over I2S is only availeable in "classic" ESP32 (legacy driver, IDF v4.x only)

/* ADC over I2S Microphone
   This microphone is an ADC pin sampled via the I2S interval
   This allows to use the I2S API to obtain ADC samples with high sample rates
   without the need of manual timing of the samples
*/
class I2SAdcSource : public I2SSource {
  public:
    I2SAdcSource(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      I2SSource(sampleRate, blockSize, sampleScale) {
      _config = {
        .mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_ADC_BUILT_IN),
        .sample_rate = _sampleRate,
        .bits_per_sample = I2S_SAMPLE_RESOLUTION,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 2, 0)
        .communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_STAND_I2S),
#else
        .communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_I2S | I2S_COMM_FORMAT_I2S_MSB),
#endif
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = _blockSize,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0        
      };
    }

    /* identify Audiosource type - I2S-ADC*/
    AudioSourceType getType(void) {return(Type_I2SAdc);}

    void initialize(int8_t audioPin, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE, int8_t = I2S_PIN_NO_CHANGE) {
      DEBUGSR_PRINTLN(F("I2SAdcSource:: initialize()."));
      // AI: below section was generated by an AI
      // Re-initialize without deinitialize() would overwrite
      // _audioPin and lose track of the live driver/pin pair.
      if (_driverInstalled || _audioPin >= 0) {
        DEBUGSR_PRINTLN(F("I2SAdcSource already owns a pin/driver; deinitialize first."));
        return;
      }
      // AI: end
      _myADCchannel = 0x0F;
      if(!PinManager::allocatePin(audioPin, false, PinOwner::UM_Audioreactive)) {
         DEBUGSR_PRINTF("failed to allocate GPIO for audio analog input: %d\n", audioPin);
        return;
      }
      _audioPin = audioPin;

      // Determine Analog channel. Only ADC1 channels 0-7 (classic
      // ESP32) are supported; -1 means "not an ADC pin" and must
      // not reach adc_gpio_init()/i2s_set_adc_mode() as channel 255.
      // AI: below section was generated by an AI
      int8_t channel = digitalPinToAnalogChannel(_audioPin);
      if (channel < 0 || channel > 7) {
        DEBUGSR_PRINTF("Incompatible GPIO used for analog audio input: %d\n", _audioPin);
        PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
        _audioPin = -1; // owns nothing: deinitialize() stays a no-op
        return;
      } else {
      // AI: end
        adc_gpio_init(ADC_UNIT_1, adc_channel_t(channel));  // ToDO: this functions was removed in esp-idf v5 - we need a replacement
        _myADCchannel = channel;
      }

      // Install Driver
      esp_err_t err = i2s_driver_install(I2S_NUM_0, &_config, 0, nullptr);
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("Failed to install i2s driver: %d\n", err);
        // AI: below section was generated by an AI
        PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
        _audioPin = -1;
        // AI: end
        return;
      }
      _driverInstalled = true; // deinitialize() must uninstall before freeing the pin

      adc1_config_width(ADC_WIDTH_BIT_12);   // ensure that ADC runs with 12bit resolution

      // Enable I2S mode of ADC
      err = i2s_set_adc_mode(ADC_UNIT_1, adc1_channel_t(channel));
      if (err != ESP_OK) {
        DEBUGSR_PRINTF("Failed to set i2s adc mode: %d\n", err);
        // AI: below section was generated by an AI
        // Roll back through deinitialize(): it stops/uninstalls the
        // driver first and only then releases the GPIO; if the
        // uninstall fails, flag+pin stay for the caller's retry.
        deinitialize();
        // AI: end
        return;
      }

      // see example in https://github.com/espressif/arduino-esp32/blob/master/libraries/ESP32/examples/I2S/HiFreq_ADC/HiFreq_ADC.ino
      adc1_config_channel_atten(adc1_channel_t(channel), ADC_ATTEN_DB_12);   // configure ADC input amplification

      #if defined(I2S_GRAB_ADC1_COMPLETELY)
      // according to docs from espressif, the ADC needs to be started explicitly
      // fingers crossed
        err = i2s_adc_enable(I2S_NUM_0);
        if (err != ESP_OK) {
            DEBUGSR_PRINTF("Failed to enable i2s adc: %d\n", err);
            //return;
        }
      #else
        // bugfix: do not disable ADC initially - its already disabled after driver install.
        //err = i2s_adc_disable(I2S_NUM_0);
		    // //err = i2s_stop(I2S_NUM_0);
        //if (err != ESP_OK) {
        //    DEBUGSR_PRINTF("Failed to initially disable i2s adc: %d\n", err);
        //}
      #endif

      _initialized = true;
    }


    I2S_datatype postProcessSample(I2S_datatype sample_in) {
      static I2S_datatype lastADCsample = 0;          // last good sample
      static unsigned int broken_samples_counter = 0; // number of consecutive broken (and fixed) ADC samples
      I2S_datatype sample_out = 0;

      // bring sample down down to 16bit unsigned
      I2S_unsigned_datatype rawData = * reinterpret_cast<I2S_unsigned_datatype *> (&sample_in); // C++ acrobatics to get sample as "unsigned"
      #ifndef I2S_USE_16BIT_SAMPLES
        rawData = (rawData >> 16) & 0xFFFF;                       // scale input down from 32bit -> 16bit
        I2S_datatype lastGoodSample = lastADCsample / 16384 ;     // prepare "last good sample" accordingly (26bit-> 12bit with correct sign handling)
      #else
        rawData = rawData & 0xFFFF;                               // input is already in 16bit, just mask off possible junk
        I2S_datatype lastGoodSample = lastADCsample * 4;          // prepare "last good sample" accordingly (10bit-> 12bit)
      #endif

      // decode ADC sample data fields
      uint16_t the_channel = (rawData >> 12) & 0x000F;           // upper 4 bit = ADC channel
      uint16_t the_sample  =  rawData & 0x0FFF;                  // lower 12bit -> ADC sample (unsigned)
      I2S_datatype finalSample = (int(the_sample) - 2048);       // convert unsigned sample to signed (centered at 0);

      if ((the_channel != _myADCchannel) && (_myADCchannel != 0x0F)) { // 0x0F means "don't know what my channel is" 
        // fix bad sample
        finalSample = lastGoodSample;                             // replace with last good ADC sample
        broken_samples_counter ++;
        if (broken_samples_counter > 256) _myADCchannel = 0x0F;   // too  many bad samples in a row -> disable sample corrections
        //Serial.print("\n!ADC rogue sample 0x"); Serial.print(rawData, HEX); Serial.print("\tchannel:");Serial.println(the_channel);
      } else broken_samples_counter = 0;                          // good sample - reset counter

      // back to original resolution
      #ifndef I2S_USE_16BIT_SAMPLES
        finalSample = finalSample << 16;                          // scale up from 16bit -> 32bit;
      #endif

      finalSample = finalSample / 4;                              // mimic old analog driver behaviour (12bit -> 10bit)
      sample_out = (3 * finalSample + lastADCsample) / 4;         // apply low-pass filter (2-tap FIR)
      //sample_out = (finalSample + lastADCsample) / 2;             // apply stronger low-pass filter (2-tap FIR)

      lastADCsample = sample_out;                                 // update ADC last sample
      return(sample_out);
    }


    void getSamples(FFTsampleType *buffer, uint16_t num_samples) {
      /* Enable ADC. This has to be enabled and disabled directly before and
       * after sampling, otherwise Wifi dies
       */
      if (_initialized) {
        #if !defined(I2S_GRAB_ADC1_COMPLETELY)
          // old code - works for me without enable/disable, at least on ESP32.
          //esp_err_t err = i2s_start(I2S_NUM_0);
          esp_err_t err = i2s_adc_enable(I2S_NUM_0);
          if (err != ESP_OK) {
            DEBUGSR_PRINTF("Failed to enable i2s adc: %d\n", err);
            return;
          }
        #endif

        I2SSource::getSamples(buffer, num_samples);

        #if !defined(I2S_GRAB_ADC1_COMPLETELY)
          // old code - works for me without enable/disable, at least on ESP32.
          err = i2s_adc_disable(I2S_NUM_0);  //i2s_adc_disable() may cause crash with IDF 4.4 (https://github.com/espressif/arduino-esp32/issues/6832)
          //err = i2s_stop(I2S_NUM_0);
          if (err != ESP_OK) {
            DEBUGSR_PRINTF("Failed to disable i2s adc: %d\n", err);
            return;
          }
        #endif
      }
    }

    bool deinitialize(uint32_t timeoutMs = 100) override {
      (void)timeoutMs; // legacy I2S-ADC release has no lock wait to bound
      // AI: below section was generated by an AI
      // No ownership (never initialized, or initialize() failed and
      // already rolled back): idempotent no-op. In particular do
      // not uninstall I2S_NUM_0 -- it may belong to another source.
      if (!_driverInstalled && _audioPin < 0) {
        _initialized = false;
        return true;
      }
      _initialized = false;
      if (_driverInstalled) {
        // Stop the driver and confirm the uninstall BEFORE releasing
        // the GPIO: freeing the pin while DMA still samples it lets
        // another owner reconfigure a live ADC input.
        esp_err_t err;
        #if defined(I2S_GRAB_ADC1_COMPLETELY)
          // according to docs from espressif, the ADC needs to be stopped explicitly
          err = i2s_adc_disable(I2S_NUM_0);
          if (err != ESP_OK) {
            DEBUGSR_PRINTF("Failed to disable i2s adc: %d\n", err);
          }
        #endif
        i2s_stop(I2S_NUM_0);
        err = i2s_driver_uninstall(I2S_NUM_0);
        // INVALID_STATE = driver already gone: release is confirmed.
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
          DEBUGSR_PRINTF("Failed to uninstall i2s driver: %d\n", err);
          return false; // keep flag+pin: caller retries the release
        }
        _driverInstalled = false;
      }
      if (_audioPin >= 0) PinManager::deallocatePin(_audioPin, PinOwner::UM_Audioreactive);
      _audioPin = -1;
      _myADCchannel = 0x0F;
      return true;
      // AI: end
    }

  private:
    int8_t _audioPin = -1;             // -1 = no GPIO owned
    bool _driverInstalled = false;     // true only between install and confirmed uninstall
    int8_t _myADCchannel = 0x0F;       // current ADC channel for analog input. 0x0F means "undefined"
};
#endif // AR_ANALOG_MIC_I2S_ADC

/* SPH0645 Microphone
   This is an I2S microphone with some timing quirks that need
   special consideration.
*/

// https://github.com/espressif/esp-idf/issues/7192  SPH0645 i2s microphone issue when migrate from legacy esp-idf version (IDFGH-5453)
// a user recommended this: Try to set .communication_format to I2S_COMM_FORMAT_STAND_I2S and call i2s_set_clk() after i2s_set_pin().
// note: with the IDF V5 I2S driver the MSB slot format is selected via I2S_STD_MSB_SLOT_DEFAULT_CONFIG instead of the I2S_RX_MSB_SHIFT register poke.
class SPH0654 : public I2SSource {
  public:
    SPH0654(SRate_t sampleRate, int blockSize, float sampleScale = 1.0f) :
      I2SSource(sampleRate, blockSize, sampleScale)
    {
#if ESP_IDF_VERSION_MAJOR >= 5
      _useMSBFormat = true;  // SPH0645 sends MSB format (no 1-bit shift like Philips) - handled by the slot config
#endif
    }

    void initialize(int8_t i2swsPin, int8_t i2ssdPin, int8_t i2sckPin, int8_t = I2S_PIN_NO_CHANGE) {
      DEBUGSR_PRINTLN(F("SPH0654:: initialize();"));
      I2SSource::initialize(i2swsPin, i2ssdPin, i2sckPin);
#if defined(CONFIG_IDF_TARGET_ESP32)
// these registers are only existing in "classic" ESP32
  #if ESP_IDF_VERSION_MAJOR < 5
      REG_SET_BIT(I2S_TIMING_REG(I2S_NUM_0), BIT(9));
      REG_SET_BIT(I2S_CONF_REG(I2S_NUM_0), I2S_RX_MSB_SHIFT);  // legacy driver: MSB shift via register poke
  #else
      // MSB format is already selected via _useMSBFormat (slot config) - only the timing tweak remains.
      // TODO: test if this is still needed with the V5 driver and remove it if possible.
      REG_SET_BIT(I2S_TIMING_REG(I2S_NUM_0), BIT(9));
  #endif
#else
      #warning FIX ME! Please.
#endif
    }
};
#endif
