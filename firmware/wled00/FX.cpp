/*
  WS2812FX.cpp contains all effect methods
  Harm Aldick - 2016
  www.aldick.org

  Copyright (c) 2016  Harm Aldick
  Licensed under the EUPL v. 1.2 or later
  Adapted from code originally licensed under the MIT license

  Modified heavily for WLED
*/

#include "wled.h"
#include "FX.h"
#include "fontmanager.h"
#include "fcn_declare.h"
#include "colors.h"
#include "prng.h"

#define FX_FALLBACK_STATIC { mode_static(); return; }

#if !(defined(WLED_DISABLE_PARTICLESYSTEM2D) && defined(WLED_DISABLE_PARTICLESYSTEM1D))
  #include "FXparticleSystem.h" // include particle system code only if at least one system is enabled
  #ifdef WLED_DISABLE_PARTICLESYSTEM2D
    #define WLED_PS_DONT_REPLACE_2D_FX
  #endif
  #ifdef WLED_DISABLE_PARTICLESYSTEM1D
    #define WLED_PS_DONT_REPLACE_1D_FX
  #endif
  #ifdef ESP8266
    #if !defined(WLED_DISABLE_PARTICLESYSTEM2D) && !defined(WLED_DISABLE_PARTICLESYSTEM1D)
      #error ESP8266 does not support 1D and 2D particle systems simultaneously. Please disable one of them.
    #endif
  #endif
#else
  #define WLED_PS_DONT_REPLACE_1D_FX
  #define WLED_PS_DONT_REPLACE_2D_FX
#endif
#ifdef WLED_PS_DONT_REPLACE_FX
  #define WLED_PS_DONT_REPLACE_1D_FX
  #define WLED_PS_DONT_REPLACE_2D_FX
#endif

 //////////////
 // DEV INFO //
 //////////////
/*
  information for FX metadata strings: https://kno.wled.ge/interfaces/json-api/#effect-metadata

  Audio Reactive: use the following code to pass usermod variables to effect

  uint8_t  *binNum = (uint8_t*)&SEGENV.aux1, *maxVol = (uint8_t*)(&SEGENV.aux1+1); // just in case assignment
  bool      samplePeak = false;
  float     FFT_MajorPeak = 1.0;
  uint8_t  *fftResult = nullptr;
  float    *fftBin = nullptr;
  um_data_t *um_data = getAudioData();
  volumeSmth    = *(float*)   um_data->u_data[0];
  volumeRaw     = *(int16_t*)   um_data->u_data[1];
  fftResult     =  (uint8_t*) um_data->u_data[2];
  samplePeak    = *(uint8_t*) um_data->u_data[3];
  FFT_MajorPeak = *(float*)   um_data->u_data[4];
  my_magnitude  = *(float*)   um_data->u_data[5];
  maxVol        =  (uint8_t*) um_data->u_data[6];  // requires UI element (SEGMENT.customX?), changes source element
  binNum        =  (uint8_t*) um_data->u_data[7];  // requires UI element (SEGMENT.customX?), changes source element
  fftBin        =  (float*)   um_data->u_data[8];
*/

#define IBN 5100
// paletteBlend: 0 - wrap when moving, 1 - always wrap, 2 - never wrap, 3 - none (undefined)
#define PALETTE_SOLID_WRAP   (paletteBlend == 1 || paletteBlend == 3)
#define PALETTE_MOVING_WRAP !(paletteBlend == 2 || (paletteBlend == 0 && SEGMENT.speed == 0))

#define indexToVStrip(index, stripNr) ((index) | (int((stripNr)+1)<<16))

// a few constants needed for AudioReactive effects
// for 22Khz sampling
#define MAX_FREQUENCY   11025    // sample frequency / 2 (as per Nyquist criterion)
#define MAX_FREQ_LOG10  4.04238f // log10(MAX_FREQUENCY)
// for 20Khz sampling
//#define MAX_FREQUENCY   10240
//#define MAX_FREQ_LOG10  4.0103f
// for 10Khz sampling
//#define MAX_FREQUENCY   5120
//#define MAX_FREQ_LOG10  3.71f

static PRNG prng(hw_random()); // pseudo-random number generator class, seed = hardware random number

// effect utility functions
static uint8_t sin_gap(uint16_t in) {
  if (in & 0x100) return 0;
  return sin8_t(in + 192); // correct phase shift of sine so that it starts and stops at 0
}

/*
 * Generates a tristate square wave w/ attac & decay
 * @param x input value 0-255
 * @param pulsewidth 0-127
 * @param attdec attack & decay, max. pulsewidth / 2
 * @returns signed waveform value
 */
static int8_t tristate_square8(uint8_t x, uint8_t pulsewidth, uint8_t attdec) {
  int8_t a = 127;
  if (x > 127) {
    a = -127;
    x -= 127;
  }

  if (x < attdec) { //inc to max
    return (int16_t) x * a / attdec;
  }
  else if (x < pulsewidth - attdec) { //max
    return a;
  }
  else if (x < pulsewidth) { //dec to 0
    return (int16_t) (pulsewidth - x) * a / attdec;
  }
  return 0;
}

static um_data_t* getAudioData() {
  um_data_t *um_data;
  if (!UsermodManager::getUMData(&um_data, USERMOD_ID_AUDIOREACTIVE)) {
    // add support for no audio
    um_data = simulateSound(SEGMENT.soundSim);
  }
  return um_data;
}


// effect functions

/*
 * No blinking. Just plain old static light.
 */
void mode_static(void) {
  SEGMENT.fill(SEGCOLOR(0));
}
static const char _data_FX_MODE_STATIC[] PROGMEM = "Solid";

/*
 * Copy a segment and perform (optional) color adjustments
 */


/*
 * Blink/strobe function
 * Alternate between color1 and color2
 * if(strobe == true) then create a strobe effect
 */
void blink(uint32_t color1, uint32_t color2, bool strobe, bool do_palette) {
  uint32_t cycleTime = (255 - SEGMENT.speed)*20;
  uint32_t onTime = FRAMETIME;
  if (!strobe) onTime += ((cycleTime * SEGMENT.intensity) >> 8);
  cycleTime += FRAMETIME*2;
  uint32_t it = strip.now / cycleTime;
  uint32_t rem = strip.now % cycleTime;

  bool on = false;
  if (it != SEGENV.step //new iteration, force on state for one frame, even if set time is too brief
      || rem <= onTime) {
    on = true;
  }

  SEGENV.step = it; //save previous iteration

  uint32_t color = on ? color1 : color2;
  if (color == color1 && do_palette)
  {
    for (unsigned i = 0; i < SEGLEN; i++) {
      SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
    }
  } else SEGMENT.fill(color);
}


/*
 * Normal blinking. Intensity sets duty cycle.
 */
void mode_blink(void) {
  // 熄灭阶段用纯黑，而不是次色：否则占空比稍低时整条灯会长期亮着「另一个颜色」，
  // 看起来像没切到明灭效果。亮起阶段仍走调色板，用户选单色/多色模板都能正确呈现。
  blink(SEGCOLOR(0), 0x000000, false, true);
}
static const char _data_FX_MODE_BLINK[] PROGMEM = "Blink@!,Duty cycle;!,!;!;01";


/*
 * Classic Blink effect. Cycling through the rainbow.
 */
void mode_blink_rainbow(void) {
  blink(SEGMENT.color_wheel(SEGENV.call & 0xFF), SEGCOLOR(1), false, false);
}
static const char _data_FX_MODE_BLINK_RAINBOW[] PROGMEM = "Blink Rainbow@Frequency,Blink duration;!,!;!;01";


/*
 * Classic Strobe effect.
 */
void mode_strobe(void) {
  return blink(SEGCOLOR(0), SEGCOLOR(1), true, true);
}
static const char _data_FX_MODE_STROBE[] PROGMEM = "Strobe@!;!,!;!;01";


/*
 * Classic Strobe effect. Cycling through the rainbow.
 */
void mode_strobe_rainbow(void) {
  return blink(SEGMENT.color_wheel(SEGENV.call & 0xFF), SEGCOLOR(1), true, false);
}
static const char _data_FX_MODE_STROBE_RAINBOW[] PROGMEM = "Strobe Rainbow@!;,!;!;01";


/*
 * Color wipe function
 * LEDs are turned on (color1) in sequence, then turned off (color2) in sequence.
 * if (bool rev == true) then LEDs are turned off in reverse order
 */
void color_wipe(bool rev, bool useRandomColors) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  uint32_t cycleTime = 750 + (255 - SEGMENT.speed)*150;
  uint32_t perc = strip.now % cycleTime;
  unsigned prog = (perc * 65535) / cycleTime;
  bool back = (prog > 32767);
  if (back) {
    prog -= 32767;
    if (SEGENV.step == 0) SEGENV.step = 1;
  } else {
    if (SEGENV.step == 2) SEGENV.step = 3; //trigger color change
  }

  if (useRandomColors) {
    if (SEGENV.call == 0) {
      SEGENV.aux0 = hw_random8();
      SEGENV.step = 3;
    }
    if (SEGENV.step == 1) { //if flag set, change to new random color
      SEGENV.aux1 = get_random_wheel_index(SEGENV.aux0);
      SEGENV.step = 2;
    }
    if (SEGENV.step == 3) {
      SEGENV.aux0 = get_random_wheel_index(SEGENV.aux1);
      SEGENV.step = 0;
    }
  }

  unsigned ledIndex = (prog * SEGLEN) >> 15;
  uint16_t rem = (prog * SEGLEN) * 2; //mod 0xFFFF by truncating
  rem /= (SEGMENT.intensity +1);
  if (rem > 255) rem = 255;

  uint32_t col1 = useRandomColors? SEGMENT.color_wheel(SEGENV.aux1) : SEGCOLOR(1);
  for (unsigned i = 0; i < SEGLEN; i++)
  {
    unsigned index = (rev && back)? SEGLEN -1 -i : i;
    uint32_t col0 = useRandomColors? SEGMENT.color_wheel(SEGENV.aux0) : SEGMENT.color_from_palette(index, true, PALETTE_SOLID_WRAP, 0);

    if (i < ledIndex)
    {
      SEGMENT.setPixelColor(index, back? col1 : col0);
    } else
    {
      SEGMENT.setPixelColor(index, back? col0 : col1);
      if (i == ledIndex) SEGMENT.setPixelColor(index, color_blend(back? col0 : col1, back? col1 : col0, uint8_t(rem)));
    }
  }
}


/*
 * Lights all LEDs one after another.
 */
void mode_color_wipe(void) {
  color_wipe(false, false);
}
static const char _data_FX_MODE_COLOR_WIPE[] PROGMEM = "Wipe@!,!;!,!;!";


/*
 * Lights all LEDs one after another. Turns off opposite
 */
void mode_color_sweep(void) {
  color_wipe(true, false);
}
static const char _data_FX_MODE_COLOR_SWEEP[] PROGMEM = "Sweep@!,!;!,!;!";


/*
 * Turns all LEDs after each other to a random color.
 * Then starts over with another color.
 */
void mode_color_wipe_random(void) {
  color_wipe(false, true);
}
static const char _data_FX_MODE_COLOR_WIPE_RANDOM[] PROGMEM = "Wipe Random@!;;!";


/*
 * Random color introduced alternating from start and end of strip.
 */
void mode_color_sweep_random(void) {
  color_wipe(true, true);
}
static const char _data_FX_MODE_COLOR_SWEEP_RANDOM[] PROGMEM = "Sweep Random@!;;!";


/*
 * Lights all LEDs up in one random color. Then switches them
 * to the next random color.
 */
void mode_random_color(void) {
  uint32_t cycleTime = 200 + (255 - SEGMENT.speed)*50;
  uint32_t it = strip.now / cycleTime;
  uint32_t rem = strip.now % cycleTime;
  unsigned fadedur = (cycleTime * SEGMENT.intensity) >> 8;

  uint32_t fade = 255;
  if (fadedur) {
    fade = (rem * 255) / fadedur;
    if (fade > 255) fade = 255;
  }

  if (SEGENV.call == 0) {
    SEGENV.aux0 = hw_random8();
    SEGENV.step = 2;
  }
  if (it != SEGENV.step) //new color
  {
    SEGENV.aux1 = SEGENV.aux0;
    SEGENV.aux0 = get_random_wheel_index(SEGENV.aux0); //aux0 will store our random color wheel index
    SEGENV.step = it;
  }

  SEGMENT.fill(color_blend(SEGMENT.color_wheel(SEGENV.aux1), SEGMENT.color_wheel(SEGENV.aux0), uint8_t(fade)));
}
static const char _data_FX_MODE_RANDOM_COLOR[] PROGMEM = "Random Colors@!,Fade time;;!;01";


/*
 * Lights every LED in a random color. Changes all LED at the same time
 * to new random colors.
 */
void mode_dynamic(void) {
  if (!SEGENV.allocateData(SEGLEN)) FX_FALLBACK_STATIC; //allocation failed

  if(SEGENV.call == 0) {
    //SEGMENT.fill(BLACK);
    for (unsigned i = 0; i < SEGLEN; i++) SEGENV.data[i] = hw_random8();
  }

  uint32_t cycleTime = 50 + (255 - SEGMENT.speed)*15;
  uint32_t it = strip.now / cycleTime;
  if (it != SEGENV.step && SEGMENT.speed != 0) //new color
  {
    for (unsigned i = 0; i < SEGLEN; i++) {
      if (hw_random8() <= SEGMENT.intensity) SEGENV.data[i] = hw_random8(); // random color index
    }
    SEGENV.step = it;
  }

  if (SEGMENT.check1) {
    for (unsigned i = 0; i < SEGLEN; i++) {
      SEGMENT.blendPixelColor(i, SEGMENT.color_wheel(SEGENV.data[i]), 16);
    }
  } else {
    for (unsigned i = 0; i < SEGLEN; i++) {
      SEGMENT.setPixelColor(i, SEGMENT.color_wheel(SEGENV.data[i]));
    }
  }
}
static const char _data_FX_MODE_DYNAMIC[] PROGMEM = "Dynamic@!,!,,,,Smooth;;!";


/*
 * effect "Dynamic" with smooth color-fading
 */
void mode_dynamic_smooth(void) {
  bool old = SEGMENT.check1;
  SEGMENT.check1 = true;
  mode_dynamic();
  SEGMENT.check1 = old;
 }
static const char _data_FX_MODE_DYNAMIC_SMOOTH[] PROGMEM = "Dynamic Smooth@!,!;;!";


/*
 * Does the "standby-breathing" of well known i-Devices.
 */
void mode_breath(void) {
  unsigned var = 0;
  unsigned counter = (strip.now * ((SEGMENT.speed >> 3) +10)) & 0xFFFFU;
  counter = (counter >> 2) + (counter >> 4); //0-16384 + 0-2048
  if (counter < 16384) {
    if (counter > 8192) counter = 8192 - (counter - 8192);
    var = sin16_t(counter) / 103; //close to parabolic in range 0-8192, max val. 23170
  }

  uint8_t lum = 30 + var;
  for (unsigned i = 0; i < SEGLEN; i++) {
    // 从纯黑淡入调色板颜色，而不是在「次色」和主色之间混合：
    // 次色常在切效果时残留成别的颜色，会让呼吸灯看起来像常亮的杂色。
    SEGMENT.setPixelColor(i, color_blend(0x000000, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0), lum));
  }

}
static const char _data_FX_MODE_BREATH[] PROGMEM = "Breathe@!;!,!;!;01";


/*
 * Scan mode parent function
 */
void scan(bool dual) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  uint32_t cycleTime = 750 + (255 - SEGMENT.speed)*150;
  uint32_t perc = strip.now % cycleTime;
  int prog = (perc * 65535) / cycleTime;
  int size = 1 + ((SEGMENT.intensity * SEGLEN) >> 9);
  int ledIndex = (prog * ((SEGLEN *2) - size *2)) >> 16;

  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(1));

  int led_offset = ledIndex - (SEGLEN - size);
  led_offset = abs(led_offset);

  if (dual) {
    for (int j = led_offset; j < led_offset + size; j++) {
      unsigned i2 = SEGLEN -1 -j;
      SEGMENT.setPixelColor(i2, SEGMENT.color_from_palette(i2, true, PALETTE_SOLID_WRAP, (SEGCOLOR(2))? 2:0));
    }
  }

  for (int j = led_offset; j < led_offset + size; j++) {
    SEGMENT.setPixelColor(j, SEGMENT.color_from_palette(j, true, PALETTE_SOLID_WRAP, 0));
  }
}


/*
 * Runs a single pixel back and forth.
 */
void mode_scan(void) {
  scan(false);
}
static const char _data_FX_MODE_SCAN[] PROGMEM = "Scan@!,# of dots,,,,,Overlay;!,!,!;!";


/*
 * Runs two pixel back and forth in opposite directions.
 */
void mode_dual_scan(void) {
  scan(true);
}
static const char _data_FX_MODE_DUAL_SCAN[] PROGMEM = "Scan Dual@!,# of dots,,,,,Overlay;!,!,!;!";


/*
 * Cycles all LEDs at once through a rainbow.
 */
void mode_rainbow(void) {
  unsigned counter = (strip.now * ((SEGMENT.speed >> 2) +2)) & 0xFFFF;
  counter = counter >> 8;

  if (SEGMENT.intensity < 128){
    SEGMENT.fill(color_blend(SEGMENT.color_wheel(counter),WHITE,uint8_t(128-SEGMENT.intensity)));
  } else {
    SEGMENT.fill(SEGMENT.color_wheel(counter));
  }
}
static const char _data_FX_MODE_RAINBOW[] PROGMEM = "Colorloop@!,Saturation;;!;01";


/*
 * Cycles a rainbow over the entire string of LEDs.
 */
void mode_rainbow_cycle(void) {
  unsigned counter = (strip.now * ((SEGMENT.speed >> 2) +2)) & 0xFFFF;
  counter = counter >> 8;

  for (unsigned i = 0; i < SEGLEN; i++) {
    //intensity/29 = 0 (1/16) 1 (1/8) 2 (1/4) 3 (1/2) 4 (1) 5 (2) 6 (4) 7 (8) 8 (16)
    uint8_t index = (i * (16 << (SEGMENT.intensity /29)) / SEGLEN) + counter;
    SEGMENT.setPixelColor(i, SEGMENT.color_wheel(index));
  }
}
static const char _data_FX_MODE_RAINBOW_CYCLE[] PROGMEM = "Rainbow@!,Size;;!";


/*
 * Alternating pixels running function.
 */
static void running(uint32_t color1, uint32_t color2, bool theatre = false) {
  int width = (theatre ? 3 : 1) + (SEGMENT.intensity >> 4);  // window
  uint32_t cycleTime = 50 + (255 - SEGMENT.speed);
  uint32_t it = strip.now / cycleTime;
  bool usePalette = color1 == SEGCOLOR(0);

  for (unsigned i = 0; i < SEGLEN; i++) {
    uint32_t col = color2;
    if (usePalette) color1 = SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0);
    if (theatre) {
      if ((i % width) == SEGENV.aux0) col = color1;
    } else {
      int pos = (i % (width<<1));
      if ((pos < SEGENV.aux0-width) || ((pos >= SEGENV.aux0) && (pos < SEGENV.aux0+width))) col = color1;
    }
    SEGMENT.setPixelColor(i,col);
  }

  if (it != SEGENV.step) {
    SEGENV.aux0 = (SEGENV.aux0 +1) % (theatre ? width : (width<<1));
    SEGENV.step = it;
  }
}


/*
 * Theatre-style crawling lights.
 * Inspired by the Adafruit examples.
 */
void mode_theater_chase(void) {
  running(SEGCOLOR(0), SEGCOLOR(1), true);
}
static const char _data_FX_MODE_THEATER_CHASE[] PROGMEM = "Theater@!,Gap size;!,!;!";


/*
 * Theatre-style crawling lights with rainbow effect.
 * Inspired by the Adafruit examples.
 */
void mode_theater_chase_rainbow(void) {
  running(SEGMENT.color_wheel(SEGENV.step), SEGCOLOR(1), true);
}
static const char _data_FX_MODE_THEATER_CHASE_RAINBOW[] PROGMEM = "Theater Rainbow@!,Gap size;,!;!";


/*
 * Running lights effect with smooth sine transition base.
 */
static void running_base(bool saw, bool dual=false) {
  unsigned x_scale = SEGMENT.intensity >> 2;
  uint32_t counter = (strip.now * SEGMENT.speed) >> 9;

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned a = i*x_scale - counter;
    if (saw) {
      a &= 0xFF;
      if (a < 16)
      {
        a = 192 + a*8;
      } else {
        a = map(a,16,255,64,192);
      }
      a = 255 - a;
    }
    uint8_t s = dual ? sin_gap(a) : sin8_t(a);
    uint32_t ca = color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0), s);
    if (dual) {
      unsigned b = (SEGLEN-1-i)*x_scale - counter;
      uint8_t t = sin_gap(b);
      uint32_t cb = color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 2), t);
      ca = color_blend(ca, cb, uint8_t(127));
    }
    SEGMENT.setPixelColor(i, ca);
  }
}


/*
 * Running lights in opposite directions.
 * Idea: Make the gap width controllable with a third slider in the future
 */
void mode_running_dual(void) {
  running_base(false, true);
}
static const char _data_FX_MODE_RUNNING_DUAL[] PROGMEM = "Running Dual@!,Wave width;L,!,R;!";


/*
 * Running lights effect with smooth sine transition.
 */
void mode_running_lights(void) {
  running_base(false);
}
static const char _data_FX_MODE_RUNNING_LIGHTS[] PROGMEM = "Running@!,Wave width;!,!;!";


/*
 * Running lights effect with sawtooth transition.
 */
void mode_saw(void) {
  running_base(true);
}
static const char _data_FX_MODE_SAW[] PROGMEM = "Saw@!,Width;!,!;!";


/*
 * Blink several LEDs in random colors on, reset, repeat.
 * Inspired by www.tweaking4all.com/hardware/arduino/adruino-led-strip-effects/
 */
void mode_twinkle(void) {
  SEGMENT.fade_out(224);

  uint32_t cycleTime = 20 + (255 - SEGMENT.speed)*5;
  uint32_t it = strip.now / cycleTime;
  if (it != SEGENV.step)
  {
    unsigned maxOn = map(SEGMENT.intensity, 0, 255, 1, SEGLEN); // make sure at least one LED is on
    if (SEGENV.aux0 >= maxOn)
    {
      SEGENV.aux0 = 0;
      SEGENV.aux1 = hw_random(); //new seed for our PRNG
    }
    SEGENV.aux0++;
    SEGENV.step = it;
  }

  uint16_t PRNG16 = SEGENV.aux1;

  for (unsigned i = 0; i < SEGENV.aux0; i++)
  {
    PRNG16 = (uint16_t)(PRNG16 * 2053) + 13849; // next 'random' number
    uint32_t p = (uint32_t)SEGLEN * (uint32_t)PRNG16;
    unsigned j = p >> 16;
    SEGMENT.setPixelColor(j, SEGMENT.color_from_palette(j, true, PALETTE_SOLID_WRAP, 0));
  }
}
static const char _data_FX_MODE_TWINKLE[] PROGMEM = "Twinkle@!,!;!,!;!;;m12=0"; //pixels


/*
 * Dissolve function
 */
void dissolve(uint32_t color) {
  unsigned dataSize = sizeof(uint32_t) * SEGLEN;
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  uint32_t* pixels = reinterpret_cast<uint32_t*>(SEGENV.data);

  if (SEGENV.call == 0) {
    for (unsigned i = 0; i < SEGLEN; i++) pixels[i] = SEGCOLOR(1);
    SEGENV.aux0 = 1;
  }

  for (unsigned j = 0; j <= SEGLEN / 15; j++) {
    if (hw_random8() <= SEGMENT.intensity) {
      for (size_t times = 0; times < 10; times++) { //attempt to spawn a new pixel 10 times
        unsigned i = hw_random16(SEGLEN);
        if (SEGENV.aux0) { //dissolve to primary/palette
          if (pixels[i] == SEGCOLOR(1)) {
            uint32_t c = color == SEGCOLOR(0) ? SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0) : color;
            if (SEGMENT.check2 && c == SEGCOLOR(1)) c ^= 0x00000001;  // change the color slightly so the effect doesn't get stuck in Complete mode if color is same as bkg color
            pixels[i] = c;
            break; //only spawn 1 new pixel per frame
          }
        } else { //dissolve to secondary
          if (pixels[i] != SEGCOLOR(1)) {
            pixels[i] = SEGCOLOR(1);
            break;
          }
        }
      }
    }
  }
  unsigned incompletePixels = 0;
  for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, pixels[i]); // fix for #4401
    if (SEGMENT.check2) {
      if (SEGENV.aux0) {
        if (pixels[i] == SEGCOLOR(1)) incompletePixels++;
      } else {
        if (pixels[i] != SEGCOLOR(1)) incompletePixels++;
      }
    }
  }

  if (SEGENV.step > (255 - SEGMENT.speed) + 15U) {
    SEGENV.aux0 = !SEGENV.aux0;
    SEGENV.step = 0;
  } else {
    if (SEGMENT.check2) {
      if (incompletePixels == 0)
        SEGENV.step++; // only advance step once all pixels have changed
    } else
      SEGENV.step++;
  }
}


/*
 * Blink several LEDs on and then off
 */
void mode_dissolve(void) {
  dissolve(SEGMENT.check1 ? SEGMENT.color_wheel(hw_random8()) : SEGCOLOR(0));
}
static const char _data_FX_MODE_DISSOLVE[] PROGMEM = "Dissolve@Repeat speed,Dissolve speed,,,,Random,Complete;!,!;!";


/*
 * Blink several LEDs on and then off in random colors
 */
void mode_dissolve_random(void) {
  dissolve(SEGMENT.color_wheel(hw_random8()));
}
static const char _data_FX_MODE_DISSOLVE_RANDOM[] PROGMEM = "Dissolve Rnd@Repeat speed,Dissolve speed;,!;!";

/*
 * Blinks one LED at a time.
 * Inspired by www.tweaking4all.com/hardware/arduino/adruino-led-strip-effects/
 */
void mode_sparkle(void) {
  if (!SEGMENT.check2) for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1));
  }
  uint32_t cycleTime = 10 + (255 - SEGMENT.speed)*2;
  uint32_t it = strip.now / cycleTime;
  if (it != SEGENV.step)
  {
    SEGENV.aux0 = hw_random16(SEGLEN); // aux0 stores the random led index
    SEGENV.step = it;
  }

  SEGMENT.setPixelColor(SEGENV.aux0, SEGCOLOR(0));
}
static const char _data_FX_MODE_SPARKLE[] PROGMEM = "Sparkle@!,,,,,,Overlay;!,!;!;;m12=0";

/*
 * Lights all LEDs in the color. Flashes single col 1 pixels randomly. (List name: Sparkle Dark)
 * Inspired by www.tweaking4all.com/hardware/arduino/adruino-led-strip-effects/
 */
void mode_flash_sparkle(void) {
  if (!SEGMENT.check2) for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
  }

  if (strip.now - SEGENV.aux0 > SEGENV.step) {
    if(hw_random8((255-SEGMENT.intensity) >> 4) == 0) {
      SEGMENT.setPixelColor(hw_random16(SEGLEN), SEGCOLOR(1)); //flash
    }
    SEGENV.step = strip.now;
    SEGENV.aux0 = 255-SEGMENT.speed;
  }
}
static const char _data_FX_MODE_FLASH_SPARKLE[] PROGMEM = "Sparkle Dark@!,!,,,,,Overlay;Bg,Fx;!;;m12=0";


/*
 * Like flash sparkle. With more flash.
 * Inspired by www.tweaking4all.com/hardware/arduino/adruino-led-strip-effects/
 */
void mode_hyper_sparkle(void) {
  if (!SEGMENT.check2) for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
  }

  if (strip.now - SEGENV.aux0 > SEGENV.step) {
    if (hw_random8((255-SEGMENT.intensity) >> 4) == 0) {
      int len = max(1, (int)SEGLEN/3);
      for (int i = 0; i < len; i++) {
        SEGMENT.setPixelColor(hw_random16(SEGLEN), SEGCOLOR(1));
      }
    }
    SEGENV.step = strip.now;
    SEGENV.aux0 = 255-SEGMENT.speed;
  }
}
static const char _data_FX_MODE_HYPER_SPARKLE[] PROGMEM = "Sparkle+@!,!,,,,,Overlay;Bg,Fx;!;;m12=0";


/*
 * Strobe effect with different strobe count and pause, controlled by speed.
 */
void mode_multi_strobe(void) {
  // AI: below section was generated by an AI
  // "* Color 1" palette resolves every sample to color 1, which equals the strobe
  // color, so the light would never appear to turn off. Use black as the off phase.
  const bool solidPalette = (SEGMENT.palette == 2);
  for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, solidPalette ? 0x000000 : SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1));
  }
  // AI: end

  SEGENV.aux0 = 50 + 20*(uint16_t)(255-SEGMENT.speed);
  unsigned count = 2 * ((SEGMENT.intensity / 10) + 1);
  if(SEGENV.aux1 < count) {
    if((SEGENV.aux1 & 1) == 0) {
      SEGMENT.fill(SEGCOLOR(0));
      SEGENV.aux0 = 15;
    } else {
      SEGENV.aux0 = 50;
    }
  }

  if (strip.now - SEGENV.aux0 > SEGENV.step) {
    SEGENV.aux1++;
    if (SEGENV.aux1 > count) SEGENV.aux1 = 0;
    SEGENV.step = strip.now;
  }
}
static const char _data_FX_MODE_MULTI_STROBE[] PROGMEM = "Strobe Mega@!,!;!,!;!;01";


/*
 * Android loading circle, refactored by @dedehai
 */
void mode_android(void) {
  if (!SEGENV.allocateData(sizeof(uint32_t))) FX_FALLBACK_STATIC;
  uint32_t* counter = reinterpret_cast<uint32_t*>(SEGENV.data);
  unsigned size = SEGENV.aux1 >> 1; // upper 15 bit
  unsigned shrinking = SEGENV.aux1 & 0x01; // lowest bit
  if(strip.now >= SEGENV.step) {
    SEGENV.step = strip.now + 3 + ((8 * (uint32_t)(255 - SEGMENT.speed)) / SEGLEN);
    if (size > (SEGMENT.intensity * SEGLEN) / 255)
      shrinking = 1;
    else if (size < 2)
      shrinking = 0;
    if (!shrinking) { // growing
      if ((*counter % 3) == 1)
        SEGENV.aux0++; // advance start position
      else
        size++;
    } else { // shrinking
      SEGENV.aux0++;
      if ((*counter % 3) != 1)
        size--;
    }
    SEGENV.aux1 = size << 1 | shrinking; // save back
    (*counter)++;
    if (SEGENV.aux0 >= SEGLEN) SEGENV.aux0 = 0;
  }
  uint32_t start = SEGENV.aux0;
  uint32_t end = (SEGENV.aux0 + size) % SEGLEN;
  for (unsigned i = 0; i < SEGLEN; i++) {
    if ((start < end && i >= start && i < end) || (start >= end && (i >= start || i < end)))
      SEGMENT.setPixelColor(i, SEGCOLOR(0));
    else
      SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1));
  }
}
static const char _data_FX_MODE_ANDROID[] PROGMEM = "Android@!,Width;!,!;!;;m12=1"; //vertical

/*
 * color chase function.
 * color1 = background color
 * color2 and color3 = colors of two adjacent leds
 */
static void chase(uint32_t color1, uint32_t color2, uint32_t color3, bool do_palette) {
  uint16_t counter = strip.now * ((SEGMENT.speed >> 2) + 1);
  uint16_t a = (counter * SEGLEN) >> 16;

  SEGENV.step = a;

  // Use intensity setting to vary chase up to 1/2 string length
  unsigned size = 1 + ((SEGMENT.intensity * SEGLEN) >> 10);

  uint16_t b = a + size; //"trail" of chase, filled with color1
  if (b > SEGLEN) b -= SEGLEN;
  uint16_t c = b + size;
  if (c > SEGLEN) c -= SEGLEN;

  //background
  if (do_palette)
  {
    // AI: below section was generated by an AI
    // "* Color 1" palette samples would equal the chase head color, making the
    // movement invisible. Draw the chase over black so it keeps running.
    if (SEGMENT.palette == 2) {
      SEGMENT.fill(0x000000);
    } else {
      for (unsigned i = 0; i < SEGLEN; i++) {
        SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1));
      }
    }
    // AI: end
  } else SEGMENT.fill(color1);

  //fill between points a and b with color2
  if (a < b)
  {
    for (unsigned i = a; i < b; i++)
      SEGMENT.setPixelColor(i, color2);
  } else {
    for (unsigned i = a; i < SEGLEN; i++) //fill until end
      SEGMENT.setPixelColor(i, color2);
    for (unsigned i = 0; i < b; i++) //fill from start until b
      SEGMENT.setPixelColor(i, color2);
  }

  //fill between points b and c with color2
  if (b < c)
  {
    for (unsigned i = b; i < c; i++)
      SEGMENT.setPixelColor(i, color3);
  } else {
    for (unsigned i = b; i < SEGLEN; i++) //fill until end
      SEGMENT.setPixelColor(i, color3);
    for (unsigned i = 0; i < c; i++) //fill from start until c
      SEGMENT.setPixelColor(i, color3);
  }
}


/*
 * Bicolor chase, more primary color.
 */
void mode_chase_color(void) {
  // AI: below section was generated by an AI
  // With the single-color palette, ignore leftover color 2/3 slots so the chase
  // head is exactly the primary color over the black background.
  const uint32_t head = (SEGMENT.palette == 2)
    ? SEGCOLOR(0)
    : ((SEGCOLOR(2)) ? SEGCOLOR(2) : SEGCOLOR(0));
  chase(SEGCOLOR(1), head, SEGCOLOR(0), true);
  // AI: end
}
static const char _data_FX_MODE_CHASE_COLOR[] PROGMEM = "Chase@!,Width;!,!,!;!";


/*
 * Primary running followed by random color.
 */
void mode_chase_random(void) {
  chase(SEGCOLOR(1), (SEGCOLOR(2)) ? SEGCOLOR(2) : SEGCOLOR(0), SEGCOLOR(0), false);
}
static const char _data_FX_MODE_CHASE_RANDOM[] PROGMEM = "Chase Random@!,Width;!,,!;!";


/*
 * Primary, secondary running on rainbow.
 */
void mode_chase_rainbow(void) {
  unsigned color_sep = 256 / SEGLEN;
  if (color_sep == 0) color_sep = 1;                                           // correction for segments longer than 256 LEDs
  unsigned color_index = SEGENV.call & 0xFF;
  uint32_t color = SEGMENT.color_wheel(((SEGENV.step * color_sep) + color_index) & 0xFF);

  chase(color, SEGCOLOR(0), SEGCOLOR(1), false);
}
static const char _data_FX_MODE_CHASE_RAINBOW[] PROGMEM = "Chase Rainbow@!,Width;!,!;!";


/*
 * Primary running on rainbow.
 */
void mode_chase_rainbow_white(void) {
  uint16_t n = SEGENV.step;
  uint16_t m = (SEGENV.step + 1) % SEGLEN;
  uint32_t color2 = SEGMENT.color_wheel(((n * 256 / SEGLEN) + (SEGENV.call & 0xFF)) & 0xFF);
  uint32_t color3 = SEGMENT.color_wheel(((m * 256 / SEGLEN) + (SEGENV.call & 0xFF)) & 0xFF);

  chase(SEGCOLOR(0), color2, color3, false);
}
static const char _data_FX_MODE_CHASE_RAINBOW_WHITE[] PROGMEM = "Rainbow Runner@!,Size;Bg;!";


/*
 * Red - Amber - Green - Blue lights running
 */
void mode_colorful(void) {
  // 固定 4 段颜色：9 列布局与 4 不整除，四段铺色才会形成倾斜流动，
  // 不会再因为强度越过 64% 而退化成 3 段（3 整除 9 列 → 垂直单色条纹）。
  const unsigned numColors = 4;
  uint32_t cols[2*numColors];

  // 只有「* Color 1」(2 号) 是真正的单色模板；3/4/5 号分别是 1&2、渐层、仅色槽，
  // 必须保留多色。若把它们也当单色压平，会丢掉次色/三色，表现为“选了多色模板还是单色”。
  const bool solidPalette = (SEGMENT.palette == 2);
  if (SEGMENT.palette) {
    for (unsigned i = 0; i < numColors; i++)
      cols[i] = SEGMENT.color_from_palette(i*64, false, true, 255);
  } else {
    cols[0] = 0x00FF0000; cols[1] = 0x00EEBB00;
    cols[2] = 0x0000EE00; cols[3] = 0x000077CC;
  }

  if (solidPalette) {
    // 单色模板：颜色固定为所选主色，用移动的正弦亮度坡度制造“倾斜流动”而不是常亮。
    // 坡度随 speed 加快/变慢，intensity 调节起伏幅度。
    const uint32_t base = SEGCOLOR(0);
    const uint8_t phase = (uint8_t)(strip.now / (4U + ((255U - SEGMENT.speed) * 60U) / 255U));
    const uint8_t span = 96 + (SEGMENT.intensity * 96) / 255; // 96..192 亮度起伏幅度
    for (unsigned i = 0; i < SEGLEN; i++) {
      uint8_t wave = sin8_t((uint8_t)((i * 256U) / max(1U, (unsigned)SEGLEN) + phase));
      uint8_t bri = 255 - (uint8_t)(((255 - wave) * span) / 255);
      SEGMENT.setPixelColor(i, color_fade(base, bri));
    }
    return;
  }

  // 强度=柔和度：连续向白色靠拢，不再有 64% 处的配色跳变。
  const uint8_t softness = (uint8_t)((SEGMENT.intensity * 160U) / 255U);
  if (softness) {
    for (unsigned i = 0; i < numColors; i++) cols[i] = color_blend(cols[i], WHITE, softness);
  }
  for (size_t i = numColors; i < numColors*2 -1U; i++) cols[i] = cols[i-numColors];

  uint32_t cycleTime = 50 + (8 * (uint32_t)(255 - SEGMENT.speed));
  uint32_t it = strip.now / cycleTime;
  if (it != SEGENV.step)
  {
    if (SEGMENT.speed > 0) SEGENV.aux0++;
    if (SEGENV.aux0 >= numColors) SEGENV.aux0 = 0;
    SEGENV.step = it;
  }

  for (unsigned i = 0; i < SEGLEN; i+= numColors)
  {
    for (unsigned j = 0; j < numColors; j++) SEGMENT.setPixelColor(i + j, cols[SEGENV.aux0 + j]);
  }
}
static const char _data_FX_MODE_COLORFUL[] PROGMEM = "Colorful@!,Softness;1,2,3;!";


/*
 * Emulates a traffic light.
 */
void mode_traffic_light(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  for (unsigned i=0; i < SEGLEN; i++)
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1));
  uint32_t mdelay = 500;
  for (unsigned i = 0; i < SEGLEN-2 ; i+=3)
  {
    switch (SEGENV.aux0)
    {
      case 0: SEGMENT.setPixelColor(i, 0x00FF0000); mdelay = 150 + (100 * (uint32_t)(255 - SEGMENT.speed));break;
      case 1: SEGMENT.setPixelColor(i, 0x00FF0000); mdelay = 150 + (20 * (uint32_t)(255 - SEGMENT.speed)); SEGMENT.setPixelColor(i+1, 0x00EECC00); break;
      case 2: SEGMENT.setPixelColor(i+2, 0x0000FF00); mdelay = 150 + (100 * (uint32_t)(255 - SEGMENT.speed));break;
      case 3: SEGMENT.setPixelColor(i+1, gamma32inv(0x00EECC00)); mdelay = 150 + (20 * (uint32_t)(255 - SEGMENT.speed));break; // gamma inversion to restore original pre 16.0 looks
    }
  }

  if (strip.now - SEGENV.step > mdelay)
  {
    SEGENV.aux0++;
    if (SEGENV.aux0 == 1 && SEGMENT.intensity > 140) SEGENV.aux0 = 2; //skip Red + Amber, to get US-style sequence
    if (SEGENV.aux0 > 3) SEGENV.aux0 = 0;
    SEGENV.step = strip.now;
  }
}
static const char _data_FX_MODE_TRAFFIC_LIGHT[] PROGMEM = "Traffic Light@!,US style;,!;!";


/*
 * Sec flashes running on prim.
 */
#define FLASH_COUNT 4
void mode_chase_flash(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned now = strip.now; // save time for delay calculation
  bool advance = true;
  unsigned flash_step = SEGENV.aux1 % ((FLASH_COUNT * 2) + 1);
  if (now < SEGENV.step)
    advance = false; // limit update rate but render every frame for smooth transitions
  else
    SEGENV.aux1++;

  for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
  }
  unsigned index = SEGENV.aux0;
  unsigned n = index;
  unsigned m = (index + 1) % SEGLEN;

  unsigned delay = 10 + ((30 * (uint16_t)(255 - SEGMENT.speed)) / SEGLEN);
  if(flash_step < (FLASH_COUNT * 2)) {
    if(flash_step % 2 == 0) {
      SEGMENT.setPixelColor( n, SEGCOLOR(1));
      SEGMENT.setPixelColor( m, SEGCOLOR(1));
      delay = 20;
    } else {
      delay = 30;
    }
  } else if (advance) {
    SEGENV.aux0 = m; // advance to next position
  }
  if (advance)
    SEGENV.step = now + delay; // set next update time
}
static const char _data_FX_MODE_CHASE_FLASH[] PROGMEM = "Chase Flash@!;Bg,Fx;!";


/*
 * Prim flashes running, followed by random color.
 */
void mode_chase_flash_random(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned now = strip.now; // save time for delay calculation
  bool advance = true;
  if (now < SEGENV.step) {
    SEGENV.call--; // revert increment to skip moving the animation forward and just render the same frame again
    advance = false;
  }
  unsigned flash_step = SEGENV.call % ((FLASH_COUNT * 2) + 1);

  for (int i = 0; i < SEGENV.aux1; i++) {
    SEGMENT.setPixelColor(i, SEGMENT.color_wheel(SEGENV.aux0));
  }

  unsigned delay = 1 + ((10 * (uint16_t)(255 - SEGMENT.speed)) / SEGLEN);
  if(flash_step < (FLASH_COUNT * 2)) {
    unsigned n = SEGENV.aux1;
    unsigned m = (SEGENV.aux1 + 1) % SEGLEN;
    if(flash_step % 2 == 0) {
      SEGMENT.setPixelColor( n, SEGCOLOR(0));
      SEGMENT.setPixelColor( m, SEGCOLOR(0));
      delay = 20;
    } else {
      SEGMENT.setPixelColor( n, SEGMENT.color_wheel(SEGENV.aux0));
      SEGMENT.setPixelColor( m, SEGCOLOR(1));
      delay = 30;
    }
  } else if (advance) {
    SEGENV.aux1 = (SEGENV.aux1 + 1) % SEGLEN;

    if (SEGENV.aux1 == 0) {
      SEGENV.aux0 = get_random_wheel_index(SEGENV.aux0);
    }
  }
  if (advance)
    SEGENV.step = now + delay; // set next update time
}
static const char _data_FX_MODE_CHASE_FLASH_RANDOM[] PROGMEM = "Chase Flash Rnd@!;!,!;!";


/*
 * Alternating color/sec pixels running.
 */
void mode_running_color(void) {
  running(SEGCOLOR(0), SEGCOLOR(1));
}
static const char _data_FX_MODE_RUNNING_COLOR[] PROGMEM = "Chase 2@!,Width;!,!;!";


/*
 * Random colored pixels running. ("Stream")
 */
void mode_running_random(void) {
  uint32_t cycleTime = 25 + (3 * (uint32_t)(255 - SEGMENT.speed));
  uint32_t it = strip.now / cycleTime;
  if (SEGENV.call == 0) SEGENV.aux0 = hw_random(); // random seed for PRNG on start

  unsigned zoneSize = ((255-SEGMENT.intensity) >> 4) +1;
  uint16_t PRNG16 = SEGENV.aux0;

  unsigned z = it % zoneSize;
  bool nzone = (!z && (it & 0xFFFF) != SEGENV.aux1);
  for (int i=SEGLEN-1; i >= 0; i--) {
    if (nzone || z >= zoneSize) {
      unsigned lastrand = PRNG16 >> 8;
      int16_t diff = 0;
      while (abs(diff) < 42) { // make sure the difference between adjacent colors is big enough
        PRNG16 = (uint16_t)(PRNG16 * 2053) + 13849; // next zone, next 'random' number
        diff = (PRNG16 >> 8) - lastrand;
      }
      if (nzone) {
        SEGENV.aux0 = PRNG16; // save next starting seed
        nzone = false;
      }
      z = 0;
    }
    SEGMENT.setPixelColor(i, SEGMENT.color_wheel(PRNG16 >> 8));
    z++;
  }

  SEGENV.aux1 = it & 0xFFFF;
}
static const char _data_FX_MODE_RUNNING_RANDOM[] PROGMEM = "Stream@!,Zone size;;!";


/*
 * K.I.T.T.
 */
void mode_larson_scanner(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;

  const unsigned speed  = FRAMETIME * map(SEGMENT.speed, 0, 255, 96, 2); // map into useful range
  const unsigned pixels = SEGLEN / speed; // how many pixels to advance per frame

  SEGMENT.fade_out(255-SEGMENT.intensity);

  if (SEGENV.step > strip.now) return;  // we have a pause

  unsigned index = SEGENV.aux1 + pixels;
  // are we slow enough to use frames per pixel?
  if (pixels == 0) {
    const unsigned frames = speed / SEGLEN; // how many frames per 1 pixel
    if (SEGENV.step++ < frames) return;
    SEGENV.step = 0;
    index++;
  }

  if (index > SEGLEN) {

    SEGENV.aux0 = !SEGENV.aux0; // change direction
    SEGENV.aux1 = 0;            // reset position
    // set delay
    if (SEGENV.aux0 || SEGMENT.check2) SEGENV.step = strip.now + SEGMENT.custom1 * 25; // multiply by 25ms
    else SEGENV.step = 0;

  } else {

    // paint as many pixels as needed
    for (unsigned i = SEGENV.aux1; i < index; i++) {
      unsigned j = (SEGENV.aux0) ? i : SEGLEN - 1 - i;
      uint32_t c = SEGMENT.color_from_palette(j, true, PALETTE_SOLID_WRAP, 0);
      SEGMENT.setPixelColor(j, c);
      if (SEGMENT.check1) {
        SEGMENT.setPixelColor(SEGLEN - 1 - j, SEGCOLOR(2) ? SEGCOLOR(2) : c);
      }
    }
    SEGENV.aux1 = index;
  }
}
static const char _data_FX_MODE_LARSON_SCANNER[] PROGMEM = "Scanner@!,Trail,Delay,,,Dual,Bi-delay;!,!,!;!;;m12=0,c1=0";

/*
 * Creates two Larson scanners moving in opposite directions
 * Custom mode by Keith Lord: https://github.com/kitesurfer1404/WS2812FX/blob/master/src/custom/DualLarson.h
 */
void mode_dual_larson_scanner(void){
  SEGMENT.check1 = true;
  mode_larson_scanner();
}
static const char _data_FX_MODE_DUAL_LARSON_SCANNER[] PROGMEM = "Scanner Dual@!,Trail,Delay,,,Dual,Bi-delay;!,!,!;!;;m12=0,c1=0";

/*
 * Firing comets from one end. "Lighthouse"
 */
void mode_comet(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned counter = (strip.now * ((SEGMENT.speed >>2) +1)) & 0xFFFF;
  unsigned index = (counter * SEGLEN) >> 16;
  if (SEGENV.call == 0) SEGENV.aux0 = index;

  SEGMENT.fade_out(SEGMENT.intensity);

  SEGMENT.setPixelColor( index, SEGMENT.color_from_palette(index, true, PALETTE_SOLID_WRAP, 0));
  if (index > SEGENV.aux0) {
    for (unsigned i = SEGENV.aux0; i < index ; i++) {
       SEGMENT.setPixelColor( i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
    }
  } else if (index < SEGENV.aux0 && index < 10) {
    for (unsigned i = 0; i < index ; i++) {
       SEGMENT.setPixelColor( i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
    }
  }
  SEGENV.aux0 = index++;
}
static const char _data_FX_MODE_COMET[] PROGMEM = "Lighthouse@!,Fade rate;!,!;!";

/*
 * Fireworks function.
 */
void mode_fireworks() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const uint16_t width  = SEGMENT.is2D() ? SEG_W : SEGLEN;
  const uint16_t height = SEG_H;

  if (SEGENV.call == 0) {
    SEGENV.aux0 = UINT16_MAX;
    SEGENV.aux1 = UINT16_MAX;
  }
  SEGMENT.fade_out(128);

  uint8_t x = SEGENV.aux0%width, y = SEGENV.aux0/width; // 2D coordinates stored in upper and lower byte
  if (!SEGENV.step) {
    // fireworks mode (blur flares)
    bool valid1 = (SEGENV.aux0 < width*height);
    bool valid2 = (SEGENV.aux1 < width*height);
    uint32_t sv1 = 0, sv2 = 0;
    if (valid1) sv1 = SEGMENT.is2D() ? SEGMENT.getPixelColorXY(x, y) : SEGMENT.getPixelColor(SEGENV.aux0); // get spark color
    if (valid2) sv2 = SEGMENT.is2D() ? SEGMENT.getPixelColorXY(x, y) : SEGMENT.getPixelColor(SEGENV.aux1);
    SEGMENT.blur(16); // used in mode_rain()
    if (valid1) { if (SEGMENT.is2D()) SEGMENT.setPixelColorXY(x, y, sv1); else SEGMENT.setPixelColor(SEGENV.aux0, sv1); } // restore spark color after blur
    if (valid2) { if (SEGMENT.is2D()) SEGMENT.setPixelColorXY(x, y, sv2); else SEGMENT.setPixelColor(SEGENV.aux1, sv2); } // restore old spark color after blur
  }

  for (int i=0; i<max(1, width/20); i++) {
    if (hw_random8(129 - (SEGMENT.intensity >> 1)) == 0) {
      uint16_t index = hw_random16(width*height);
      x = index % width;
      y = index / width;
      uint32_t col = SEGMENT.color_from_palette(hw_random8(), false, false, 0);
      if (SEGMENT.is2D()) SEGMENT.setPixelColorXY(x, y, col);
      else                SEGMENT.setPixelColor(index, col);
      SEGENV.aux1 = SEGENV.aux0;  // old spark
      SEGENV.aux0 = index;        // remember where spark occurred
    }
  }
}
static const char _data_FX_MODE_FIREWORKS[] PROGMEM = "Fireworks@,Frequency;!,!;!;12;ix=192,pal=11";

//Twinkling LEDs running. Inspired by https://github.com/kitesurfer1404/WS2812FX/blob/master/src/custom/Rain.h
void mode_rain() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const unsigned width  = SEG_W;
  const unsigned height = SEG_H;
  SEGENV.step += FRAMETIME;
  if (SEGENV.call && SEGENV.step > SPEED_FORMULA_L) {
    SEGENV.step = 1;
    if (SEGMENT.is2D()) {
      //uint32_t ctemp[width];
      //for (int i = 0; i<width; i++) ctemp[i] = SEGMENT.getPixelColorXY(i, height-1);
      SEGMENT.move(6, 1, true);  // move all pixels down
      //for (int i = 0; i<width; i++) SEGMENT.setPixelColorXY(i, 0, ctemp[i]); // wrap around
      SEGENV.aux0 = (SEGENV.aux0 % width) + (SEGENV.aux0 / width + 1) * width;
      SEGENV.aux1 = (SEGENV.aux1 % width) + (SEGENV.aux1 / width + 1) * width;
    } else {
      //shift all leds left
      uint32_t ctemp = SEGMENT.getPixelColor(0);
      for (unsigned i = 0; i < SEGLEN - 1; i++) {
        SEGMENT.setPixelColor(i, SEGMENT.getPixelColor(i+1));
      }
      SEGMENT.setPixelColor(SEGLEN -1, ctemp); // wrap around
      SEGENV.aux0++;  // increase spark index
      SEGENV.aux1++;
    }
    if (SEGENV.aux0 == 0) SEGENV.aux0 = UINT16_MAX; // reset previous spark position
    if (SEGENV.aux1 == 0) SEGENV.aux0 = UINT16_MAX; // reset previous spark position
    if (SEGENV.aux0 >= width*height) SEGENV.aux0 = 0;     // ignore
    if (SEGENV.aux1 >= width*height) SEGENV.aux1 = 0;
  }
  mode_fireworks();
}
static const char _data_FX_MODE_RAIN[] PROGMEM = "Rain@!,Spawning rate;!,!;!;12;ix=128,pal=0";


/*
 * Gradient run base function
 */
void gradient_base(bool loading) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  uint16_t counter = strip.now * ((SEGMENT.speed >> 2) + 1);
  uint16_t pp = (counter * SEGLEN) >> 16;
  if (SEGENV.call == 0) pp = 0;
  int val; //0 = sec 1 = pri
  int brd = 1 + loading ? SEGMENT.intensity/2 : SEGMENT.intensity/4;
  //if (brd < 1) brd = 1;
  int p1 = pp-SEGLEN;
  int p2 = pp+SEGLEN;

  for (int i = 0; i < (int)SEGLEN; i++) {
    if (loading) {
      val = abs(((i>pp) ? p2:pp) - i);
    } else {
      val = min(abs(pp-i),min(abs(p1-i),abs(p2-i)));
    }
    val = (brd > val) ? (val * 255) / brd : 255;
    SEGMENT.setPixelColor(i, color_blend(SEGCOLOR(0), SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1), uint8_t(val)));
  }
}


/*
 * Gradient run
 */
void mode_gradient(void) {
  gradient_base(false);
}
static const char _data_FX_MODE_GRADIENT[] PROGMEM = "Gradient@!,Spread;!,!;!;;ix=16";


/*
 * Gradient run with hard transition
 */
void mode_loading(void) {
  gradient_base(true);
}
static const char _data_FX_MODE_LOADING[] PROGMEM = "Loading@!,Fade;!,!;!;;ix=16";

/*
 * Two dots running
 */
void mode_two_dots() {
 if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned delay = 1 + (FRAMETIME<<3) / SEGLEN;  // longer segments should change faster
  uint32_t it = strip.now / map(SEGMENT.speed, 0, 255, delay<<4, delay);
  unsigned offset = it % SEGLEN;
  unsigned width = ((SEGLEN*(SEGMENT.intensity+1))>>9); //max width is half the strip
  if (!width) width = 1;
  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(2));
  const uint32_t color1 = SEGCOLOR(0);
  const uint32_t color2 = (SEGCOLOR(1) == SEGCOLOR(2)) ? color1 : SEGCOLOR(1);
  for (unsigned i = 0; i < width; i++) {
    unsigned indexR = (offset + i) % SEGLEN;
    unsigned indexB = (offset + i + (SEGLEN>>1)) % SEGLEN;
    SEGMENT.setPixelColor(indexR, color1);
    SEGMENT.setPixelColor(indexB, color2);
  }
}
static const char _data_FX_MODE_TWO_DOTS[] PROGMEM = "Two Dots@!,Dot size,,,,,Overlay;1,2,Bg;!";


/*
 * Fairy, inspired by https://www.youtube.com/watch?v=zeOw5MZWq24
 */
//4 bytes
typedef struct Flasher {
  uint16_t stateStart;
  uint8_t stateDur;
  bool stateOn;
} flasher;

#define FLASHERS_PER_ZONE 6
#define MAX_SHIMMER 92

void mode_fairy() {
  // 白色常亮底 + 绿色闪烁光点；强度控制光点数量，速度控制闪烁节奏。
  // 颜色固定，不读取调色板与颜色槽（产品要求：只有白底上的绿色光点）。
  const uint32_t baseColor = 0x00FFFFFF; // 常亮白
  const uint32_t dotColor  = 0x0000FF3C; // 绿色光点
  SEGMENT.fill(baseColor);
  if (SEGMENT.intensity == 0 || SEGLEN == 0) return;

  // 光点数量：强度 0..255 映射到 1..SEGLEN/6
  const unsigned maxFlashers = max(1U, (unsigned)SEGLEN / 6U);
  const unsigned numFlashers = 1 + (SEGMENT.intensity * (maxFlashers - 1)) / 255;

  // 闪烁周期：速度越大越短（400ms .. 3460ms）
  const uint16_t period = 400 + (uint16_t)(255 - SEGMENT.speed) * 12;
  const uint16_t now16 = (uint16_t)strip.now;

  for (unsigned f = 0; f < numFlashers; f++) {
    // 均匀铺开，并用每个光点的相位错开闪烁
    const unsigned pos = (f * (unsigned)SEGLEN) / numFlashers;
    const uint16_t phase = (uint16_t)(((now16 + f * 733U) % period) * 256U / period);
    const uint8_t wave = sin8_t((uint8_t)phase);
    // 只在正弦波峰附近点亮，形成短促的绿色闪点
    const uint8_t bri = (wave > 168) ? (uint8_t)min(255, (wave - 168) * 6) : 0;
    if (bri) SEGMENT.setPixelColor(pos, color_blend(baseColor, dotColor, bri));
  }
}
static const char _data_FX_MODE_FAIRY[] PROGMEM = "Fairy@Blink speed,# of dots;;!";


/*
 * Fairytwinkle. Like Colortwinkle, but starting from all lit and not relying on strip.getPixelColor
 * Warning: Uses 4 bytes of segment data per pixel
 */
void mode_fairytwinkle() {
  unsigned dataSize = sizeof(flasher) * SEGLEN;
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  Flasher* flashers = reinterpret_cast<Flasher*>(SEGENV.data);
  unsigned now16 = strip.now & 0xFFFF;
  uint16_t PRNG16 = 5100 + strip.getCurrSegmentId();

  unsigned riseFallTime = 400 + (255-SEGMENT.speed)*3;
  unsigned maxDur = riseFallTime/100 + ((255 - SEGMENT.intensity) >> 2) + 13 + ((255 - SEGMENT.intensity) >> 1);

  for (unsigned f = 0; f < SEGLEN; f++) {
    uint16_t stateTime = now16 - flashers[f].stateStart;
    //random on/off time reached, switch state
    if (stateTime > flashers[f].stateDur * 100) {
      flashers[f].stateOn = !flashers[f].stateOn;
      bool init = !flashers[f].stateDur;
      if (flashers[f].stateOn) {
        flashers[f].stateDur = riseFallTime/100 + ((255 - SEGMENT.intensity) >> 2) + hw_random8(12 + ((255 - SEGMENT.intensity) >> 1)) +1;
      } else {
        flashers[f].stateDur = riseFallTime/100 + hw_random8(3 + ((255 - SEGMENT.speed) >> 6)) +1;
      }
      flashers[f].stateStart = now16;
      stateTime = 0;
      if (init) {
        flashers[f].stateStart -= riseFallTime; //start lit
        flashers[f].stateDur = riseFallTime/100 + hw_random8(12 + ((255 - SEGMENT.intensity) >> 1)) +5; //fire up a little quicker
        stateTime = riseFallTime;
      }
    }
    if (flashers[f].stateOn && flashers[f].stateDur > maxDur) flashers[f].stateDur = maxDur; //react more quickly on intensity change
    if (stateTime > riseFallTime) stateTime = riseFallTime; //for flasher brightness calculation, fades in first 255 ms of state
    unsigned fadeprog = 255 - ((stateTime * 255) / riseFallTime);
    uint8_t flasherBri = (flashers[f].stateOn) ? 255-gamma8(fadeprog) : gamma8(fadeprog);
    unsigned lastR = PRNG16;
    unsigned diff = 0;
    while (diff < 0x4000) { //make sure colors of two adjacent LEDs differ enough
      PRNG16 = (uint16_t)(PRNG16 * 2053) + 1384; //next 'random' number
      diff = (PRNG16 > lastR) ? PRNG16 - lastR : lastR - PRNG16;
    }
    SEGMENT.setPixelColor(f, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(PRNG16 >> 8, false, false, 0), flasherBri));
  }
}
static const char _data_FX_MODE_FAIRYTWINKLE[] PROGMEM = "Fairytwinkle@!,!;!,!;!;;m12=0"; //pixels


/*
 * Tricolor chase function
 */
void tricolor_chase(uint32_t color1, uint32_t color2) {
  uint32_t cycleTime = 50 + ((255 - SEGMENT.speed)<<1);
  uint32_t it = strip.now / cycleTime;  // iterator
  unsigned width = (1 + (SEGMENT.intensity>>4)); // value of 1-16 for each colour
  unsigned index = it % (width*3);

  for (unsigned i = 0; i < SEGLEN; i++, index++) {
    if (index > (width*3)-1) index = 0;

    uint32_t color = color1;
    if (index > (width<<1)-1) color = SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 1);
    else if (index > width-1) color = color2;

    SEGMENT.setPixelColor(SEGLEN - i -1, color);
  }
}


/*
 * ICU mode
 */
void mode_icu(void) {
  // states: 0 = pause1, 1 = blink, 2 = pause2, 3 = move

  uint16_t now = strip.now; // save time for delay calculation, use low16 bits only
  unsigned dest = SEGENV.aux1;
  unsigned space = (SEGMENT.intensity >> 3) +2;
  uint16_t state = SEGENV.step >> 16; // upper bytes of step store current state
  uint16_t nextUpdate = SEGENV.step & 0xFFFF; // lower bytes store time for next update

  byte pindex = map(dest, 0, SEGLEN-SEGLEN/space, 0, 255);
  uint32_t col = SEGMENT.color_from_palette(pindex, false, false, 0);
  uint32_t bgcol = SEGMENT.check2 ? BLACK : SEGCOLOR(1);
  SEGMENT.fill(bgcol); // apply background color or clear
  // draw eyes if not blinking
  if (state != 1) {
    SEGMENT.setPixelColor(dest, col);
    SEGMENT.setPixelColor(dest + SEGLEN/space, col);
    // render next position if moving
    if (state == 3) {
      if(SEGENV.aux0 > SEGENV.aux1) {
        dest++;
      } else if (SEGENV.aux0 < SEGENV.aux1) {
        dest--;
      }
      SEGMENT.setPixelColor(dest, col);
      SEGMENT.setPixelColor(dest + SEGLEN/space, col);
    }
  }

  // update state
  if ((int16_t)(now - nextUpdate) >= 0) { // time to update, cast to int to handle wraparound properly
    switch (state) {
      case 0: // pause part 1
        // first pause part finished, blink or pause some more
        state++;
        if(hw_random8(6) == 0) { // blink once in a while
          nextUpdate = uint16_t(now + 200);
          break;
        }
        // fall through if not blinking
      case 1: // blink
        // not blinking or finished blinking -> pause part 2
        nextUpdate = uint16_t(now + 500 + hw_random16(1000));
        state++;
        break;
      case 2: // pause part 2
        // pause finished, move
        SEGENV.aux0 = hw_random16(SEGLEN-SEGLEN/space); // choose a new destination
        nextUpdate = now;
        state++;
        break;
      default: // move (state 3)
        SEGENV.aux1 = dest; // update destination to moved position
        nextUpdate = uint16_t(now + SPEED_FORMULA_L);
        if (SEGENV.aux0 == dest) {
          // reached destination
          nextUpdate = uint16_t(now + 500 + hw_random16(1000));
          state = 0;
        }
        break;
    }
  }

  // use upper bits of SEGENV.step to store current state, lower bits for next update time
  SEGENV.step = (state << 16) | nextUpdate;
}
static const char _data_FX_MODE_ICU[] PROGMEM = "ICU@!,!,,,,,Overlay;!,!;!";


/*
 * Custom mode by Aircoookie. Color Wipe, but with 3 colors
 */
void mode_tricolor_wipe(void) {
  uint32_t cycleTime = 1000 + (255 - SEGMENT.speed)*200;
  uint32_t perc = strip.now % cycleTime;
  unsigned prog = (perc * 65535) / cycleTime;
  unsigned ledIndex = (prog * SEGLEN * 3) >> 16;
  unsigned ledOffset = ledIndex;

  for (unsigned i = 0; i < SEGLEN; i++)
  {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 2));
  }

  if(ledIndex < SEGLEN) { //wipe from 0 to 1
    for (unsigned i = 0; i < SEGLEN; i++)
    {
      SEGMENT.setPixelColor(i, (i > ledOffset)? SEGCOLOR(0) : SEGCOLOR(1));
    }
  } else if (ledIndex < SEGLEN*2) { //wipe from 1 to 2
    ledOffset = ledIndex - SEGLEN;
    for (unsigned i = ledOffset +1; i < SEGLEN; i++)
    {
      SEGMENT.setPixelColor(i, SEGCOLOR(1));
    }
  } else //wipe from 2 to 0
  {
    ledOffset = ledIndex - SEGLEN*2;
    for (unsigned i = 0; i <= ledOffset; i++)
    {
      SEGMENT.setPixelColor(i, SEGCOLOR(0));
    }
  }
}
static const char _data_FX_MODE_TRICOLOR_WIPE[] PROGMEM = "Tri Wipe@!;1,2,3;!";


/*
 * Creates random comets
 * Custom mode by Keith Lord: https://github.com/kitesurfer1404/WS2812FX/blob/master/src/custom/MultiComet.h
 */
#define MAX_COMETS 8
void mode_multi_comet(void) {
  uint32_t cycleTime = 10 + (uint32_t)(255 - SEGMENT.speed);
  uint32_t it = strip.now / cycleTime;
  if (SEGENV.step == it) return;
  if (!SEGENV.allocateData(sizeof(uint16_t) * MAX_COMETS)) FX_FALLBACK_STATIC; //allocation failed

  SEGMENT.fade_out(SEGMENT.intensity/2 + 128);

  uint16_t* comets = reinterpret_cast<uint16_t*>(SEGENV.data);

  for (unsigned i=0; i < MAX_COMETS; i++) {
    if(comets[i] < SEGLEN) {
      unsigned index = comets[i];
      if (SEGCOLOR(2) != 0)
      {
        SEGMENT.setPixelColor(index, i % 2 ? SEGMENT.color_from_palette(index, true, PALETTE_SOLID_WRAP, 0) : SEGCOLOR(2));
      } else
      {
        SEGMENT.setPixelColor(index, SEGMENT.color_from_palette(index, true, PALETTE_SOLID_WRAP, 0));
      }
      comets[i]++;
    } else {
      if(!hw_random16(SEGLEN)) {
        comets[i] = 0;
      }
    }
  }

  SEGENV.step = it;
}
static const char _data_FX_MODE_MULTI_COMET[] PROGMEM = "Multi Comet@!,Fade;!,!;!;1";
#undef MAX_COMETS

/*
 * Running random pixels ("Stream 2")
 * Custom mode by Keith Lord: https://github.com/kitesurfer1404/WS2812FX/blob/master/src/custom/RandomChase.h
 */
void mode_random_chase(void) {
  if (SEGENV.call == 0) {
    SEGENV.step = RGBW32(prng.random8(), prng.random8(), prng.random8(), 0);
    SEGENV.aux0 = prng.random16();
  }
  unsigned prevSeed = prng.getSeed(); // save seed so we can restore it at the end of the function
  uint32_t cycleTime = 25 + (3 * (uint32_t)(255 - SEGMENT.speed));
  uint32_t it = strip.now / cycleTime;
  uint32_t color = SEGENV.step;
  prng.setSeed(SEGENV.aux0);

  for (int i = SEGLEN -1; i >= 0; i--) {
    uint8_t r = prng.random8(6) != 0 ? (color >> 16 & 0xFF) : prng.random8();
    uint8_t g = prng.random8(6) != 0 ? (color >> 8  & 0xFF) : prng.random8();
    uint8_t b = prng.random8(6) != 0 ? (color       & 0xFF) : prng.random8();
    color = RGBW32(r, g, b, 0);
    SEGMENT.setPixelColor(i, color);
    if (i == SEGLEN -1U && SEGENV.aux1 != (it & 0xFFFFU)) { //new first color in next frame
      SEGENV.step = color;
      SEGENV.aux0 = prng.getSeed();
    }
  }

  SEGENV.aux1 = it & 0xFFFF;

  prng.setSeed(prevSeed); // restore original seed so other effects can use "random" PRNG
}
static const char _data_FX_MODE_RANDOM_CHASE[] PROGMEM = "Stream 2@!;;";


//7 bytes
typedef struct Oscillator {
  uint16_t pos;
  uint8_t  size;
  int8_t   dir;
  uint8_t  speed;
} oscillator;

/*
/  Oscillating bars of color, updated with standard framerate
*/
void mode_oscillate(void) {
  constexpr unsigned numOscillators = 3;
  constexpr unsigned dataSize = sizeof(oscillator) * numOscillators;

  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  Oscillator* oscillators = reinterpret_cast<Oscillator*>(SEGENV.data);

  if (SEGENV.call == 0)
  {
    oscillators[0] = {(uint16_t)(SEGLEN/4),   (uint8_t)(SEGLEN/8),  1, 1};
    oscillators[1] = {(uint16_t)(SEGLEN/4*3), (uint8_t)(SEGLEN/8),  1, 2};
    oscillators[2] = {(uint16_t)(SEGLEN/4*2), (uint8_t)(SEGLEN/8), -1, 1};
  }

  uint32_t cycleTime = 20 + (2 * (uint32_t)(255 - SEGMENT.speed));
  uint32_t it = strip.now / cycleTime;

  for (unsigned i = 0; i < numOscillators; i++) {
    // if the counter has increased, move the oscillator by the random step
    if (it != SEGENV.step) oscillators[i].pos += oscillators[i].dir * oscillators[i].speed;
    oscillators[i].size = SEGLEN/(3+SEGMENT.intensity/8);
    if((oscillators[i].dir == -1) && (oscillators[i].pos > SEGLEN << 1)) { // use integer overflow
      oscillators[i].pos = 0;
      oscillators[i].dir = 1;
      // make bigger steps for faster speeds
      oscillators[i].speed = SEGMENT.speed > 100 ? hw_random8(2, 4):hw_random8(1, 3);
    }
    if((oscillators[i].dir == 1) && (oscillators[i].pos >= (SEGLEN - 1))) {
      oscillators[i].pos = SEGLEN - 1;
      oscillators[i].dir = -1;
      oscillators[i].speed = SEGMENT.speed > 100 ? hw_random8(2, 4):hw_random8(1, 3);
    }
  }

  for (unsigned i = 0; i < SEGLEN; i++) {
    uint32_t color = BLACK;
    for (unsigned j = 0; j < numOscillators; j++) {
      if((int)i >= (int)oscillators[j].pos - oscillators[j].size && i <= oscillators[j].pos + oscillators[j].size) {
        color = (color == BLACK) ? SEGCOLOR(j) : color_blend(color, SEGCOLOR(j), uint8_t(128));
      }
    }
    SEGMENT.setPixelColor(i, color);
  }

  SEGENV.step = it;
}
static const char _data_FX_MODE_OSCILLATE[] PROGMEM = "Oscillate";


void mode_lightning(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned ledstart = hw_random16(SEGLEN);               // Determine starting location of flash
  unsigned ledlen = 1 + hw_random16(SEGLEN -ledstart);   // Determine length of flash (not to go beyond NUM_LEDS-1)
  uint8_t bri = 255/hw_random8(1, 3);

  if (SEGENV.aux1 == 0) //init, leader flash
  {
    SEGENV.aux1 = hw_random8(4, 4 + SEGMENT.intensity/20); //number of flashes
    SEGENV.aux1 *= 2;

    bri = 52; //leader has lower brightness
    SEGENV.aux0 = 200; //200ms delay after leader
  }

  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(1));

  if (SEGENV.aux1 > 3 && !(SEGENV.aux1 & 0x01)) { //flash on even number >2
    for (unsigned i = ledstart; i < ledstart + ledlen; i++)
    {
      SEGMENT.setPixelColor(i,SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0, bri));
    }
    SEGENV.aux1--;

    SEGENV.step = strip.now;
    //return hw_random8(4, 10); // each flash only lasts one frame/every 24ms... originally 4-10 milliseconds
  } else {
    if (strip.now - SEGENV.step > SEGENV.aux0) {
      SEGENV.aux1--;
      if (SEGENV.aux1 < 2) SEGENV.aux1 = 0;

      SEGENV.aux0 = (50 + hw_random8(100)); //delay between flashes
      if (SEGENV.aux1 == 2) {
        SEGENV.aux0 = (hw_random8(255 - SEGMENT.speed) * 100); // delay between strikes
      }
      SEGENV.step = strip.now;
    }
  }
}
static const char _data_FX_MODE_LIGHTNING[] PROGMEM = "Lightning@!,!,,,,,Overlay;!,!;!";

// combined function from original pride and colorwaves
void mode_colorwaves_pride_base(bool isPride2015) {
  unsigned duration = 10 + SEGMENT.speed;
  unsigned sPseudotime = SEGENV.step;
  unsigned sHue16 = SEGENV.aux0;

  uint8_t sat8 = isPride2015 ? beatsin88_t(87, 220, 250) : 255;
  unsigned brightdepth = beatsin88_t(341, 96, 224);
  unsigned brightnessthetainc16 = beatsin88_t(203, (25 * 256), (40 * 256));
  unsigned msmultiplier = beatsin88_t(147, 23, 60);

  unsigned hue16 = sHue16;
  unsigned hueinc16 = isPride2015 ? beatsin88_t(113, 1, 3000) : 
                                     beatsin88_t(113, 60, 300) * SEGMENT.intensity * 10 / 255;

  sPseudotime += duration * msmultiplier;
  sHue16 += duration * beatsin88_t(400, 5, 9);
  unsigned brightnesstheta16 = sPseudotime;

  for (unsigned i = 0; i < SEGLEN; i++) {
    hue16 += hueinc16;
    uint8_t hue8;

    if (isPride2015) {
      hue8 = hue16 >> 8;
    } else {
      unsigned h16_128 = hue16 >> 7;
      hue8 = (h16_128 & 0x100) ? (255 - (h16_128 >> 1)) : (h16_128 >> 1);
    }

    brightnesstheta16 += brightnessthetainc16;
    unsigned b16 = sin16_t(brightnesstheta16) + 32768;
    unsigned bri16 = (uint32_t)((uint32_t)b16 * (uint32_t)b16) / 65536;
    uint8_t bri8 = (uint32_t)(((uint32_t)bri16) * brightdepth) / 65536;
    bri8 += (255 - brightdepth);

    if (isPride2015) {
      CRGBW newcolor = CRGB(CHSV(hue8, sat8, bri8));
      newcolor.color32 = gamma32inv(newcolor.color32);
      SEGMENT.blendPixelColor(i, newcolor, 64);
    } else {
      SEGMENT.blendPixelColor(i, SEGMENT.color_from_palette(hue8, false, PALETTE_SOLID_WRAP, 0, bri8), 128);
    }
  }

  SEGENV.step = sPseudotime;
  SEGENV.aux0 = sHue16;
}

// Pride2015
// Animated, ever-changing rainbows.
// by Mark Kriegsman: https://gist.github.com/kriegsman/964de772d64c502760e5
void mode_pride_2015(void) {
  mode_colorwaves_pride_base(true);
}
static const char _data_FX_MODE_PRIDE_2015[] PROGMEM = "Pride 2015@!;;";

// ColorWavesWithPalettes by Mark Kriegsman: https://gist.github.com/kriegsman/8281905786e8b2632aeb
// This function draws color waves with an ever-changing,
// widely-varying set of parameters, using a color palette.
void mode_colorwaves() {
  mode_colorwaves_pride_base(false);
}
static const char _data_FX_MODE_COLORWAVES[] PROGMEM = "Colorwaves@!,Hue;!;!;;pal=26";


//eight colored dots, weaving in and out of sync with each other
void mode_juggle(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;

  SEGMENT.fadeToBlackBy(192 - (3*SEGMENT.intensity/4));
  CRGB fastled_col;
  byte dothue = 0;
  for (int i = 0; i < 8; i++) {
    int index = 0 + beatsin88_t((16 + SEGMENT.speed)*(i + 7), 0, SEGLEN -1);
    fastled_col = CRGB(SEGMENT.getPixelColor(index));
    fastled_col |= (SEGMENT.palette==0)?CHSV(dothue, 220, 255):CRGB(ColorFromPalette(SEGPALETTE, dothue, 255));
    SEGMENT.setPixelColor(index, fastled_col);
    dothue += 32;
  }
}
static const char _data_FX_MODE_JUGGLE[] PROGMEM = "Juggle@!,Trail;;!;;sx=64,ix=128";


#if defined(WLED_PS_DONT_REPLACE_1D_FX) || defined(WLED_PS_DONT_REPLACE_2D_FX)
// WLED limitation: Analog Clock overlay will NOT work when Fire2012 is active
// Fire2012 by Mark Kriegsman, July 2012
// as part of "Five Elements" shown here: http://youtu.be/knWiGsmgycY
////
// This basic one-dimensional 'fire' simulation works roughly as follows:
// There's a underlying array of 'heat' cells, that model the temperature
// at each point along the line.  Every cycle through the simulation,
// four steps are performed:
//  1) All cells cool down a little bit, losing heat to the air
//  2) The heat from each cell drifts 'up' and diffuses a little
//  3) Sometimes randomly new 'sparks' of heat are added at the bottom
//  4) The heat from each cell is rendered as a color into the leds array
//     The heat-to-color mapping uses a black-body radiation approximation.
//
// Temperature is in arbitrary units from 0 (cold black) to 255 (white hot).
//
// This simulation scales it self a bit depending on SEGLEN; it should look
// "OK" on anywhere from 20 to 100 LEDs without too much tweaking.
//
// I recommend running this simulation at anywhere from 30-100 frames per second,
// meaning an interframe delay of about 10-35 milliseconds.
//
// Looks best on a high-density LED setup (60+ pixels/meter).
//
//
// There are two main parameters you can play with to control the look and
// feel of your fire: COOLING (used in step 1 above) (Speed = COOLING), and SPARKING (used
// in step 3 above) (Effect Intensity = Sparking).
void mode_fire_2012() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const unsigned strips = SEGMENT.nrOfVStrips();
  if (!SEGENV.allocateData(strips * SEGLEN)) FX_FALLBACK_STATIC; //allocation failed
  byte* heat = SEGENV.data;

  const uint32_t it = strip.now >> 5; //div 32

  struct virtualStrip {
    static void runStrip(uint16_t stripNr, byte* heat, uint32_t it) {

      const uint8_t ignition = MAX(3,SEGLEN/10);  // ignition area: 10% of segment length or minimum 3 pixels

      // Step 1.  Cool down every cell a little
      for (unsigned i = 0; i < SEGLEN; i++) {
        uint8_t cool = (it != SEGENV.step) ? hw_random8((((20 + SEGMENT.speed/3) * 16) / SEGLEN)+2) : hw_random8(4);
        uint8_t minTemp = (i<ignition) ? (ignition-i)/4 + 16 : 0;  // should not become black in ignition area
        uint8_t temp = qsub8(heat[i], cool);
        heat[i] = temp<minTemp ? minTemp : temp;
      }

      if (it != SEGENV.step) {
        // Step 2.  Heat from each cell drifts 'up' and diffuses a little
        for (int k = SEGLEN -1; k > 1; k--) {
          heat[k] = (heat[k - 1] + (heat[k - 2]<<1) ) / 3;  // heat[k-2] multiplied by 2
        }

        // Step 3.  Randomly ignite new 'sparks' of heat near the bottom
        if (hw_random8() <= SEGMENT.intensity) {
          uint8_t y = hw_random8(ignition);
          uint8_t boost = (17+SEGMENT.custom3) * (ignition - y/2) / ignition; // integer math!
          heat[y] = qadd8(heat[y], hw_random8(96+2*boost,207+boost));
        }
      }

      // Step 4.  Map from heat cells to LED colors
      for (unsigned j = 0; j < SEGLEN; j++) {
        SEGMENT.setPixelColor(indexToVStrip(j, stripNr), ColorFromPalette(SEGPALETTE, min(heat[j], byte(240)), 255, NOBLEND));
      }
    }
  };

  for (unsigned stripNr=0; stripNr<strips; stripNr++)
    virtualStrip::runStrip(stripNr, &heat[stripNr * SEGLEN], it);

  if (SEGMENT.is2D()) {
    uint8_t blurAmount = SEGMENT.custom2 >> 2;
    if (blurAmount > 48) blurAmount += blurAmount-48;             // extra blur when slider > 192  (bush burn)
    if (blurAmount < 16) SEGMENT.blurCols(SEGMENT.custom2 >> 1);  // no side-burn when slider < 64 (faster)
    else SEGMENT.blur(blurAmount);
  }

  if (it != SEGENV.step)
    SEGENV.step = it;
}
static const char _data_FX_MODE_FIRE_2012[] PROGMEM = "Fire 2012@Cooling,Spark rate,,2D Blur,Boost;;!;1;pal=35,sx=64,ix=160,m12=1,c2=128"; // bars
#endif // WLED_PS_DONT_REPLACE_x_FX


void mode_noise16_1() {
  unsigned scale = 320;                                       // the "zoom factor" for the noise
  SEGENV.step += (1 + SEGMENT.speed/16);

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned shift_x = beatsin8_t(11);                          // the x position of the noise field swings @ 17 bpm
    unsigned shift_y = SEGENV.step/42;                        // the y position becomes slowly incremented
    unsigned real_x = (i + shift_x) * scale;                  // the x position of the noise field swings @ 17 bpm
    unsigned real_y = (i + shift_y) * scale;                  // the y position becomes slowly incremented
    uint32_t real_z = SEGENV.step;                            // the z position becomes quickly incremented
    unsigned noise = perlin16(real_x, real_y, real_z) >> 8;   // get the noise data and scale it down
    unsigned index = sin8_t(noise * 3);                         // map LED color based on noise data

    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
  }
}
static const char _data_FX_MODE_NOISE16_1[] PROGMEM = "Noise 1@!;!;!;;pal=20";


void mode_noise16_2() {
  unsigned scale = 1000;                                        // the "zoom factor" for the noise
  SEGENV.step += (1 + (SEGMENT.speed >> 1));

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned shift_x = SEGENV.step >> 6;                        // x as a function of time
    uint32_t real_x = (i + shift_x) * scale;                    // calculate the coordinates within the noise field
    unsigned noise = perlin16(real_x, 0, 4223) >> 8;            // get the noise data and scale it down
    unsigned index = sin8_t(noise * 3);                           // map led color based on noise data

    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0, noise));
  }
}
static const char _data_FX_MODE_NOISE16_2[] PROGMEM = "Noise 2@!;!;!;;pal=43";


void mode_noise16_3() {
  unsigned scale = 800;                                       // the "zoom factor" for the noise
  SEGENV.step += (1 + SEGMENT.speed);

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned shift_x = 4223;                                  // no movement along x and y
    unsigned shift_y = 1234;
    uint32_t real_x = (i + shift_x) * scale;                  // calculate the coordinates within the noise field
    uint32_t real_y = (i + shift_y) * scale;                  // based on the precalculated positions
    uint32_t real_z = SEGENV.step*8;
    unsigned noise = perlin16(real_x, real_y, real_z) >> 8;   // get the noise data and scale it down
    unsigned index = sin8_t(noise * 3);                         // map led color based on noise data

    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0, noise));
  }
}
static const char _data_FX_MODE_NOISE16_3[] PROGMEM = "Noise 3@!;!;!;;pal=35";


//https://github.com/aykevl/ledstrip-spark/blob/master/ledstrip.ino
void mode_noise16_4() {
  uint32_t stp = (strip.now * SEGMENT.speed) >> 7;
  for (unsigned i = 0; i < SEGLEN; i++) {
    int index = perlin16(uint32_t(i) << 12, stp);
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
  }
}
static const char _data_FX_MODE_NOISE16_4[] PROGMEM = "Noise 4@!;!;!;;pal=26";


//based on https://gist.github.com/kriegsman/5408ecd397744ba0393e
void mode_colortwinkle() {
  unsigned dataSize = (SEGLEN+7) >> 3; //1 bit per LED
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  //limit update rate
  if (strip.now - SEGENV.step < FRAMETIME_FIXED) return;
  SEGENV.step = strip.now;

  CRGBW col, prev;
  uint8_t fadeUpAmount = strip.getBrightness()>28 ? 8 + (SEGMENT.speed>>2) : 68-strip.getBrightness();
  uint8_t fadeDownAmount = strip.getBrightness()>28 ? 8 + (SEGMENT.speed>>3) : 68-strip.getBrightness();
  for (unsigned i = 0; i < SEGLEN; i++) {
    CRGBW cur = SEGMENT.getPixelColor(i);
    prev = cur;
    unsigned index = i >> 3;
    unsigned  bitNum = i & 0x07;
    bool fadeUp = bitRead(SEGENV.data[index], bitNum);

    if (fadeUp) {
      CRGBW incrementalColor = color_fade(cur, fadeUpAmount, true);
      col = color_add(cur, incrementalColor);

      if (col.r == 255 || col.g == 255 || col.b == 255) {
        bitWrite(SEGENV.data[index], bitNum, false);
      }

      if (col == cur) {  // color_add did nothing, fix "stuck" pixels by adding the color to itself
        col = color_add(col, col);
      }
      SEGMENT.setPixelColor(i, col);
    }
    else {
      col = color_fade(cur, 255 - fadeDownAmount, false);
      SEGMENT.setPixelColor(i, col);
    }
  }

  for (unsigned j = 0; j <= SEGLEN / 50; j++) {
    if (hw_random8() <= SEGMENT.intensity) {
      for (unsigned times = 0; times < 5; times++) { //attempt to spawn a new pixel 5 times
        int i = hw_random16(SEGLEN);
        if (SEGMENT.getPixelColor(i) == 0) {
          unsigned index = i >> 3;
          unsigned  bitNum = i & 0x07;
          bitWrite(SEGENV.data[index], bitNum, true);
          SEGMENT.setPixelColor(i, ColorFromPalette(SEGPALETTE, hw_random8(), gamma8inv(64), NOBLEND));  // note on gamma8inv: inverting results in non-linear brightness fade as originally designed
          break; //only spawn 1 new pixel per frame per 50 LEDs
        }
      }
    }
  }
}
static const char _data_FX_MODE_COLORTWINKLE[] PROGMEM = "Colortwinkles@Fade speed,Spawn speed;;!;;m12=0"; //pixels


//Calm effect, like a lake at night


// meteor effect & meteor smooth (merged by @dedehai)
// send a meteor from begining to to the end of the strip with a trail that randomly decays.
// adapted from https://www.tweaking4all.com/hardware/arduino/adruino-led-strip-effects/#LEDStripEffectMeteorRain
void mode_meteor() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  if (!SEGENV.allocateData(SEGLEN)) FX_FALLBACK_STATIC; //allocation failed
  const bool meteorSmooth = SEGMENT.check3;
  byte* trail = SEGENV.data;

  const unsigned meteorSize = 1 + SEGLEN / 20; // 5%
  uint16_t meteorstart;
  if(meteorSmooth) meteorstart = map((SEGENV.step >> 6 & 0xFF), 0, 255, 0, SEGLEN -1);
  else {
    unsigned counter = strip.now * ((SEGMENT.speed >> 2) + 8);
    meteorstart = (counter * SEGLEN) >> 16;
  }

  const int max = SEGMENT.palette==5 || !SEGMENT.check1 ? 240 : 255;
  // fade all leds to colors[1] in LEDs one step
  for (unsigned i = 0; i < SEGLEN; i++) {
    uint32_t col;
    if (hw_random8() <= 255 - SEGMENT.intensity) {
      if(meteorSmooth) {
        if (trail[i] > 0) {
          int change = trail[i] + 4 - hw_random8(24); //change each time between -20 and +4
          trail[i] = constrain(change, 0, max);
        }
        col = SEGMENT.check1 ? SEGMENT.color_from_palette(i, true, false, 0, trail[i]) : SEGMENT.color_from_palette(trail[i], false, true, 255);
      }
      else {
        trail[i] = scale8(trail[i], 128 + hw_random8(127));
        int index = trail[i];
        int idx = 255;
        int bri = SEGMENT.palette==35 || SEGMENT.palette==36 ? 255 : trail[i];
        if (!SEGMENT.check1) {
          idx = 0;
          index = map(i,0,SEGLEN,0,max);
          bri = trail[i];
        }
        col = SEGMENT.color_from_palette(index, false, false, idx, bri);  // full brightness for Fire
      }
      SEGMENT.setPixelColor(i, col);
    }
  }

  // draw meteor
  for (unsigned j = 0; j < meteorSize; j++) {
    unsigned index = (meteorstart + j) % SEGLEN;
    if(meteorSmooth) {
        trail[index] = max;
        uint32_t col = SEGMENT.check1 ? SEGMENT.color_from_palette(index, true, false, 0, trail[index]) : SEGMENT.color_from_palette(trail[index], false, true, 255);
        SEGMENT.setPixelColor(index, col);
    }
    else{
      int idx = 255;
      int i = trail[index] = max;
      if (!SEGMENT.check1) {
        i = map(index,0,SEGLEN,0,max);
        idx = 0;
      }
      uint32_t col = SEGMENT.color_from_palette(i, false, false, idx, 255); // full brightness
      SEGMENT.setPixelColor(index, col);
    }
  }

  SEGENV.step += SEGMENT.speed +1;
}
static const char _data_FX_MODE_METEOR[] PROGMEM = "Meteor@!,Trail,,,,Gradient,,Smooth;;!;1";


//Railway Crossing / Christmas Fairy lights
void mode_railway() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned dur = (256 - SEGMENT.speed) * 40;
  uint16_t rampdur = (dur * SEGMENT.intensity) >> 8;
  if (SEGENV.step > dur)
  {
    //reverse direction
    SEGENV.step = 0;
    SEGENV.aux0 = !SEGENV.aux0;
  }
  unsigned pos = 255;
  if (rampdur != 0)
  {
    unsigned p0 = (SEGENV.step * 255) / rampdur;
    if (p0 < 255) pos = p0;
  }
  if (SEGENV.aux0) pos = 255 - pos;
  for (unsigned i = 0; i < SEGLEN; i += 2)
  {
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(255 - pos, false, false, 255)); // do not use color 1 or 2, always use palette
    if (i < SEGLEN -1)
    {
      SEGMENT.setPixelColor(i + 1, SEGMENT.color_from_palette(pos, false, false, 255)); // do not use color 1 or 2, always use palette
    }
  }
  SEGENV.step += FRAMETIME;
}
static const char _data_FX_MODE_RAILWAY[] PROGMEM = "Railway@!,Smoothness;1,2;!;;pal=3";


//Water ripple
//propagation velocity from speed
//drop rate from intensity

//4 bytes
typedef struct Ripple {
  uint8_t state;
  uint8_t color;
  uint16_t pos;
} ripple;

#ifdef ESP8266
  #define MAX_RIPPLES   56
#else
  #define MAX_RIPPLES  100
#endif
static void ripple_base(uint8_t blurAmount = 0) {
  unsigned maxRipples = min(1 + (int)(SEGLEN >> 2), MAX_RIPPLES);  // 56 max for 16 segment ESP8266
  unsigned dataSize = sizeof(ripple) * maxRipples;

  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  Ripple* ripples = reinterpret_cast<Ripple*>(SEGENV.data);

  //draw wave
  for (unsigned i = 0; i < maxRipples; i++) {
    unsigned ripplestate = ripples[i].state;
    if (ripplestate) {
      unsigned rippledecay = (SEGMENT.speed >> 4) +1; //faster decay if faster propagation
      unsigned rippleorigin = ripples[i].pos;
      uint32_t col = SEGMENT.color_from_palette(ripples[i].color, false, false, 255);
      unsigned propagation = ((ripplestate/rippledecay - 1) * (SEGMENT.speed + 1));
      int propI = propagation >> 8;
      unsigned propF = propagation & 0xFF;
      unsigned amp = (ripplestate < 17) ? triwave8((ripplestate-1)*8) : map(ripplestate,17,255,255,2);

      #ifndef WLED_DISABLE_2D
      if (SEGMENT.is2D()) {
        propI /= 2;
        unsigned cx = rippleorigin >> 8;
        unsigned cy = rippleorigin & 0xFF;
        unsigned mag = scale8(sin8_t((propF>>2)), amp);
        if (propI > 0) SEGMENT.drawCircle(cx, cy, propI, color_blend(SEGMENT.getPixelColorXY(cx + propI, cy), col, mag), true);
      } else
      #endif
      {
        int left = rippleorigin - propI -1;
        int right = rippleorigin + propI +2;
        for (int v = 0; v < 4; v++) {
          uint8_t mag = scale8(cubicwave8((propF>>2) + v * 64), amp);
          SEGMENT.setPixelColor(left + v, color_blend(SEGMENT.getPixelColor(left + v), col, mag)); // TODO
          SEGMENT.setPixelColor(right - v, color_blend(SEGMENT.getPixelColor(right - v), col, mag)); // TODO
        }
      }
      ripplestate += rippledecay;
      ripples[i].state = (ripplestate > 254) ? 0 : ripplestate;
    } else {//randomly create new wave
      if (hw_random16(IBN + 10000) <= (SEGMENT.intensity >> (SEGMENT.is2D()*3))) {
        ripples[i].state = 1;
        ripples[i].pos = SEGMENT.is2D() ? ((hw_random8(SEG_W)<<8) | (hw_random8(SEG_H))) : hw_random16(SEGLEN);
        ripples[i].color = hw_random8(); //color
      }
    }
  }
  SEGMENT.blur(blurAmount);
}
#undef MAX_RIPPLES


void mode_ripple(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  if(SEGMENT.custom1 || SEGMENT.check2) // blur or overlay
    SEGMENT.fade_out(250);
  else
    SEGMENT.fill(SEGCOLOR(1));

  ripple_base(SEGMENT.custom1>>1);
}
static const char _data_FX_MODE_RIPPLE[] PROGMEM = "Ripple@!,Wave #,Blur,,,,Overlay;,!;!;12;c1=0";


void mode_ripple_rainbow(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  if (SEGENV.call ==0) {
    SEGENV.aux0 = hw_random8();
    SEGENV.aux1 = hw_random8();
  }
  if (SEGENV.aux0 == SEGENV.aux1) {
    SEGENV.aux1 = hw_random8();
  } else if (SEGENV.aux1 > SEGENV.aux0) {
    SEGENV.aux0++;
  } else {
    SEGENV.aux0--;
  }
  SEGMENT.fill(color_blend(SEGMENT.color_wheel(SEGENV.aux0),BLACK,uint8_t(235)));
  ripple_base();
}
static const char _data_FX_MODE_RIPPLE_RAINBOW[] PROGMEM = "Ripple Rainbow@!,Wave #;;!;12";


//  TwinkleFOX by Mark Kriegsman: https://gist.github.com/kriegsman/756ea6dcae8e30845b5a
//
//  TwinkleFOX: Twinkling 'holiday' lights that fade in and out.
//  Colors are chosen from a palette. Read more about this effect using the link above!
static CRGBW twinklefox_one_twinkle(uint32_t ms, uint8_t salt, bool cat)
{
  // Overall twinkle speed (changed)
  unsigned ticks = ms / SEGENV.aux0;
  unsigned fastcycle8 = uint8_t(ticks);
  uint16_t slowcycle16 = (ticks >> 8) + salt;
  slowcycle16 += sin8_t(slowcycle16);
  slowcycle16 = (slowcycle16 * 2053) + 1384;
  uint8_t slowcycle8 = (slowcycle16 & 0xFF) + (slowcycle16 >> 8);

  // Overall twinkle density.
  // 0 (NONE lit) to 8 (ALL lit at once).
  // Default is 5.
  unsigned twinkleDensity = (SEGMENT.intensity >> 5) +1;

  unsigned bright = 0;
  if (((slowcycle8 & 0x0E)/2) < twinkleDensity) {
    unsigned ph = fastcycle8;
    // This is like 'triwave8', which produces a
    // symmetrical up-and-down triangle sawtooth waveform, except that this
    // function produces a triangle wave with a faster attack and a slower decay
    if (cat) { //twinklecat, variant where the leds instantly turn on and fade off
      bright = 255 - ph;
      if (SEGMENT.check2) { //reverse checkbox, reverses the leds to fade on and instantly turn off
        bright = ph;
      }
    } else { //vanilla twinklefox
      if (ph < 86) {
      bright = ph * 3;
      } else {
        ph -= 86;
        bright = 255 - (ph + (ph/2));
      }
    }
  }

  unsigned hue = slowcycle8 - salt;
  CRGBW c;
  if (bright > 0) {
    c = ColorFromPalette(SEGPALETTE, hue, gamma8inv(bright), NOBLEND); // note on gamma8inv: inverting results in non-linear brightness fade as originally designed
    if (!SEGMENT.check1) {
      // This code takes a pixel, and if its in the 'fading down'
      // part of the cycle, it adjusts the color a little bit like the
      // way that incandescent bulbs fade toward 'red' as they dim.
      if (fastcycle8 >= 128)
      {
        unsigned cooling = (fastcycle8 - 128) >> 4;
        c.g = qsub8(c.g, cooling);
        c.b = qsub8(c.b, cooling * 2);
      }
    }
  } else {
    c = 0; // black
  }
  return c;
}

//  This function loops over each pixel, calculates the
//  adjusted 'clock' that this pixel should use, and calls
//  "CalculateOneTwinkle" on each pixel.  It then displays
//  either the twinkle color of the background color,
//  whichever is brighter.
static void twinklefox_base(bool cat)
{
  // "PRNG16" is the pseudorandom number generator
  // It MUST be reset to the same starting value each time
  // this function is called, so that the sequence of 'random'
  // numbers that it generates is (paradoxically) stable.
  uint16_t PRNG16 = 11337;

  // Calculate speed
  if (SEGMENT.speed > 100) SEGENV.aux0 = 3 + ((255 - SEGMENT.speed) >> 3);
  else SEGENV.aux0 = 22 + ((100 - SEGMENT.speed) >> 1);

  // Set up the background color, "bg". Note: using gamma invert for brightness as the FX was written without any gamma correction, it will dim down too much now
  CRGBW bg = SEGCOLOR(1);
  unsigned bglight = bg.getRGBaverage();
  if (bglight > 64) {
    bg = color_fade(bg, gamma8inv(16), true); // very bright, so scale to 1/16th
  } else if (bglight > 16) {
    bg = color_fade(bg, gamma8inv(64), true); // not that bright, so scale to 1/4
  } else {
    bg = color_fade(bg, gamma8inv(86), true); // dim, scale to 1/3rd
  }

  bglight = bg.getRGBaverage(); // update after scaling

  for (unsigned i = 0; i < SEGLEN; i++) {

    PRNG16 = (uint16_t)(PRNG16 * 2053) + 1384; // next 'random' number
    unsigned myclockoffset16= PRNG16; // use that number as clock offset
    PRNG16 = (uint16_t)(PRNG16 * 2053) + 1384; // next 'random' number
    // use that number as clock speed adjustment factor (in 8ths, from 8/8ths to 23/8ths)
    unsigned myspeedmultiplierQ5_3 =  ((((PRNG16 & 0xFF)>>4) + (PRNG16 & 0x0F)) & 0x0F) + 0x08;
    uint32_t myclock30 = (uint32_t)((strip.now * myspeedmultiplierQ5_3) >> 3) + myclockoffset16;
    unsigned  myunique8 = PRNG16 >> 8; // get 'salt' value for this pixel

    // We now have the adjusted 'clock' for this pixel, now we call
    // the function that computes what color the pixel should be based
    // on the "brightness = f( time )" idea.
    CRGBW c = twinklefox_one_twinkle(myclock30, myunique8, cat);

    unsigned cbright = c.getRGBaverage();
    int deltabright = cbright - bglight;
    if (deltabright >= 32 || (bg==0)) {
      // If the new pixel is significantly brighter than the background color,
      // use the new color.
      SEGMENT.setPixelColor(i, c);
    } else if (deltabright > 0) {
      // If the new pixel is just slightly brighter than the background color,
      // mix a blend of the new color and the background color
      SEGMENT.setPixelColor(i, color_blend(bg, c, uint8_t(deltabright * 8)));
    } else {
      // if the new pixel is not at all brighter than the background color,
      // just use the background color.
      SEGMENT.setPixelColor(i, bg);
    }
  }
}



void mode_twinklecat()
{
  twinklefox_base(true);
}
static const char _data_FX_MODE_TWINKLECAT[] PROGMEM = "Twinklecat@!,Twinkle rate,,,,Cool,Reverse;!,!;!";


void mode_halloween_eyes()
{
  enum eyeState : uint8_t {
    initializeOn = 0,
    on,
    blink,
    initializeOff,
    off,

    count
  };
  struct EyeData {
    eyeState state;
    uint8_t color;
    uint16_t startPos;
    // duration + endTime could theoretically be replaced by a single endTime, however we would lose
    // the ability to end the animation early when the user reduces the animation time.
    uint16_t duration;
    uint32_t startTime;
    uint32_t blinkEndTime;
  };

  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const unsigned maxWidth = strip.isMatrix ? SEG_W : SEGLEN;
  const unsigned HALLOWEEN_EYE_SPACE = MAX(2, strip.isMatrix ? SEG_W>>4: SEGLEN>>5);
  const unsigned HALLOWEEN_EYE_WIDTH = HALLOWEEN_EYE_SPACE/2;
  unsigned eyeLength = (2*HALLOWEEN_EYE_WIDTH) + HALLOWEEN_EYE_SPACE;
  if (eyeLength >= maxWidth) FX_FALLBACK_STATIC; //bail if segment too short

  if (!SEGENV.allocateData(sizeof(EyeData))) FX_FALLBACK_STATIC; //allocation failed
  EyeData& data = *reinterpret_cast<EyeData*>(SEGENV.data);

  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(1)); //fill background

  data.state = static_cast<eyeState>(data.state % eyeState::count);
  unsigned duration = max(uint16_t{1u}, data.duration);
  const uint32_t elapsedTime = strip.now - data.startTime;

  switch (data.state) {
    case eyeState::initializeOn: {
      // initialize the eyes-on state:
      // - select eye position and color
      // - select a duration
      // - immediately switch to eyes on state.

      data.startPos = hw_random16(0, maxWidth - eyeLength - 1);
      data.color = hw_random8();
      if (strip.isMatrix) SEGMENT.offset = hw_random16(SEG_H-1); // a hack: reuse offset since it is not used in matrices
      duration = 128u + hw_random16(SEGMENT.intensity*64u);
      data.duration = duration;
      data.state = eyeState::on;
      [[fallthrough]];
    }
    case eyeState::on: {
      // eyes-on steate:
      // - fade eyes in for some time
      // - keep eyes on until the pre-selected duration is over
      // - randomly switch to the blink (sub-)state, and initialize it with a blink duration (more precisely, a blink end time stamp)
      // - never switch to the blink state if the animation just started or is about to end

      unsigned start2ndEye = data.startPos + HALLOWEEN_EYE_WIDTH + HALLOWEEN_EYE_SPACE;
      // If the user reduces the input while in this state, limit the duration.
      duration = min(duration, (128u + (SEGMENT.intensity * 64u)));

      constexpr uint32_t minimumOnTimeBegin = 1024u;
      constexpr uint32_t minimumOnTimeEnd = 1024u;
      const uint32_t fadeInAnimationState = elapsedTime * uint32_t{256u * 8u} / duration;
      const uint32_t backgroundColor = SEGCOLOR(1);
      const uint32_t eyeColor = SEGMENT.color_from_palette(data.color, false, false, 0);
      uint32_t c = eyeColor;
      if (fadeInAnimationState < 256u) {
        c = color_blend(backgroundColor, eyeColor, uint8_t(fadeInAnimationState));
      } else if (elapsedTime > minimumOnTimeBegin) {
        const uint32_t remainingTime = (elapsedTime >= duration) ? 0u : (duration - elapsedTime);
        if (remainingTime > minimumOnTimeEnd) {
          if (hw_random8() < 4u)
          {
            c = backgroundColor;
            data.state = eyeState::blink;
            data.blinkEndTime = strip.now + hw_random8(8, 128);
          }
        }
      }

      if (c != backgroundColor) {
        // render eyes
        for (unsigned i = 0; i < HALLOWEEN_EYE_WIDTH; i++) {
          if (strip.isMatrix) {
            SEGMENT.setPixelColorXY(data.startPos + i, (unsigned)SEGMENT.offset, c);
            SEGMENT.setPixelColorXY(start2ndEye   + i, (unsigned)SEGMENT.offset, c);
          } else {
            SEGMENT.setPixelColor(data.startPos + i, c);
            SEGMENT.setPixelColor(start2ndEye   + i, c);
          }
        }
      }
      break;
    }
    case eyeState::blink: {
      // eyes-on but currently blinking state:
      // - wait until the blink time is over, then switch back to eyes-on

      if (strip.now >= data.blinkEndTime) {
        data.state = eyeState::on;
      }
      break;
    }
    case eyeState::initializeOff: {
      // initialize eyes-off state:
      // - select a duration
      // - immediately switch to eyes-off state

      const unsigned eyeOffTimeBase = SEGMENT.speed*128u;
      duration = eyeOffTimeBase + hw_random16(eyeOffTimeBase);
      data.duration = duration;
      data.state = eyeState::off;
      [[fallthrough]];
    }
    case eyeState::off: {
      // eyes-off state:
      // - not much to do here

      // If the user reduces the input while in this state, limit the duration.
      const unsigned eyeOffTimeBase = SEGMENT.speed*128u;
      duration = min(duration, (2u * eyeOffTimeBase));
      break;
    }
    case eyeState::count: {
      // Can't happen, not an actual state.
      data.state = eyeState::initializeOn;
      break;
    }
  }

  if (elapsedTime > duration) {
    // The current state duration is over, switch to the next state.
    switch (data.state) {
      case eyeState::initializeOn:
      case eyeState::on:
      case eyeState::blink:
        data.state = eyeState::initializeOff;
        break;
      case eyeState::initializeOff:
      case eyeState::off:
      case eyeState::count:
      default:
        data.state = eyeState::initializeOn;
        break;
    }
    data.startTime = strip.now;
  }
}
static const char _data_FX_MODE_HALLOWEEN_EYES[] PROGMEM = "Halloween Eyes@Eye off time,Eye on time,,,,,Overlay;!,!;!;12";


//Speed slider sets amount of LEDs lit, intensity sets unlit
void mode_static_pattern()
{
  unsigned lit = 1 + SEGMENT.speed;
  unsigned unlit = 1 + SEGMENT.intensity;
  bool drawingLit = true;
  unsigned cnt = 0;

  for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, (drawingLit) ? SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0) : SEGCOLOR(1));
    cnt++;
    if (cnt >= ((drawingLit) ? lit : unlit)) {
      cnt = 0;
      drawingLit = !drawingLit;
    }
  }
}
static const char _data_FX_MODE_STATIC_PATTERN[] PROGMEM = "Solid Pattern@Fg size,Bg size;Fg,!;!;;pal=0";


void mode_tri_static_pattern()
{
  unsigned segSize = (SEGMENT.intensity >> 5) +1;
  unsigned currSeg = 0;
  unsigned currSegCount = 0;

  for (unsigned i = 0; i < SEGLEN; i++) {
    if ( currSeg % 3 == 0 ) {
      SEGMENT.setPixelColor(i, SEGCOLOR(0));
    } else if( currSeg % 3 == 1) {
      SEGMENT.setPixelColor(i, SEGCOLOR(1));
    } else {
      SEGMENT.setPixelColor(i, SEGCOLOR(2));
    }
    currSegCount += 1;
    if (currSegCount >= segSize) {
      currSeg +=1;
      currSegCount = 0;
    }
  }
}
static const char _data_FX_MODE_TRI_STATIC_PATTERN[] PROGMEM = "Solid Pattern Tri@,Size;1,2,3;;;pal=0";


static void spots_base(uint16_t threshold)
{
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(1));

  unsigned maxZones = SEGLEN >> 2;
  unsigned zones = 1 + ((SEGMENT.intensity * maxZones) >> 8);
  unsigned zoneLen = SEGLEN / zones;
  unsigned offset = (SEGLEN - zones * zoneLen) >> 1;

  for (unsigned z = 0; z < zones; z++)
  {
    unsigned pos = offset + z * zoneLen;
    for (unsigned i = 0; i < zoneLen; i++)
    {
      unsigned wave = triwave16((i * 0xFFFF) / zoneLen);
      if (wave > threshold) {
        unsigned index = 0 + pos + i;
        unsigned s = (wave - threshold)*255 / (0xFFFF - threshold);
        SEGMENT.setPixelColor(index, color_blend(SEGMENT.color_from_palette(index, true, PALETTE_SOLID_WRAP, 0), SEGCOLOR(1), uint8_t(255-s)));
      }
    }
  }
}


//Intensity slider sets number of "lights", speed sets LEDs per light
void mode_spots()
{
  spots_base((255 - SEGMENT.speed) << 8);
}
static const char _data_FX_MODE_SPOTS[] PROGMEM = "Spots@Spread,Width,,,,,Overlay;!,!;!";


//Intensity slider sets number of "lights", LEDs per light fade in and out
void mode_spots_fade()
{
  unsigned counter = strip.now * ((SEGMENT.speed >> 2) +8);
  unsigned t = triwave16(counter);
  unsigned tr = (t >> 1) + (t >> 2);
  spots_base(tr);
}
static const char _data_FX_MODE_SPOTS_FADE[] PROGMEM = "Spots Fade@Spread,Width,,,,,Overlay;!,!;!";

//each needs 12 bytes
typedef struct Ball {
  unsigned long lastBounceTime;
  float impactVelocity;
  float height;
} ball;

/*
*  Bouncing Balls Effect
*/

#ifdef WLED_PS_DONT_REPLACE_1D_FX
/*
 *  bouncing balls on a track track Effect modified from Aircoookie's bouncing balls
 *  Courtesy of pjhatch (https://github.com/pjhatch)
 *  https://github.com/wled-dev/WLED/pull/1039
 */
// modified for balltrack mode
typedef struct RollingBall {
  unsigned long lastBounceUpdate;
  float mass; // could fix this to be = 1. if memory is an issue
  float velocity;
  float height;
} rball_t;

static void mode_rolling_balls(void) {
  //allocate segment data
  const unsigned maxNumBalls = 16; // 255/16 + 1
  unsigned dataSize = sizeof(rball_t) * maxNumBalls;
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  rball_t *balls = reinterpret_cast<rball_t *>(SEGENV.data);

  // number of balls based on intensity setting to max of 16 (cycles colors)
  // non-chosen color is a random color
  unsigned numBalls = SEGMENT.intensity/16 + 1;
  bool hasCol2 = SEGCOLOR(2);

  if (SEGENV.call == 0) {
    SEGMENT.fill(hasCol2 ? BLACK : SEGCOLOR(1));                    // start clean
    for (unsigned i = 0; i < maxNumBalls; i++) {
      balls[i].lastBounceUpdate = strip.now;
      balls[i].velocity = 20.0f * float(hw_random16(1000, 10000))/10000.0f;  // number from 1 to 10
      if (hw_random8()<128) balls[i].velocity = -balls[i].velocity;    // 50% chance of reverse direction
      balls[i].height = (float(hw_random16(0, 10000)) / 10000.0f);     // from 0. to 1.
      balls[i].mass   = (float(hw_random16(1000, 10000)) / 10000.0f);  // from .1 to 1.
    }
  }

  float cfac = float(scale8(8, 255-SEGMENT.speed) +1)*20000.0f; // this uses the Aircoookie conversion factor for scaling time using speed slider

  if (SEGMENT.check3) SEGMENT.fade_out(250); // 2-8 pixel trails (optional)
  else {
  	if (!SEGMENT.check2) SEGMENT.fill(hasCol2 ? BLACK : SEGCOLOR(1)); // don't fill with background color if user wants to see trails
  }

  for (unsigned i = 0; i < numBalls; i++) {
    float timeSinceLastUpdate = float((strip.now - balls[i].lastBounceUpdate))/cfac;
    float thisHeight = balls[i].height + balls[i].velocity * timeSinceLastUpdate; // this method keeps higher resolution
    // test if intensity level was increased and some balls are way off the track then put them back
    if (thisHeight < -0.5f || thisHeight > 1.5f) {
      thisHeight = balls[i].height = (float(hw_random16(0, 10000)) / 10000.0f); // from 0. to 1.
      balls[i].lastBounceUpdate = strip.now;
    }
    // check if reached ends of the strip
    if ((thisHeight <= 0.0f && balls[i].velocity < 0.0f) || (thisHeight >= 1.0f && balls[i].velocity > 0.0f)) {
      balls[i].velocity = -balls[i].velocity; // reverse velocity
      balls[i].lastBounceUpdate = strip.now;
      balls[i].height = thisHeight;
    }
    // check for collisions
    if (SEGMENT.check1) {
      for (unsigned j = i+1; j < numBalls; j++) {
        if (balls[j].velocity != balls[i].velocity) {
          //  tcollided + balls[j].lastBounceUpdate is acutal time of collision (this keeps precision with long to float conversions)
          float tcollided = (cfac*(balls[i].height - balls[j].height) +
                balls[i].velocity*float(balls[j].lastBounceUpdate - balls[i].lastBounceUpdate))/(balls[j].velocity - balls[i].velocity);

          if ((tcollided > 2.0f) && (tcollided < float(strip.now - balls[j].lastBounceUpdate))) { // 2ms minimum to avoid duplicate bounces
            balls[i].height = balls[i].height + balls[i].velocity*(tcollided + float(balls[j].lastBounceUpdate - balls[i].lastBounceUpdate))/cfac;
            balls[j].height = balls[i].height;
            balls[i].lastBounceUpdate = (unsigned long)(tcollided + 0.5f) + balls[j].lastBounceUpdate;
            balls[j].lastBounceUpdate = balls[i].lastBounceUpdate;
            float vtmp = balls[i].velocity;
            balls[i].velocity = ((balls[i].mass - balls[j].mass)*vtmp              + 2.0f*balls[j].mass*balls[j].velocity)/(balls[i].mass + balls[j].mass);
            balls[j].velocity = ((balls[j].mass - balls[i].mass)*balls[j].velocity + 2.0f*balls[i].mass*vtmp)             /(balls[i].mass + balls[j].mass);
            thisHeight = balls[i].height + balls[i].velocity*(strip.now - balls[i].lastBounceUpdate)/cfac;
          }
        }
      }
    }

    uint32_t color = SEGCOLOR(0);
    if (SEGMENT.palette) {
      //color = SEGMENT.color_wheel(i*(256/MAX(numBalls, 8)));
      color = SEGMENT.color_from_palette(i*255/numBalls, false, PALETTE_SOLID_WRAP, 0);
    } else if (hasCol2) {
      color = SEGCOLOR(i % NUM_COLORS);
    }

    if (thisHeight < 0.0f) thisHeight = 0.0f;
    if (thisHeight > 1.0f) thisHeight = 1.0f;
    unsigned pos = round(thisHeight * (SEGLEN - 1));
    SEGMENT.setPixelColor(pos, color);
    balls[i].lastBounceUpdate = strip.now;
    balls[i].height = thisHeight;
  }
}
static const char _data_FX_MODE_ROLLINGBALLS[] PROGMEM = "Rolling Balls@!,# of balls,,,,Collide,Overlay,Trails;!,!,!;!;1;m12=1"; //bar
#endif // WLED_PS_DONT_REPLACE_1D_FX


/*
/  Pac-Man by Bob Loeffler with help from @dedehai and @blazoncek
*   speed slider is for speed.
*   intensity slider is for selecting the number of power dots.
*   custom1 slider is for selecting the LED where the ghosts will start blinking blue.
*   custom2 slider is for blurring the LEDs in the segment.
*   custom3 slider is for selecting the # of ghosts (between 2 and 8).
*   check1 is for displaying White Dots that PacMan eats.  Enabled will show white dots.  Disabled will not show any white dots (all leds will be black).
*   check2 is for Smear mode (enabled will smear/persist the LED colors, disabled will not).
*   check3 is for the Compact Dots mode of displaying white dots.  Enabled will show white dots in every LED.  Disabled will show black LEDs between the white dots.
*   aux0 is used to keep track of the previous number of power dots in case the user selects a different number with the intensity slider.
*   aux1 is the main counter for timing.
*/
typedef struct PacManChars {
  int       pos;
  int       topPos;     // LED position of farthest PacMan has moved
  uint32_t  color;
  bool      direction;  // true = moving away from first LED
  bool      blue;       // used for ghosts only
  bool      eaten;      // used for power dots only
} pacmancharacters_t;



/*
* Sinelon stolen from FASTLED examples
*/
static void sinelon_base(bool dual, bool rainbow=false) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  SEGMENT.fade_out(SEGMENT.intensity);
  unsigned pos = beatsin16_t(SEGMENT.speed/10,0,SEGLEN-1);
  if (SEGENV.call == 0) SEGENV.aux0 = pos;
  uint32_t color1 = SEGMENT.color_from_palette(pos, true, false, 0);
  uint32_t color2 = SEGCOLOR(2);
  if (rainbow) {
    color1 = SEGMENT.color_wheel((pos & 0x07) * 32);
  }
  SEGMENT.setPixelColor(pos, color1);
  if (dual) {
    if (!color2) color2 = SEGMENT.color_from_palette(pos, true, false, 0);
    if (rainbow) color2 = color1; //rainbow
    SEGMENT.setPixelColor(SEGLEN-1-pos, color2);
  }
  if (SEGENV.aux0 != pos) {
    if (SEGENV.aux0 < pos) {
      for (unsigned i = SEGENV.aux0; i < pos ; i++) {
        SEGMENT.setPixelColor(i, color1);
        if (dual) SEGMENT.setPixelColor(SEGLEN-1-i, color2);
      }
    } else {
      for (unsigned i = SEGENV.aux0; i > pos ; i--) {
        SEGMENT.setPixelColor(i, color1);
        if (dual) SEGMENT.setPixelColor(SEGLEN-1-i, color2);
      }
    }
    SEGENV.aux0 = pos;
  }
}


void mode_sinelon(void) {
  sinelon_base(false);
}
static const char _data_FX_MODE_SINELON[] PROGMEM = "Sinelon@!,Trail;!,!,!;!";


void mode_sinelon_dual(void) {
  sinelon_base(true);
}
static const char _data_FX_MODE_SINELON_DUAL[] PROGMEM = "Sinelon Dual@!,Trail;!,!,!;!";


void mode_sinelon_rainbow(void) {
  sinelon_base(false, true);
}
static const char _data_FX_MODE_SINELON_RAINBOW[] PROGMEM = "Sinelon Rainbow@!,Trail;,,!;!";

// utility function that will add random glitter to SEGMENT
void glitter_base(uint8_t intensity, uint32_t col = ULTRAWHITE) {
  if (intensity > hw_random8()) SEGMENT.setPixelColor(hw_random16(SEGLEN), col);
}

//Glitter with palette background, inspired by https://gist.github.com/kriegsman/062e10f7f07ba8518af6
void mode_glitter()
{
  if (!SEGMENT.check2) { // use "* Color 1" palette for solid background (replacing "Solid glitter")
    unsigned counter = 0;
    if (SEGMENT.speed != 0) {
      counter = (strip.now * ((SEGMENT.speed >> 3) +1)) & 0xFFFF;
      counter = counter >> 8;
    }

    bool noWrap = (paletteBlend == 2 || (paletteBlend == 0 && SEGMENT.speed == 0));
    for (unsigned i = 0; i < SEGLEN; i++) {
      unsigned colorIndex = (i * 255 / SEGLEN) - counter;
      if (noWrap) colorIndex = map(colorIndex, 0, 255, 0, 240); //cut off blend at palette "end"
      SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(colorIndex, false, true, 255));
    }
  }
  glitter_base(SEGMENT.intensity, SEGCOLOR(2) ? SEGCOLOR(2) : ULTRAWHITE);
}
static const char _data_FX_MODE_GLITTER[] PROGMEM = "Glitter@!,!,,,,,Overlay;,,Glitter color;!;;pal=11,m12=0"; //pixels


//Solid colour background with glitter (can be replaced by Glitter)
void mode_solid_glitter()
{
  SEGMENT.fill(SEGCOLOR(0));
  glitter_base(SEGMENT.intensity, SEGCOLOR(2) ? SEGCOLOR(2) : ULTRAWHITE);
}
static const char _data_FX_MODE_SOLID_GLITTER[] PROGMEM = "Solid Glitter@,!;Bg,,Glitter color;;;m12=0";

//each needs 20 bytes
//Spark type is used for popcorn, 1D fireworks, and drip
typedef struct Spark {
  float pos, posX;
  float vel, velX;
  uint16_t col;
  uint8_t colIndex;
} spark;

#define maxNumPopcorn 21 // max 21 on 16 segment ESP8266

//values close to 100 produce 5Hz flicker, which looks very candle-y
//Inspired by https://github.com/avanhanegem/ArduinoCandleEffectNeoPixel
//and https://cpldcpu.wordpress.com/2016/01/05/reverse-engineering-a-real-candle/

void candle(bool multi)
{
  if (multi && SEGLEN > 1) {
    //allocate segment data
    unsigned dataSize = sizeof(uint32_t) + max(1, (int)SEGLEN -1) *3;
    if (!SEGENV.allocateData(dataSize)) candle(false); //allocation failed
  } else {
    unsigned dataSize = sizeof(uint32_t); // for last call timestamp
    if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  }
  uint32_t* lastcall = reinterpret_cast<uint32_t*>(SEGENV.data);
  uint8_t*  candleData = reinterpret_cast<uint8_t*>(SEGENV.data + sizeof(uint32_t)); // only used for multi-candle

  //limit update rate
  if (strip.now - *lastcall < FRAMETIME_FIXED) return;
  *lastcall = strip.now;

  //max. flicker range controlled by intensity
  unsigned valrange = SEGMENT.intensity;
  unsigned rndval = valrange >> 1; //max 127

  //step (how much to move closer to target per frame) coarsely set by speed
  unsigned speedFactor = 4;
  if (SEGMENT.speed > 252) { //epilepsy
    speedFactor = 1;
  } else if (SEGMENT.speed > 99) { //regular candle (mode called every ~25 ms, so 4 frames to have a new target every 100ms)
    speedFactor = 2;
  } else if (SEGMENT.speed > 49) { //slower fade
    speedFactor = 3;
  } //else 4 (slowest)

  unsigned numCandles = (multi) ? SEGLEN : 1;

  for (unsigned i = 0; i < numCandles; i++)
  {
    unsigned d = 0; //data location

    unsigned s = SEGENV.aux0, s_target = SEGENV.aux1, fadeStep = SEGENV.step;
    if (i > 0) {
      d = (i-1) *3;
      s = candleData[d]; s_target = candleData[d+1]; fadeStep = candleData[d+2];
    }
    if (fadeStep == 0) { //init vals
      s = 128; s_target = 130 + hw_random8(4); fadeStep = 1;
    }

    bool newTarget = false;
    if (s_target > s) { //fade up
      s = qadd8(s, fadeStep);
      if (s >= s_target) newTarget = true;
    } else {
      s = qsub8(s, fadeStep);
      if (s <= s_target) newTarget = true;
    }

    if (newTarget) {
      s_target = hw_random8(rndval) + hw_random8(rndval); //between 0 and rndval*2 -2 = 252
      if (s_target < (rndval >> 1)) s_target = (rndval >> 1) + hw_random8(rndval);
      unsigned offset = (255 - valrange);
      s_target += offset;

      unsigned dif = (s_target > s) ? s_target - s : s - s_target;

      fadeStep = dif >> speedFactor;
      if (fadeStep == 0) fadeStep = 1;
    }

    if (i > 0) {
      SEGMENT.setPixelColor(i, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0), uint8_t(s)));
      candleData[d] = s; candleData[d+1] = s_target; candleData[d+2] = fadeStep;
    } else {
      for (unsigned j = 0; j < SEGLEN; j++) {
        SEGMENT.setPixelColor(j, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(j, true, PALETTE_SOLID_WRAP, 0), uint8_t(s)));
      }

      SEGENV.aux0 = s; SEGENV.aux1 = s_target; SEGENV.step = fadeStep;
    }
  }
}


void mode_candle()
{
  candle(false);
}
static const char _data_FX_MODE_CANDLE[] PROGMEM = "Candle@!,!;!,!;!;01;sx=96,ix=224,pal=0";


void mode_candle_multi()
{
  candle(true);
}
static const char _data_FX_MODE_CANDLE_MULTI[] PROGMEM = "Candle Multi@!,!;!,!;!;;sx=96,ix=224,pal=0";

#ifdef WLED_PS_DONT_REPLACE_1D_FX
/*
/ Fireworks in starburst effect
/ based on the video: https://www.reddit.com/r/arduino/comments/c3sd46/i_made_this_fireworks_effect_for_my_led_strips/
/ Speed sets frequency of new starbursts, intensity is the intensity of the burst
*/
#ifdef ESP8266
  #define STARBURST_MAX_FRAG   8 //52 bytes / star
#else
  #define STARBURST_MAX_FRAG  10 //60 bytes / star
#endif
//each needs 20+STARBURST_MAX_FRAG*4 bytes
typedef struct particle {
  CRGB     color;
  uint32_t birth  =0;
  uint32_t last   =0;
  float    vel    =0;
  uint16_t pos    =-1;
  float    fragment[STARBURST_MAX_FRAG];
} star;

void mode_starburst(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned maxData = FAIR_DATA_PER_SEG; //ESP8266: 256 ESP32: 640
  unsigned segs = strip.getActiveSegmentsNum();
  if (segs <= (strip.getMaxSegments() /2)) maxData *= 2; //ESP8266: 512 if <= 8 segs ESP32: 1280 if <= 16 segs
  if (segs <= (strip.getMaxSegments() /4)) maxData *= 2; //ESP8266: 1024 if <= 4 segs ESP32: 2560 if <= 8 segs
  unsigned maxStars = maxData / sizeof(star); //ESP8266: max. 4/9/19 stars/seg, ESP32: max. 10/21/42 stars/seg

  unsigned numStars = 1 + (SEGLEN >> 3);
  if (numStars > maxStars) numStars = maxStars;
  unsigned dataSize = sizeof(star) * numStars;

  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  uint32_t it = strip.now;

  star* stars = reinterpret_cast<star*>(SEGENV.data);

  float          maxSpeed                = 375.0f;  // Max velocity
  float          particleIgnition        = 250.0f;  // How long to "flash"
  float          particleFadeTime        = 1500.0f; // Fade out time

  for (unsigned j = 0; j < numStars; j++)
  {
    // speed to adjust chance of a burst, max is nearly always.
    if (hw_random8((144-(SEGMENT.speed >> 1))) == 0 && stars[j].birth == 0)
    {
      // Pick a random color and location.
      unsigned startPos = hw_random16(SEGLEN-1);
      float multiplier = (float)(hw_random8())/255.0f * 1.0f;

      stars[j].color = CRGB(SEGMENT.color_wheel(hw_random8()));
      stars[j].pos = startPos;
      stars[j].vel = maxSpeed * (float)(hw_random8())/255.0f * multiplier;
      stars[j].birth = it;
      stars[j].last = it;
      // more fragments means larger burst effect
      int num = hw_random8(3,6 + (SEGMENT.intensity >> 5));

      for (int i=0; i < STARBURST_MAX_FRAG; i++) {
        if (i < num) stars[j].fragment[i] = startPos;
        else stars[j].fragment[i] = -1;
      }
    }
  }

  if (!SEGMENT.check2) SEGMENT.fill(SEGCOLOR(1));

  for (unsigned j=0; j<numStars; j++)
  {
    if (stars[j].birth != 0) {
      float dt = (it-stars[j].last)/1000.0;

      for (int i=0; i < STARBURST_MAX_FRAG; i++) {
        int var = i >> 1;

        if (stars[j].fragment[i] > 0) {
          //all fragments travel right, will be mirrored on other side
          stars[j].fragment[i] += stars[j].vel * dt * (float)var/3.0;
        }
      }
      stars[j].last = it;
      stars[j].vel -= 3*stars[j].vel*dt;
    }

    CRGB c = stars[j].color;

    // If the star is brand new, it flashes white briefly.
    // Otherwise it just fades over time.
    float fade = 0.0f;
    float age = it-stars[j].birth;

    if (age < particleIgnition) {
      c = CRGB(color_blend(WHITE, RGBW32(c.r,c.g,c.b,0), uint8_t(254.5f*((age / particleIgnition)))));
    } else {
      // Figure out how much to fade and shrink the star based on
      // its age relative to its lifetime
      if (age > particleIgnition + particleFadeTime) {
        fade = 1.0f;                  // Black hole, all faded out
        stars[j].birth = 0;
        c = CRGB(SEGCOLOR(1));
      } else {
        age -= particleIgnition;
        fade = (age / particleFadeTime);  // Fading star
        c = CRGB(color_blend(RGBW32(c.r,c.g,c.b,0), SEGCOLOR(1), uint8_t(254.5f*fade)));
      }
    }

    float particleSize = (1.0f - fade) * 2.0f;

    for (size_t index=0; index < STARBURST_MAX_FRAG*2; index++) {
      bool mirrored = index & 0x1;
      unsigned i = index >> 1;
      if (stars[j].fragment[i] > 0) {
        float loc = stars[j].fragment[i];
        if (mirrored) loc -= (loc-stars[j].pos)*2;
        unsigned start = loc - particleSize;
        unsigned end = loc + particleSize;
        if (start < 0) start = 0;
        if (start == end) end++;
        if (end > SEGLEN) end = SEGLEN;
        for (unsigned p = start; p < end; p++) {
          SEGMENT.setPixelColor(p, c);
        }
      }
    }
  }
}
#undef STARBURST_MAX_FRAG
static const char _data_FX_MODE_STARBURST[] PROGMEM = "Fireworks Starburst@Chance,Fragments,,,,,Overlay;,!;!;;pal=11,m12=0";
#endif // WLED_PS_DONT_REPLACE_1DFX

#if defined(WLED_PS_DONT_REPLACE_1D_FX) || defined(WLED_PS_DONT_REPLACE_2D_FX)
/*
 * Exploding fireworks effect
 * adapted from: http://www.anirama.com/1000leds/1d-fireworks/
 * adapted for 2D WLED by blazoncek (Blaz Kristan (AKA blazoncek))
 */
void mode_exploding_fireworks(void)
{
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const int cols = SEGMENT.is2D() ? SEG_W : 1;
  const int rows = SEGMENT.is2D() ? SEG_H : SEGLEN;

  //allocate segment data
  unsigned maxData = FAIR_DATA_PER_SEG; //ESP8266: 256 ESP32: 640
  unsigned segs = strip.getActiveSegmentsNum();
  if (segs <= (strip.getMaxSegments() /2)) maxData *= 2; //ESP8266: 512 if <= 8 segs ESP32: 1280 if <= 16 segs
  if (segs <= (strip.getMaxSegments() /4)) maxData *= 2; //ESP8266: 1024 if <= 4 segs ESP32: 2560 if <= 8 segs
  int maxSparks = maxData / sizeof(spark); //ESP8266: max. 21/42/85 sparks/seg, ESP32: max. 53/106/213 sparks/seg

  unsigned numSparks = min(5 + ((rows*cols) >> 1), maxSparks);
  unsigned dataSize = sizeof(spark) * numSparks;
  if (!SEGENV.allocateData(dataSize + sizeof(float))) FX_FALLBACK_STATIC; //allocation failed
  float *dying_gravity = reinterpret_cast<float*>(SEGENV.data + dataSize);

  if (dataSize != SEGENV.aux1) { //reset to flare if sparks were reallocated (it may be good idea to reset segment if bounds change)
    *dying_gravity = 0.0f;
    SEGENV.aux0 = 0;
    SEGENV.aux1 = dataSize;
  }

  SEGMENT.fade_out(252);

  Spark* sparks = reinterpret_cast<Spark*>(SEGENV.data);
  Spark* flare = sparks; //first spark is flare data

  float gravity = -0.0004f - (SEGMENT.speed/800000.0f); // m/s/s
  gravity *= rows;

  if (SEGENV.aux0 < 2) { //FLARE
    if (SEGENV.aux0 == 0) { //init flare
      flare->pos = 0;
      flare->posX = SEGMENT.is2D() ? hw_random16(2,cols-3) : (SEGMENT.intensity > hw_random8()); // will enable random firing side on 1D
      unsigned peakHeight = 75 + hw_random8(180); //0-255
      peakHeight = (peakHeight * (rows -1)) >> 8;
      flare->vel = sqrtf(-2.0f * gravity * peakHeight);
      flare->velX = SEGMENT.is2D() ? (hw_random8(9)-4)/64.0f : 0; // no X velocity on 1D
      flare->col = 255; //brightness
      SEGENV.aux0 = 1;
    }

    // launch
    if (flare->vel > 12 * gravity) {
      // flare
      if (SEGMENT.is2D()) SEGMENT.setPixelColorXY(unsigned(flare->posX), rows - uint16_t(flare->pos) - 1, flare->col, flare->col, flare->col);
      else                SEGMENT.setPixelColor((flare->posX > 0.0f) ? rows - int(flare->pos) - 1 : int(flare->pos), flare->col, flare->col, flare->col);
      flare->pos  += flare->vel;
      flare->pos  = constrain(flare->pos, 0, rows-1);
      if (SEGMENT.is2D()) {
        flare->posX += flare->velX;
        flare->posX = constrain(flare->posX, 0, cols-1);
      }
      flare->vel  += gravity;
      flare->col  -= 2;
    } else {
      SEGENV.aux0 = 2;  // ready to explode
    }
  } else if (SEGENV.aux0 < 4) {
    /*
     * Explode!
     *
     * Explosion happens where the flare ended.
     * Size is proportional to the height.
     */
    unsigned nSparks = flare->pos + hw_random8(4);
    nSparks = std::max(nSparks, 4U);  // This is not a standard constrain; numSparks is not guaranteed to be at least 4
    nSparks = std::min(nSparks, numSparks);

    // initialize sparks
    if (SEGENV.aux0 == 2) {
      for (unsigned i = 1; i < nSparks; i++) {
        sparks[i].pos  = flare->pos;
        sparks[i].posX = flare->posX;
        sparks[i].vel  = (float(hw_random16(20001)) / 10000.0f) - 0.9f; // from -0.9 to 1.1
        sparks[i].vel *= rows<32 ? 0.5f : 1; // reduce velocity for smaller strips
        sparks[i].velX = SEGMENT.is2D() ? (float(hw_random16(20001)) / 10000.0f) - 1.0f : 0; // from -1 to 1
        sparks[i].col  = 345;//abs(sparks[i].vel * 750.0); // set colors before scaling velocity to keep them bright
        //sparks[i].col = constrain(sparks[i].col, 0, 345);
        sparks[i].colIndex = hw_random8();
        sparks[i].vel  *= flare->pos/rows; // proportional to height
        sparks[i].velX *= SEGMENT.is2D() ? flare->posX/cols : 0; // proportional to width
        sparks[i].vel  *= -gravity *50;
      }
      //sparks[1].col = 345; // this will be our known spark
      *dying_gravity = gravity/2;
      SEGENV.aux0 = 3;
    }

    if (sparks[1].col > 4) {//&& sparks[1].pos > 0) { // as long as our known spark is lit, work with all the sparks
      for (unsigned i = 1; i < nSparks; i++) {
        sparks[i].pos  += sparks[i].vel;
        sparks[i].posX += sparks[i].velX;
        sparks[i].vel  += *dying_gravity;
        sparks[i].velX += SEGMENT.is2D() ? *dying_gravity : 0;
        if (sparks[i].col > 3) sparks[i].col -= 4;

        if (sparks[i].pos > 0 && sparks[i].pos < rows) {
          if (SEGMENT.is2D() && !(sparks[i].posX >= 0 && sparks[i].posX < cols)) continue;
          unsigned prog = sparks[i].col;
          uint32_t spColor = (SEGMENT.palette) ? SEGMENT.color_wheel(sparks[i].colIndex) : SEGCOLOR(0);
          CRGBW c = BLACK; //HeatColor(sparks[i].col);
          if (prog > 300) { //fade from white to spark color
            c = color_blend(spColor, WHITE, uint8_t((prog - 300)*5));
          } else if (prog > 45) { //fade from spark color to black
            c = color_blend(BLACK, spColor, uint8_t(prog - 45));
            unsigned cooling = (300 - prog) >> 5;
            c.g = qsub8(c.g, cooling);
            c.b = qsub8(c.b, cooling * 2);
          }
          if (SEGMENT.is2D()) SEGMENT.setPixelColorXY(int(sparks[i].posX), rows - int(sparks[i].pos) - 1, c);
          else                SEGMENT.setPixelColor(int(sparks[i].posX) ? rows - int(sparks[i].pos) - 1 : int(sparks[i].pos), c);
        }
      }
      if (SEGMENT.check3) SEGMENT.blur(16);
      *dying_gravity *= .8f; // as sparks burn out they fall slower
    } else {
      SEGENV.aux0 = 6 + hw_random8(10); //wait for this many frames
    }
  } else {
    SEGENV.aux0--;
    if (SEGENV.aux0 < 4) {
      SEGENV.aux0 = 0; //back to flare
    }
  }
}
#undef MAX_SPARKS
static const char _data_FX_MODE_EXPLODING_FIREWORKS[] PROGMEM = "Fireworks 1D@Gravity,Firing side;!,!;!;12;pal=11,ix=128";
#endif // WLED_PS_DONT_REPLACE_x_FX

/*
 * Tetris or Stacking (falling bricks) Effect
 * by Blaz Kristan (AKA blazoncek) (https://github.com/blazoncek, https://blaz.at/home)
 */
//20 bytes
typedef struct Tetris {
  float    pos;
  float    speed;
  uint8_t  col;   // color index
  uint16_t brick; // brick size in pixels
  uint16_t stack; // stack size in pixels
  uint32_t step;  // 2D-fication of SEGENV.step (state)
} tetris;

void mode_tetrix(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned strips = SEGMENT.nrOfVStrips(); // allow running on virtual strips (columns in 2D segment)
  unsigned dataSize = sizeof(tetris);
  if (!SEGENV.allocateData(dataSize * strips)) FX_FALLBACK_STATIC; //allocation failed
  Tetris* drops = reinterpret_cast<Tetris*>(SEGENV.data);

  //if (SEGENV.call == 0) SEGMENT.fill(SEGCOLOR(1));  // will fill entire segment (1D or 2D), then use drop->step = 0 below

  // virtualStrip idea by @ewowi (Ewoud Wijma)
  // requires virtual strip # to be embedded into upper 16 bits of index in setPixelcolor()
  // the following functions will not work on virtual strips: fill(), fade_out(), fadeToBlack(), blur()
  struct virtualStrip {
    static void runStrip(size_t stripNr, Tetris *drop) {
      // initialize dropping on first call or segment full
      if (SEGENV.call == 0) {
        drop->stack = 0;                  // reset brick stack size
        drop->step = strip.now + 2000;     // start by fading out strip
        if (SEGMENT.check1) drop->col = 0;// use only one color from palette
      }

      if (drop->step == 0) {              // init brick
        // speed calculation: a single brick should reach bottom of strip in X seconds
        // if the speed is set to 1 this should take 5s and at 255 it should take 0.25s
        // as this is dependant on SEGLEN it should be taken into account and the fact that effect runs every FRAMETIME s
        int speed = SEGMENT.speed ? SEGMENT.speed : hw_random8(1,255);
        speed = map(speed, 1, 255, 5000, 250); // time taken for full (SEGLEN) drop
        drop->speed = float(SEGLEN * FRAMETIME) / float(speed); // set speed
        drop->pos   = SEGLEN;             // start at end of segment (no need to subtract 1)
        if (!SEGMENT.check1) drop->col = hw_random8(0,15)<<4;   // limit color choices so there is enough HUE gap
        drop->step  = 1;                  // drop state (0 init, 1 forming, 2 falling)
        drop->brick = (SEGMENT.intensity ? (SEGMENT.intensity>>5)+1 : hw_random8(1,5)) * (1+(SEGLEN>>6));  // size of brick
      }

      if (drop->step == 1) {              // forming
        if (hw_random8()>>6) {               // random drop
          drop->step = 2;                 // fall
        }
      }

      if (drop->step == 2) {              // falling
        if (drop->pos > drop->stack) {    // fall until top of stack
          drop->pos -= drop->speed;       // may add gravity as: speed += gravity
          if (int(drop->pos) < int(drop->stack)) drop->pos = drop->stack;
          for (unsigned i = unsigned(drop->pos); i < SEGLEN; i++) {
            uint32_t col = i < unsigned(drop->pos)+drop->brick ? SEGMENT.color_from_palette(drop->col, false, false, 0) : SEGCOLOR(1);
            SEGMENT.setPixelColor(indexToVStrip(i, stripNr), col);
          }
        } else {                          // we hit bottom
          drop->step = 0;                 // proceed with next brick, go back to init
          drop->stack += drop->brick;     // increase the stack size
          if (drop->stack >= SEGLEN) drop->step = strip.now + 2000; // fade out stack
        }
      }

      if (drop->step > 2) {               // fade strip
        drop->brick = 0;                  // reset brick size (no more growing)
        if (drop->step > strip.now) {
          // allow fading of virtual strip
          for (unsigned i = 0; i < SEGLEN; i++) SEGMENT.blendPixelColor(indexToVStrip(i, stripNr), SEGCOLOR(1), 25); // 10% blend
        } else {
          drop->stack = 0;                // reset brick stack size
          drop->step = 0;                 // proceed with next brick
          if (SEGMENT.check1) drop->col += 8;   // gradually increase palette index
        }
      }
    }
  };

  for (unsigned stripNr=0; stripNr<strips; stripNr++)
    virtualStrip::runStrip(stripNr, &drops[stripNr]);
}
static const char _data_FX_MODE_TETRIX[] PROGMEM = "Tetrix@!,Width,,,,One color;!,!;!;;sx=0,ix=0,pal=11,m12=1";


/*
 * Percentage display
 * Intensity values from 0-100 turn on the leds.
 */
void mode_percent(void) {

  unsigned percent = SEGMENT.intensity;
  percent = constrain(percent, 0, 200);
  unsigned active_leds = (percent < 100) ? roundf(SEGLEN * percent / 100.0f)
                                         : roundf(SEGLEN * (200 - percent) / 100.0f);

  unsigned size = (1 + ((SEGMENT.speed * SEGLEN) >> 11));
  if (SEGMENT.speed == 255) size = 255;

  if (percent <= 100) {
    for (unsigned i = 0; i < SEGLEN; i++) {
    	if (i < SEGENV.aux1) {
        if (SEGMENT.check1)
          SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(map(percent,0,100,0,255), false, false, 0));
        else
          SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
    	}
    	else {
        SEGMENT.setPixelColor(i, SEGCOLOR(1));
    	}
    }
  } else {
    for (unsigned i = 0; i < SEGLEN; i++) {
    	if (i < (SEGLEN - SEGENV.aux1)) {
        SEGMENT.setPixelColor(i, SEGCOLOR(1));
    	}
    	else {
        if (SEGMENT.check1)
          SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(map(percent,100,200,255,0), false, false, 0));
        else
          SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0));
    	}
    }
  }

  if(active_leds > SEGENV.aux1) {  // smooth transition to the target value
    SEGENV.aux1 += size;
    if (SEGENV.aux1 > active_leds) SEGENV.aux1 = active_leds;
  } else if (active_leds < SEGENV.aux1) {
    if (SEGENV.aux1 > size) SEGENV.aux1 -= size; else SEGENV.aux1 = 0;
    if (SEGENV.aux1 < active_leds) SEGENV.aux1 = active_leds;
  }
}
static const char _data_FX_MODE_PERCENT[] PROGMEM = "Percent@!,% of fill,,,,One color;!,!;!";


/*
 * Modulates the brightness similar to a heartbeat
 * (unimplemented?) tries to draw an ECG approximation on a 2D matrix
 */
void mode_heartbeat(void) {
  unsigned bpm = 40 + (SEGMENT.speed >> 3);
  uint32_t msPerBeat = (60000L / bpm);
  uint32_t secondBeat = (msPerBeat / 3);
  uint32_t bri_lower = SEGENV.aux1;
  unsigned long beatTimer = strip.now - SEGENV.step;

  bri_lower = bri_lower * 2042 / (2048 + SEGMENT.intensity);
  SEGENV.aux1 = bri_lower;

  if ((beatTimer > secondBeat) && !SEGENV.aux0) { // time for the second beat?
    SEGENV.aux1 = UINT16_MAX; //3/4 bri
    SEGENV.aux0 = 1;
  }
  if (beatTimer > msPerBeat) { // time to reset the beat timer?
    SEGENV.aux1 = UINT16_MAX; //full bri
    SEGENV.aux0 = 0;
    SEGENV.step = strip.now;
  }

  for (unsigned i = 0; i < SEGLEN; i++) {
    SEGMENT.setPixelColor(i, color_blend(SEGMENT.color_from_palette(i, true, PALETTE_SOLID_WRAP, 0), SEGCOLOR(1), uint8_t(255 - (SEGENV.aux1 >> 8))));
  }
}
static const char _data_FX_MODE_HEARTBEAT[] PROGMEM = "Heartbeat@!,!;!,!;!;01;m12=1";


//  "Pacifica"
//  Gentle, blue-green ocean waves.
//  December 2019, Mark Kriegsman and Mary Corey March.
//  For Dan.
//
//
// In this animation, there are four "layers" of waves of light.
//
// Each layer moves independently, and each is scaled separately.
//
// All four wave layers are added together on top of each other, and then
// another filter is applied that adds "whitecaps" of brightness where the
// waves line up with each other more.  Finally, another pass is taken
// over the led array to 'deepen' (dim) the blues and greens.
//
// The speed and scale and motion each layer varies slowly within independent
// hand-chosen ranges, which is why the code has a lot of low-speed 'beatsin8' functions
// with a lot of oddly specific numeric ranges.
//
// These three custom blue-green color palettes were inspired by the colors found in
// the waters off the southern coast of California, https://goo.gl/maps/QQgd97jjHesHZVxQ7
//
// Modified for WLED, based on https://github.com/FastLED/FastLED/blob/master/examples/Pacifica/Pacifica.ino
//
// Add one layer of waves into the led array
static CRGB pacifica_one_layer(uint16_t i, const CRGBPalette16& p, uint16_t cistart, uint16_t wavescale, uint8_t bri, uint16_t ioff)
{
  unsigned ci = cistart;
  unsigned waveangle = ioff;
  unsigned wavescale_half = (wavescale >> 1) + 20;

  waveangle += ((120 + SEGMENT.intensity) * i); //original 250 * i
  unsigned s16 = sin16_t(waveangle) + 32768;
  unsigned cs = scale16(s16, wavescale_half) + wavescale_half;
  ci += (cs * i);
  unsigned sindex16 = sin16_t(ci) + 32768;
  unsigned sindex8 = scale16(sindex16, 240);
  return CRGB(ColorFromPalette(p, sindex8, bri, LINEARBLEND));
}

void mode_pacifica()
{
  uint32_t nowOld = strip.now;

  CRGBPalette16 pacifica_palette_1 =
    { 0x002229, 0x001E2F, 0x001934, 0x001938, 0x00143F, 0x001443, 0x00B047, 0x00B04C,  // note: palettes are gamma inverted using gamma 2.0 to get closer to pre 16.0 looks
      0x00004F, 0x000054, 0x000062, 0x00006F, 0x00007A, 0x000085, 0x47938A, 0x64D08E };
  CRGBPalette16 pacifica_palette_2 =
    { 0x002229, 0x001E2F, 0x001934, 0x001938, 0x00143F, 0x001443, 0x00B047, 0x00B04C,
      0x00004F, 0x000054, 0x000062, 0x00006F, 0x00007A, 0x000085, 0x369B90, 0x4FDC9B };
  CRGBPalette16 pacifica_palette_3 =
    { 0x00142C, 0x00193B, 0x002247, 0x002551, 0x002C5A, 0x002F63, 0x00346B, 0x003671,
      0x003B78, 0x003F7F, 0x00478E, 0x004D9C, 0x0054A9, 0x005AB4, 0x3F7FDC, 0x5A9CFF };

  if (SEGMENT.palette) {
    pacifica_palette_1 = SEGPALETTE;
    pacifica_palette_2 = SEGPALETTE;
    pacifica_palette_3 = SEGPALETTE;
  }

  // Increment the four "color index start" counters, one for each wave layer.
  // Each is incremented at a different speed, and the speeds vary over time.
  unsigned sCIStart1 = SEGENV.aux0, sCIStart2 = SEGENV.aux1, sCIStart3 = SEGENV.step & 0xFFFF, sCIStart4 = (SEGENV.step >> 16);
  uint32_t deltams = (FRAMETIME >> 2) + ((FRAMETIME * SEGMENT.speed) >> 7);
  uint64_t deltat = (strip.now >> 2) + ((strip.now * SEGMENT.speed) >> 7);
  strip.now = deltat;

  unsigned speedfactor1 = beatsin16_t(3, 179, 269);
  unsigned speedfactor2 = beatsin16_t(4, 179, 269);
  uint32_t deltams1 = (deltams * speedfactor1) / 256;
  uint32_t deltams2 = (deltams * speedfactor2) / 256;
  uint32_t deltams21 = (deltams1 + deltams2) / 2;
  sCIStart1 += (deltams1 * beatsin88_t(1011,10,13));
  sCIStart2 -= (deltams21 * beatsin88_t(777,8,11));
  sCIStart3 -= (deltams1 * beatsin88_t(501,5,7));
  sCIStart4 -= (deltams2 * beatsin88_t(257,4,6));
  SEGENV.aux0 = sCIStart1; SEGENV.aux1 = sCIStart2;
  SEGENV.step = (sCIStart4 << 16) | (sCIStart3 & 0xFFFF);

  // Clear out the LED array to a dim background blue-green
  //SEGMENT.fill(132618);

  unsigned basethreshold = beatsin8_t( 9, 55, 65);
  unsigned wave = beat8( 7 );

  for (unsigned i = 0; i < SEGLEN; i++) {
    CRGB c = CRGB(2, 6, 10);
    // Render each of four layers, with different scales and speeds, that vary over time
    c += pacifica_one_layer(i, pacifica_palette_1, sCIStart1, beatsin16_t(3, 11 * 256, 14 * 256), beatsin8_t(10, 70, 130), 0-beat16(301));
    c += pacifica_one_layer(i, pacifica_palette_2, sCIStart2, beatsin16_t(4,  6 * 256,  9 * 256), beatsin8_t(17, 40,  80),   beat16(401));
    c += pacifica_one_layer(i, pacifica_palette_3, sCIStart3,                         6 * 256 , beatsin8_t(9, 10,38)   , 0-beat16(503));
    c += pacifica_one_layer(i, pacifica_palette_3, sCIStart4,                         5 * 256 , beatsin8_t(8, 10,28)   ,   beat16(601));

    // Add extra 'white' to areas where the four layers of light have lined up brightly
    unsigned threshold = scale8( sin8_t( wave), 20) + basethreshold;
    wave += 7;
    unsigned l = c.getAverageLight();
    if (l > threshold) {
      unsigned overage = l - threshold;
      unsigned overage2 = qadd8(overage, overage);
      c += CRGB(overage, overage2, qadd8(overage2, overage2));
    }

    //deepen the blues and greens  note: no longer needed with proper gamma in 16.0
    //c.blue  = scale8(c.blue,  145);
    //c.green = scale8(c.green, 200);
    //c |= CRGB( 2, 5, 7);

    SEGMENT.setPixelColor(i, c);
  }

  strip.now = nowOld;
}
static const char _data_FX_MODE_PACIFICA[] PROGMEM = "Pacifica@!,Angle;;!;;pal=51";


/*
 * Mode simulates a gradual sunrise
 */
void mode_sunrise() {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  //speed 0 - static sun
  //speed 1 - 60: sunrise time in minutes
  //speed 60 - 120 : sunset time in minutes - 60;
  //speed above: "breathing" rise and set
  if (SEGENV.call == 0 || SEGMENT.speed != SEGENV.aux0) {
    SEGENV.step = millis(); //save starting time, millis() because strip.now can change from sync
    SEGENV.aux0 = SEGMENT.speed;
  }

  SEGMENT.fill(BLACK);
  unsigned stage = 0xFFFF;

  uint32_t s10SinceStart = (millis() - SEGENV.step) /100; //tenths of seconds

  if (SEGMENT.speed > 120) { //quick sunrise and sunset
    unsigned counter = (strip.now >> 1) * (((SEGMENT.speed -120) >> 1) +1);
    stage = triwave16(counter);
  } else if (SEGMENT.speed) { //sunrise
    unsigned durMins = SEGMENT.speed;
    if (durMins > 60) durMins -= 60;
    uint32_t s10Target = durMins * 600;
    if (s10SinceStart > s10Target) s10SinceStart = s10Target;
    stage = map(s10SinceStart, 0, s10Target, 0, 0xFFFF);
    if (SEGMENT.speed > 60) stage = 0xFFFF - stage; //sunset
  }

  for (unsigned i = 0; i <= SEGLEN/2; i++)
  {
    //default palette is Fire    
    unsigned wave = triwave16((i * stage) / SEGLEN);
    wave = (wave >> 8) + ((wave * SEGMENT.intensity) >> 15);
    uint32_t c;
    if (wave > 240) { //clipped, full white sun
      c = SEGMENT.color_from_palette( 240, false, true, 255);
    } else { //transition
      c = SEGMENT.color_from_palette(wave, false, true, 255);
    }
    SEGMENT.setPixelColor(i, c);
    SEGMENT.setPixelColor(SEGLEN - i - 1, c);
  }
}
static const char _data_FX_MODE_SUNRISE[] PROGMEM = "Sunrise@Time [min],Width;;!;;pal=35,sx=60";


/*
 * Effects by Andrew Tuline
 */
static void phased_base(uint8_t moder) {                  // We're making sine waves here. By Andrew Tuline.

  unsigned allfreq = 16;                                          // Base frequency.
  float *phase = reinterpret_cast<float*>(&SEGENV.step);         // Phase change value gets calculated (float fits into unsigned long).
  unsigned cutOff = (255-SEGMENT.intensity);                      // You can change the number of pixels.  AKA INTENSITY (was 192).
  unsigned modVal = 5;//SEGMENT.fft1/8+1;                         // You can change the modulus. AKA FFT1 (was 5).

  unsigned index = strip.now/64;                                  // Set color rotation speed
  *phase += SEGMENT.speed/32.0;                                  // You can change the speed of the wave. AKA SPEED (was .4)

  for (unsigned i = 0; i < SEGLEN; i++) {
    if (moder == 1) modVal = (perlin8(i*10 + i*10) /16);         // Let's randomize our mod length with some Perlin noise.
    unsigned val = (i+1) * allfreq;                              // This sets the frequency of the waves. The +1 makes sure that led 0 is used.
    if (modVal == 0) modVal = 1;
    val += *phase * (i % modVal +1) /2;                          // This sets the varying phase change of the waves. By Andrew Tuline.
    unsigned b = cubicwave8(val);                                 // Now we make an 8 bit sinewave.
    b = (b > cutOff) ? (b - cutOff) : 0;                         // A ternary operator to cutoff the light.
    SEGMENT.setPixelColor(i, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(index, false, false, 0), uint8_t(b)));
    index += 256 / SEGLEN;
    if (SEGLEN > 256) index ++;                                  // Correction for segments longer than 256 LEDs
  }
}


void mode_phased_noise(void) {
  phased_base(1);
}
static const char _data_FX_MODE_PHASEDNOISE[] PROGMEM = "Phased Noise@!,!;!,!;!";


void mode_twinkleup(void) {                     // A very short twinkle routine with fade-in and dual controls. By Andrew Tuline.
  unsigned prevSeed = prng.getSeed();           // save seed so we can restore it at the end of the function
  prng.setSeed(535);                            // The randomizer needs to be re-set each time through the loop in order for the same 'random' numbers to be the same each time through.

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned ranstart = prng.random8();         // The starting value (aka brightness) for each pixel. Must be consistent each time through the loop for this to work.
    unsigned pixBri = sin8_t(ranstart + 16 * strip.now/(256-SEGMENT.speed));
    if (prng.random8() > SEGMENT.intensity) pixBri = 0;
    SEGMENT.setPixelColor(i, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(prng.random8()+strip.now/100, false, PALETTE_SOLID_WRAP, 0), pixBri));
  }

  prng.setSeed(prevSeed);                       // restore original seed so other effects can use "random" PRNG
}
static const char _data_FX_MODE_TWINKLEUP[] PROGMEM = "Twinkleup@!,Intensity;!,!;!;;m12=0";


// Peaceful noise that's slow and with gradually changing palettes. Does not support WLED palettes or default colours or controls.
void mode_noisepal(void) {                                    // Slow noise palette by Andrew Tuline.
  unsigned scale = 15 + (SEGMENT.intensity >> 2); //default was 30
  //#define scale 30

  unsigned dataSize = sizeof(CRGBPalette16) * 2; //allocate space for 2 Palettes (2 * 16 * 3 = 96 bytes)
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  CRGBPalette16* palettes = reinterpret_cast<CRGBPalette16*>(SEGENV.data);

  unsigned changePaletteMs = 4000 + SEGMENT.speed *10; //between 4 - 6.5sec
  if (strip.now - SEGENV.step > changePaletteMs)
  {
    SEGENV.step = strip.now;

    unsigned baseI = hw_random8();
    uint32_t minBri = gamma8inv(128); // use gamma inversion on min brightness value to restore pre 16.0 looks (more brilliant palettes)
    palettes[1] = CRGBPalette16(CHSV(baseI+hw_random8(64), 255, hw_random8(minBri,255)), CHSV(baseI+128, 255, hw_random8(minBri,255)), CHSV(baseI+hw_random8(92), 192, hw_random8(minBri,255)), CHSV(baseI+hw_random8(92), 255, hw_random8(minBri,255)));
  }

  //EVERY_N_MILLIS(10) { //(don't have to time this, effect function is only called every 24ms)
  nblendPaletteTowardPalette(palettes[0], palettes[1], 48);               // Blend towards the target palette over 48 iterations.

  if (SEGMENT.palette > 0) palettes[0] = SEGPALETTE;

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned index = perlin8(i*scale, SEGENV.aux0+i*scale);                // Get a value from the noise function. I'm using both x and y axis.
    SEGMENT.setPixelColor(i,  ColorFromPalette(palettes[0], index, 255, LINEARBLEND));  // Use my own palette.
  }

  SEGENV.aux0 += beatsin8_t(10,1,4);                                        // Moving along the distance. Vary it a bit with a sine wave.
}
static const char _data_FX_MODE_NOISEPAL[] PROGMEM = "Noise Pal@!,Scale;;!";


// Sine waves that have controllable phase change speed, frequency and cutoff. By Andrew Tuline.
// SEGMENT.speed ->Speed, SEGMENT.intensity -> Frequency (SEGMENT.fft1 -> Color change, SEGMENT.fft2 -> PWM cutoff)
//



#define SPOT_TYPE_SOLID       0
#define SPOT_TYPE_GRADIENT    1
#define SPOT_TYPE_2X_GRADIENT 2
#define SPOT_TYPE_2X_DOT      3
#define SPOT_TYPE_3X_DOT      4
#define SPOT_TYPE_4X_DOT      5
#define SPOT_TYPES_COUNT      6
#ifdef ESP8266
  #define SPOT_MAX_COUNT 17          //Number of simultaneous waves
#else
  #define SPOT_MAX_COUNT 49          //Number of simultaneous waves
#endif

#ifdef WLED_PS_DONT_REPLACE_1D_FX
//13 bytes
typedef struct Spotlight {
  float speed;
  uint8_t colorIdx;
  int16_t position;
  unsigned long lastUpdateTime;
  uint8_t width;
  uint8_t type;
} spotlight;

#endif // WLED_PS_DONT_REPLACE_1D_FX


/*
  Image effect
  Draws a .gif image from filesystem on the matrix/strip
*/
void mode_image(void) {
  #ifndef WLED_ENABLE_GIF
  FX_FALLBACK_STATIC;
  #else
  renderImageToSegment(SEGMENT);
  #endif
  // if (status != 0 && status != 254 && status != 255) {
  //   Serial.print("GIF renderer return: ");
  //   Serial.println(status);
  // }
}
// rev/mi/rY/mY=0: 与 Scrolling Text 一致，加载默认值时清段落方向标志，
// 否则上一灯效遗留的 rY 会把图文上下颠倒。App patch 不带 fxdef 时靠 App 显式下发。
static const char _data_FX_MODE_IMAGE[] PROGMEM = "Image@!,Blur,;;;12;sx=128,ix=0,rev=0,mi=0,rY=0,mY=0";


/*
  TV Simulator
  Modified and adapted to WLED by Def3nder, based on "Fake TV Light for Engineers" by Phillip Burgess https://learn.adafruit.com/fake-tv-light-for-engineers/arduino-sketch
*/
//43 bytes
typedef struct TvSim {
  uint32_t totalTime = 0;
  uint32_t fadeTime  = 0;
  uint32_t startTime = 0;
  uint32_t elapsed   = 0;
  uint32_t pixelNum  = 0;
  uint16_t sliderValues = 0;
  uint32_t sceeneStart    = 0;
  uint32_t sceeneDuration = 0;
  uint16_t sceeneColorHue = 0;
  uint8_t  sceeneColorSat = 0;
  uint8_t  sceeneColorBri = 0;
  uint8_t  actualColorR = 0;
  uint8_t  actualColorG = 0;
  uint8_t  actualColorB = 0;
  uint16_t pr = 0; // Prev R, G, B
  uint16_t pg = 0;
  uint16_t pb = 0;
} tvSim;

void mode_tv_simulator(void) {
  int nr, ng, nb, r, g, b, i, hue;
  uint8_t  sat, bri, j;

  if (!SEGENV.allocateData(sizeof(tvSim))) FX_FALLBACK_STATIC; //allocation failed
  TvSim* tvSimulator = reinterpret_cast<TvSim*>(SEGENV.data);

  uint8_t colorSpeed     = map(SEGMENT.speed,     0, UINT8_MAX,  1, 20);
  uint8_t colorIntensity = map(SEGMENT.intensity, 0, UINT8_MAX, 10, 30);

  i = SEGMENT.speed << 8 | SEGMENT.intensity;
  if (i != tvSimulator->sliderValues) {
    tvSimulator->sliderValues = i;
    SEGENV.aux1 = 0;
  }

    // create a new sceene
    if (((strip.now - tvSimulator->sceeneStart) >= tvSimulator->sceeneDuration) || SEGENV.aux1 == 0) {
      tvSimulator->sceeneStart    = strip.now;                                               // remember the start of the new sceene
      tvSimulator->sceeneDuration = hw_random16(60* 250* colorSpeed, 60* 750 * colorSpeed);    // duration of a "movie sceene" which has similar colors (5 to 15 minutes with max speed slider)
      tvSimulator->sceeneColorHue = hw_random16(   0, 768);                                    // random start color-tone for the sceene
      tvSimulator->sceeneColorSat = hw_random8 ( 100, 130 + colorIntensity);                   // random start color-saturation for the sceene
      tvSimulator->sceeneColorBri = hw_random8 ( 200, 240);                                    // random start color-brightness for the sceene
      SEGENV.aux1 = 1;
      SEGENV.aux0 = 0;
    }

    // slightly change the color-tone in this sceene
    if (SEGENV.aux0 == 0) {
      // hue change in both directions
      j = hw_random8(4 * colorIntensity);
      hue = (hw_random8() < 128) ? ((j < tvSimulator->sceeneColorHue)       ? tvSimulator->sceeneColorHue - j : 767 - tvSimulator->sceeneColorHue - j) :  // negative
                                ((j + tvSimulator->sceeneColorHue) < 767 ? tvSimulator->sceeneColorHue + j : tvSimulator->sceeneColorHue + j - 767) ;  // positive

      // saturation
      j = hw_random8(2 * colorIntensity);
      sat = (tvSimulator->sceeneColorSat - j) < 0 ? 0 : tvSimulator->sceeneColorSat - j;

      // brightness
      j = hw_random8(100);
      bri = (tvSimulator->sceeneColorBri - j) < 0 ? 0 : tvSimulator->sceeneColorBri - j;

      // calculate R,G,B from HSV
      // Source: https://blog.adafruit.com/2012/03/14/constant-brightness-hsb-to-rgb-algorithm/
      { // just to create a local scope for  the variables
        uint8_t temp[5], n = (hue >> 8) % 3;
        uint8_t x = ((((hue & 255) * sat) >> 8) * bri) >> 8;
        uint8_t s = (  (256 - sat) * bri) >> 8;
        temp[0] = temp[3] =       s;
        temp[1] = temp[4] =   x + s;
        temp[2] =           bri - x;
        tvSimulator->actualColorR = temp[n + 2];
        tvSimulator->actualColorG = temp[n + 1];
        tvSimulator->actualColorB = temp[n    ];
      }
    }
    // expand to 16 bit
    nr = (uint8_t)(tvSimulator->actualColorR) * 257; // New R/G/B
    ng = (uint8_t)(tvSimulator->actualColorG) * 257;
    nb = (uint8_t)(tvSimulator->actualColorB) * 257;

  if (SEGENV.aux0 == 0) {  // initialize next iteration
    SEGENV.aux0 = 1;

    // randomize total duration and fade duration for the actual color
    tvSimulator->totalTime = hw_random16(250, 2500);                   // Semi-random pixel-to-pixel time
    tvSimulator->fadeTime  = hw_random16(0, tvSimulator->totalTime);   // Pixel-to-pixel transition time
    if (hw_random8(10) < 3) tvSimulator->fadeTime = 0;                 // Force scene cut 30% of time

    tvSimulator->startTime = strip.now;
  } // end of initialization

  // how much time is elapsed ?
  tvSimulator->elapsed = strip.now - tvSimulator->startTime;

  // fade from prev color to next color
  if (tvSimulator->elapsed < tvSimulator->fadeTime) {
    r = map(tvSimulator->elapsed, 0, tvSimulator->fadeTime, tvSimulator->pr, nr);
    g = map(tvSimulator->elapsed, 0, tvSimulator->fadeTime, tvSimulator->pg, ng);
    b = map(tvSimulator->elapsed, 0, tvSimulator->fadeTime, tvSimulator->pb, nb);
  } else { // Avoid divide-by-zero in map()
    r = nr;
    g = ng;
    b = nb;
  }

  // set strip color
  for (i = 0; i < (int)SEGLEN; i++) {
    SEGMENT.setPixelColor(i, r >> 8, g >> 8, b >> 8);  // Quantize to 8-bit
  }

  // if total duration has passed, remember last color and restart the loop
  if ( tvSimulator->elapsed >= tvSimulator->totalTime) {
    tvSimulator->pr = nr; // Prev RGB = new RGB
    tvSimulator->pg = ng;
    tvSimulator->pb = nb;
    SEGENV.aux0 = 0;
  }
}
static const char _data_FX_MODE_TV_SIMULATOR[] PROGMEM = "TV Simulator@!,!;;!;01";


/*
  Aurora effect by @Mazen
  improved and converted to integer math by @dedehai
*/

//CONFIG
#ifdef ESP8266
  #define W_MAX_COUNT  9          //Number of simultaneous waves
#else
  #define W_MAX_COUNT 20          //Number of simultaneous waves
#endif
#define W_MAX_SPEED 6             //Higher number, higher speed
#define W_WIDTH_FACTOR 6          //Higher number, smaller waves

// fixed-point math scaling
#define AW_SHIFT 16
#define AW_SCALE (1 << AW_SHIFT)  // 65536 representing 1.0

// 32 bytes
class AuroraWave {
  private:
    int32_t center;               // scaled by AW_SCALE
    uint32_t ageFactor_cached;    // cached age factor scaled by AW_SCALE
    uint16_t ttl;
    uint16_t age;
    uint16_t width;
    uint16_t basealpha;           // scaled by AW_SCALE
    uint16_t speed_factor;        // scaled by AW_SCALE
    int16_t  wave_start;          // wave start LED index
    int16_t  wave_end;            // wave end LED index
    bool goingleft;
    bool alive = true;
    CRGBW basecolor;

  public:
    void init(uint32_t segment_length, CRGBW color) {
      ttl = hw_random16(500, 1501);
      basecolor = color;
      basealpha = hw_random8(60, 100) * AW_SCALE / 100; // 0-99% note: if using 100% there is risk of integer overflow
      age = 0;
      width = hw_random16(segment_length / 20, segment_length / W_WIDTH_FACTOR) + 1;
      center = (((uint32_t)hw_random8(101) << AW_SHIFT) / 100) * segment_length; // 0-100%
      goingleft = hw_random8() & 0x01; // 50/50 chance
      speed_factor = (((uint32_t)hw_random8(10, 31) * W_MAX_SPEED) << AW_SHIFT) / (100 * 255);
      alive = true;
    }

    void updateCachedValues() {
      uint32_t half_ttl = ttl >> 1;
      if (age < half_ttl) {
        ageFactor_cached = ((uint32_t)age << AW_SHIFT) / half_ttl;
      } else {
        ageFactor_cached = ((uint32_t)(ttl - age) << AW_SHIFT) / half_ttl;
      }
      if (ageFactor_cached >= AW_SCALE) ageFactor_cached = AW_SCALE - 1; // prevent overflow

      uint32_t center_led = center >> AW_SHIFT;
      wave_start = (int16_t)center_led - (int16_t)width;
      wave_end = (int16_t)center_led + (int16_t)width;
    }

    CRGBW getColorForLED(int ledIndex) {
      // linear brightness falloff from center to edge of wave
      if (ledIndex < wave_start || ledIndex > wave_end) return 0;
      int32_t ledIndex_scaled = (int32_t)ledIndex << AW_SHIFT;
      int32_t offset = ledIndex_scaled - center;
      if (offset < 0) offset = -offset;
      uint32_t offsetFactor = offset / width;  // scaled by AW_SCALE
      if (offsetFactor > AW_SCALE) return 0;   // outside of wave
      uint32_t brightness_factor = (AW_SCALE - offsetFactor);
      brightness_factor = (brightness_factor * ageFactor_cached) >> AW_SHIFT;
      brightness_factor = (brightness_factor * basealpha) >> AW_SHIFT;

      CRGBW rgb;
      rgb.r = (basecolor.r * brightness_factor) >> AW_SHIFT;
      rgb.g = (basecolor.g * brightness_factor) >> AW_SHIFT;
      rgb.b = (basecolor.b * brightness_factor) >> AW_SHIFT;
      rgb.w = (basecolor.w * brightness_factor) >> AW_SHIFT;

      return rgb;
    };

    //Change position and age of wave
    //Determine if its still "alive"
    void update(uint32_t segment_length, uint32_t speed) {
      int32_t step = speed_factor * speed;
      center += goingleft ? -step : step;
      age++;

      if (age > ttl) {
        alive = false;
      } else {
        uint32_t width_scaled = (uint32_t)width << AW_SHIFT;
        uint32_t segment_length_scaled = segment_length << AW_SHIFT;

         if (goingleft) {
           if (center < - (int32_t)width_scaled) {
             alive = false;
           }
         } else {
           if (center > (int32_t)segment_length_scaled + (int32_t)width_scaled) {
             alive = false;
           }
         }
      }
    };

    bool stillAlive() { return alive; }
};

void mode_aurora(void) {
  AuroraWave* waves;
  SEGENV.aux1 = map(SEGMENT.intensity, 0, 255, 2, W_MAX_COUNT); // aux1 = Wavecount
  if (!SEGENV.allocateData(sizeof(AuroraWave) * SEGENV.aux1)) {
    FX_FALLBACK_STATIC;
  }
  waves = reinterpret_cast<AuroraWave*>(SEGENV.data);

  // note: on first call, SEGENV.data is zero -> all waves are dead and will be initialized
  for (int i = 0; i < SEGENV.aux1; i++) {
    waves[i].update(SEGLEN, SEGMENT.speed);
    if (!(waves[i].stillAlive())) {
      waves[i].init(SEGLEN, SEGMENT.color_from_palette(hw_random8(), false, false, hw_random8(0, 3)));
    }
    waves[i].updateCachedValues();
  }

  uint8_t backlight = 0; // note: original code used 1, with inverse gamma applied background would never be black
  if (SEGCOLOR(0)) backlight++;
  if (SEGCOLOR(1)) backlight++;
  if (SEGCOLOR(2)) backlight++;
  backlight = gamma8inv(backlight); // preserve backlight when using gamma correction

  for (unsigned i = 0; i < SEGLEN; i++) {
    CRGBW mixedRgb = CRGBW(backlight, backlight, backlight);

    for (int j = 0; j < SEGENV.aux1; j++) {
      CRGBW rgb = waves[j].getColorForLED(i);
      mixedRgb = color_add(mixedRgb, rgb); // sum all waves influencing this pixel
    }

    SEGMENT.setPixelColor(i, mixedRgb);
  }
}
static const char _data_FX_MODE_AURORA[] PROGMEM = "Aurora@!,!;1,2,3;!;;sx=24,pal=50";


/** Softly floating colorful clouds.
 * This is a very smooth effect that moves colorful clouds randomly around the LED strip.
 * It was initially intended for rather unobtrusive ambient lights (with very slow speed settings).
 * Nevertheless, it appears completely different and quite vibrant when the sliders are moved near
 * to their limits. No matter in which direction or in which combination...
 * Ported to WLED from https://github.com/JoaDick/EyeCandy/blob/master/ColorClouds.h
 */
void mode_ColorClouds()
{
  // Set random start points for clouds and color.
  if (SEGENV.call == 0) {
    SEGENV.aux0 = hw_random16();
    SEGENV.aux1 = hw_random16();
  }
  const uint32_t volX0 = SEGENV.aux0;
  const uint32_t hueX0 = SEGENV.aux1;
  const uint8_t hueOffset0 = volX0 + hueX0; // derive a 3rd random number

  // Makes a very soft wraparound of the color palette by putting more emphasis on the begin & end
  // of the palette (or on the red'ish colors in case of a rainbow spectrum).
  // This gives the effect oftentimes an even more calm perception.
  const bool cozy = SEGMENT.check3;

  // Higher values make the clouds move faster.
  const uint32_t volSpeed = 1 + SEGMENT.speed;
  
  // Higher values make the color change faster.
  const uint32_t hueSpeed = 1 + SEGMENT.intensity;
  
  // Higher values make more clouds (but smaller ones).
  const uint32_t volSqueeze = 8 + SEGMENT.custom1;
  
  // Higher values make the clouds more colorful.
  const uint32_t hueSqueeze = SEGMENT.custom2;

  // Higher values make larger gaps between the clouds.
  const int32_t volCutoff   = 12500 + SEGMENT.custom3 * 900;
  const int32_t volSaturate = 52000;
  // Note: When adjusting these calculations, ensure that volCutoff is always smaller than volSaturate.

  const uint32_t now = strip.now;
  const uint32_t volT = now * volSpeed / 8;
  const uint32_t hueT = now * hueSpeed / 8;
  const uint8_t hueOffset = beat88(64) >> 8;

  for (int i = 0; i < SEGLEN; i++) {
    const uint32_t volX = i * volSqueeze * 64;
    int32_t vol = perlin16(volX0 + volX, volT);
    vol = map(vol, volCutoff, volSaturate, 0, 255);
    vol = constrain(vol, 0, 255);

    const uint32_t hueX = i * hueSqueeze * 8;
    uint8_t hue = perlin16(hueX0 + hueX, hueT) >> 7;
    hue += hueOffset0;
    hue += hueOffset;
    if (cozy) {
      hue = cos8_t(128 + hue / 2);
    }

    uint32_t pixel;
    if (SEGMENT.palette) { pixel = SEGMENT.color_from_palette(hue, false, true, 0, vol); }
    else { pixel = CRGBW(CHSV32(hue, 255, vol)); }

    // Suppress extremely dark pixels to avoid flickering of plain r/g/b.
    if (int(R(pixel)) + G(pixel) + B(pixel) <= 2) {
      pixel = 0;
    }

    SEGMENT.setPixelColor(i, pixel);
  }
}
static const char _data_FX_MODE_COLORCLOUDS[] PROGMEM = "Color Clouds@!,!,Clouds,Colors,Distance,,,Cozy;;!;;sx=24,ix=32,c1=48,c2=64,c3=12,pal=0";


// WLED-SR effects

/////////////////////////
//     Perlin Move     //
/////////////////////////
// 16 bit perlinmove. Use Perlin Noise instead of sinewaves for movement. By Andrew Tuline.
// Controls are speed, # of pixels, faderate.
void mode_perlinmove(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  SEGMENT.fade_out(255-SEGMENT.custom1);
  for (int i = 0; i < SEGMENT.intensity/16 + 1; i++) {
    unsigned locn = perlin16(strip.now*128/(260-SEGMENT.speed)+i*15000, strip.now*128/(260-SEGMENT.speed)); // Get a new pixel location from moving noise.
    unsigned pixloc = map(locn, 50*256, 192*256, 0, SEGLEN-1);                                            // Map that to the length of the strand, and ensure we don't go over.
    SEGMENT.setPixelColor(pixloc, SEGMENT.color_from_palette(pixloc%255, false, PALETTE_SOLID_WRAP, 0));
  }
} // mode_perlinmove()
static const char _data_FX_MODE_PERLINMOVE[] PROGMEM = "Perlin Move@!,# of pixels,Fade rate;!,!;!";


/////////////////////////
//     Waveins         //
/////////////////////////
// Uses beatsin8() + phase shifting. By: Andrew Tuline


//////////////////////////////
//     Flow Stripe          //
//////////////////////////////
// By: ldirko  https://editor.soulmatelights.com/gallery/392-flow-led-stripe , modifed by: Andrew Tuline, fixed by @DedeHai
void mode_FlowStripe(void) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  const int hl = SEGLEN * 10 / 13;
  uint8_t hue = strip.now / (SEGMENT.speed+1);
  uint32_t t = strip.now / (SEGMENT.intensity/8+1);

  for (unsigned i = 0; i < SEGLEN; i++) {
    int c = ((abs((int)i - hl) * 127) / hl);
    c = sin8_t(c);
    c = sin8_t(c / 2 + t);
    byte b = sin8_t(c + t/8);
    SEGMENT.setPixelColor(i, SEGMENT.color_from_palette(b + hue, false, true, 3));
  }
} // mode_FlowStripe()
static const char _data_FX_MODE_FLOWSTRIPE[] PROGMEM = "Flow Stripe@Hue speed,Effect speed;;!;pal=11";

/*
  Shimmer effect: moves a gradient with optional modulators across the strip at a given interval, up to 60 seconds
  It can be used as an overlay to other effects or standalone
  by DedeHai (Damian Schneider), based on idea from @Charming-Lime (#4905)
*/
void mode_shimmer() {
  if(!SEGENV.allocateData(sizeof(uint32_t))) { FX_FALLBACK_STATIC; }
  uint32_t* lastTime = reinterpret_cast<uint32_t*>(SEGENV.data);

  uint32_t radius = (SEGMENT.custom1 * SEGLEN >> 7) + 1;        // [1, 2*SEGLEN+1] pixels
  uint32_t traversalDistance = (SEGLEN + 2 * radius) << 8;      // total subpixels to cross, 1 pixel = 256 subpixels
  uint32_t traversalTime = 200 + (255 - SEGMENT.speed) * 80;    // [200, 20600] ms
  uint32_t speed = ((traversalDistance << 5) / traversalTime);  // subpixels/512ms
  int32_t  position = static_cast<int32_t>(SEGENV.step);        // current position in subpixels
  uint16_t inputstate = (uint16_t(SEGMENT.intensity) << 8) | uint16_t(SEGMENT.custom1); // current user input state

  // init
  if (SEGENV.call == 0 || inputstate != SEGENV.aux1) {
    position = -(radius << 8);
    SEGENV.aux0 = 0; // aux0 is pause timer
    *lastTime = strip.now;
    SEGENV.aux1 = inputstate; // save user input state
  }

  if(SEGMENT.speed) {
    uint32_t deltaTime = (strip.now - *lastTime) & 0x7F; // clamp to 127ms to avoid overflows. note: speed*deltaTime can still overflow for segments > ~10k pixels
    *lastTime = strip.now;

    if (SEGENV.aux0 > 0) {
      SEGENV.aux0 = (SEGENV.aux0 > deltaTime) ? SEGENV.aux0 - deltaTime : 0;
    } else {
      // calculate movement step and update position
      int32_t step = 1 + ((speed * deltaTime) >> 5); // subpixels moved this frame. note >>5 as speed is in subpixels/512ms
      position += step;
      int endposition = (SEGLEN + radius) << 8;
      if (position > endposition) {
        SEGENV.aux0 = SEGMENT.intensity * 236; // [0, 60180] ms pause
        if(SEGMENT.check3) SEGENV.aux0 = hw_random(SEGENV.aux0 + 1000); // randomise interval, +1 second to affect low intensity values
        position = -(radius << 8); // reset to start position (out of frame)
      }
      SEGENV.step = (uint32_t)position; // save back
    }

    if (SEGMENT.check2)
      position = (SEGLEN << 8) - position;   // invert position (and direction)
  } else {
    position = (SEGLEN << 7); // at speed=0, make it static in the center (this enables to use modulators only)
  }

  for (int i = 0; i < SEGLEN; i++) {
    uint32_t dist = abs(position - (i << 8));
    if (dist < (radius << 8)) {
      uint32_t color = SEGMENT.color_from_palette(i * 255 / SEGLEN, false, false, 0);
      uint8_t blend = dist / radius; // linear gradient note: dist is in subpixels, radius in pixels, result is [0, 255] since dist < radius*256
      if (SEGMENT.custom2) {
        uint8_t modVal; // modulation value
        if (SEGMENT.check1) {
          modVal = (sin16_t((i * SEGMENT.custom2 << 6) + (strip.now * SEGMENT.custom3 << 5)) >> 8) + 128; // sine modulation: regular "Zebra" stripes
        } else {
          modVal = perlin16((i * SEGMENT.custom2 << 7), strip.now * SEGMENT.custom3 << 5) >> 8; // perlin noise modulation
        }
        color = color_fade(color, modVal, true); // dim by modulator value
      }
      SEGMENT.setPixelColor(i, color_blend(color, SEGCOLOR(1), blend)); // blend to background color
    } else {
      SEGMENT.setPixelColor(i, SEGCOLOR(1));
    }
  }
}
static const char _data_FX_MODE_SHIMMER[] PROGMEM = "Shimmer@Speed,Interval,Size,Granular,Flow,Zebra,Reverse,Sporadic;Fx,Bg,Cx;!;1;pal=15,sx=220,ix=10,c2=0,c3=0";

#ifndef WLED_DISABLE_2D
///////////////////////////////////////////////////////////////////////////////
//***************************  2D routines  ***********************************


/////////////////////////////
//    2D Analog Clock      //
/////////////////////////////
void mode_2DAnalogClock(void) {                  // By Andras Fekete (bandi13)
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up
  const int cols = SEG_W;
  const int rows = SEG_H;

  // use odd sized circle, to have a well-defined center pixel
  const int centerX = (cols - 1) / 2;
  const int centerY = (rows - 1) / 2;

  const int radius = min(centerX, centerY);
  const bool soft = radius > 6 && SEGMENT.check2;

  SEGMENT.fadeToBlackBy(240);
  SEGMENT.drawCircle(centerX, centerY, radius, DARKGREY, soft);
  if (radius > 8) SEGMENT.drawCircle(centerX, centerY, radius-1, DARKGREY, soft); // thicker circle

  unsigned hoursInDay =  hour(localTime) % 12;  // analog clock is always 12 hours not 24 hours
  unsigned minutesInDay = minute(localTime);
  unsigned secondsInDay = second(localTime);

  float hourAngle = radians(30.0f * (hoursInDay + minutesInDay / 60.0f) - 90.0f);
  int hourLen = radius / 2;
  int hourX = centerX + hourLen * cos_t(hourAngle);
  int hourY = centerY + hourLen * sin_t(hourAngle);

  float minuteAngle = radians(6.0f * (minutesInDay + secondsInDay / 60.0f) - 90.0f);
  int minuteLen = (radius * 7) / 10;
  int minuteX = centerX + minuteLen * cos_t(minuteAngle);
  int minuteY = centerY + minuteLen * sin_t(minuteAngle);

  if (SEGMENT.check1) {
    float secondAngle = radians(6.0f * secondsInDay - 90.0f);
    int secondLen = (radius * 9) / 10;
    int secondX = centerX + secondLen * cos_t(secondAngle);
    int secondY = centerY + secondLen * sin_t(secondAngle);
    SEGMENT.drawLine(centerX, centerY, secondX, secondY, SEGCOLOR(2) != BLACK ? SEGCOLOR(2) : BLUE, soft);
  }

  SEGMENT.drawLine(centerX, centerY, minuteX, minuteY, SEGCOLOR(1) != BLACK ? SEGCOLOR(1) : GREEN, soft);
  SEGMENT.drawLine(centerX, centerY, hourX, hourY, SEGCOLOR(0) != BLACK ? SEGCOLOR(0) : RED, soft);

} // mode_2DAnalogClock()
static const char _data_FX_MODE_2DANALOGCLOCK[] PROGMEM = "Analog Clock 2D@,,,,,Seconds,Soft;Hour,Minute,Second;;2;o1=1,o2=1";


// 光屿 LumiIsle 招牌开机灯效：极光之舞 (Aurora Dance)
// 视觉特征：
// 1. 底部一圈呼吸感青色涟漪底座（呼应图标底部波纹）
// 2. 两条反向交织螺旋上升的半透明极光丝带，交叉处自动产生高亮丝绸叠加质感
// 3. 色彩自下而上由 亮青 (#00F5FF) -> 蔚蓝 (#1E78FF) -> 紫罗兰 (#AF28FF) 平滑过渡
// 4. 开机前 2.2 秒自带"由底向上点亮升腾"的迎宾动画
// 5. 2D 逻辑 y 轴口径：y=0 在物理顶部、y=rows-1 在物理底部（实测 ledmap.json：
//    map[0]=22、map[198]=0，物理 0 号灯在柱底）。底部涟漪、自下而上渐变与升腾遮罩均按此翻转。
//
// 相对上游写法的适配（本仓库 WLED 版本）：
//   - 效果函数签名必须是 void（mode_ptr = void (*)(void)），不是 uint16_t
//   - 数学函数是 sin8_t / cos8_t / beatsin8_t（带 _t 后缀）
//   - 颜色混合用 color_blend()（返回 uint32_t），没有 blend()
//   - 尺寸用 SEG_W / SEG_H（2D 效果的惯用取法）
//   - 开机计时不能用 aux0 存毫秒（uint16_t 每 65 秒回绕），改用 SEGENV.call 帧计数
void mode_lumi_aurora(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const uint16_t cols = SEG_W;   // 圆柱圆周列数（如 32）
  const uint16_t rows = SEG_H;   // 圆柱垂直行数（如 18）
  if (cols <= 1 || rows <= 1) return;

  // 开机升腾动画：用帧计数推进，避免毫秒时间戳在 uint16_t 里回绕。
  // 约 2.2 秒走完全柱（以 60fps 估算 132 帧），SEGENV.call 在效果切换时归零。
  const uint16_t bootFrames = 132;
  uint32_t bootProgress = 255;
  if (SEGENV.call < bootFrames) {
    bootProgress = (SEGENV.call * 255UL) / bootFrames;
  }

  // 流动速度受 WLED 面板 Speed 滑块控制；扭曲幅度受 Intensity 滑块控制
  uint32_t t = (strip.now * (12 + (SEGMENT.speed >> 2))) >> 7;
  uint8_t twist = 10 + (SEGMENT.intensity >> 3); // 螺旋交织角度跨度

  // 底部青色涟漪呼吸亮度
  uint8_t rippleBreath = beatsin8_t(18, 90, 210);

  for (uint16_t y = 0; y < rows; y++) {
    // 本机 2D 逻辑坐标的 y 方向：y=0 在物理顶部，y=rows-1 在物理底部
    // （实测 ledmap.json：map[0]=22、map[198]=0，物理 0 号灯在柱底 ⇒ 逻辑 y 向下递增）
    // 归一化高度比例 posY: 0 (最底部) -> 255 (最顶部)，因此需要翻转 y。
    uint8_t posY = ((rows - 1 - y) * 255) / (rows - 1);

    // 开机升腾遮罩：未升腾到的高处保持暗场
    uint8_t heightMask = 255;
    if (bootProgress < 255) {
      if (posY > bootProgress) {
        heightMask = 0;
      } else if (bootProgress - posY < 32) {
        heightMask = ((bootProgress - posY) * 255) / 32;
      }
    }

    // 计算当前高度的垂直主色调：底部亮青 -> 中部蔚蓝 -> 顶部紫罗兰
    // color_blend() 返回 uint32_t 颜色值，不是 CRGB，直接用 uint32_t 承载。
    uint32_t ribbonColor;
    if (posY < 128) {
      // 下半段：亮青 0x00F5FF 过渡到 蔚蓝 0x1E78FF
      uint8_t frac = posY * 2;
      ribbonColor = color_blend(0x00F5FF, 0x1E78FF, frac);
    } else {
      // 上半段：蔚蓝 0x1E78FF 过渡到 紫罗兰 0xAF28FF
      uint8_t frac = (posY - 128) * 2;
      ribbonColor = color_blend(0x1E78FF, 0xAF28FF, frac);
    }

    // 两条极光丝带在当前高度的圆周中心角（0~255 代表 0°~360°）
    // sin8_t/cos8_t 只收 uint8_t，相位按模 256 环绕，显式截断以免依赖隐式转换。
    uint8_t centerA = (sin8_t((uint8_t)((posY * twist) / 16 + t)) + (uint8_t)(t >> 1)) & 0xFF;
    uint8_t centerB = (cos8_t((uint8_t)((posY * twist) / 14 - (t >> 1))) + 110 - (uint8_t)(t >> 2)) & 0xFF;

    for (uint16_t x = 0; x < cols; x++) {
      // 当前列在圆柱圆周上的角度（0~255 无缝闭环）
      uint8_t angleX = (x * 256) / cols;

      // 计算到丝带 A 的圆周最短距离（0~128）
      uint8_t diffA = abs((int)angleX - (int)centerA);
      if (diffA > 128) diffA = 256 - diffA;

      // 计算到丝带 B 的圆周最短距离（0~128）
      uint8_t diffB = abs((int)angleX - (int)centerB);
      if (diffB > 128) diffB = 256 - diffB;

      // 丝绸柔光衰减曲线（宽度约占圆周 1/4，经 20mm 空气腔与扩散膜后呈现顺滑丝带）
      uint8_t glowA = (diffA < 46) ? scale8(255 - (diffA * 255) / 46, 255 - (diffA * 255) / 46) : 0;
      uint8_t glowB = (diffB < 42) ? scale8(255 - (diffB * 255) / 42, 255 - (diffB * 255) / 42) : 0;

      // 合成主丝带（亮）与副丝带（略柔和）
      CRGB pixel(ribbonColor);
      pixel.nscale8(glowA);

      CRGB secondRibbon(ribbonColor);
      secondRibbon.nscale8(scale8(glowB, 195));

      // 两条丝带交叉处采用饱和加法叠加，还原图标中重叠处的高亮通透感
      pixel.r = qadd8(pixel.r, secondRibbon.r);
      pixel.g = qadd8(pixel.g, secondRibbon.g);
      pixel.b = qadd8(pixel.b, secondRibbon.b);

      // 叠加柱底第 rows-1~rows-2 行的青色声波涟漪底座（y 越大越靠下）
      if (y >= rows - 2) {
        uint8_t ringStrength = (y == rows - 1) ? rippleBreath : (rippleBreath >> 2);
        CRGB baseRing = CRGB(0, scale8(220, ringStrength), scale8(255, ringStrength));
        pixel.r = qadd8(pixel.r, baseRing.r);
        pixel.g = qadd8(pixel.g, baseRing.g);
        pixel.b = qadd8(pixel.b, baseRing.b);
      }

      // 应用开机升腾遮罩
      if (heightMask < 255) {
        pixel.nscale8(heightMask);
      }

      SEGMENT.setPixelColorXY(x, y, pixel);
    }
  }
}
static const char _data_FX_MODE_LUMI_AURORA[] PROGMEM = "极光之舞@速度,交织幅度;;2";


// ===================== 光屿 Lumi 系列 2D 灯效（fx 91..100） =====================
// 通用约定：
//   - 尺寸一律由运行时 SEG_W / SEG_H 推导，纵向位置统一用归一化高度 posY：
//     posY = (rows-1-y)*255/(rows-1)，0 = 物理底部，255 = 物理顶部。
//   - 所有纵向尺寸（环高、拖尾、注入带、发射点）都是 posY 百分比，不写死行数。
//   - 周向用 ux = x*256/cols 与 lumiWrapD() 做环绕，接缝不断裂。
//   - 亮度：彩色走全局 bri≤153；白热像素再套 LUMI_MAXV=200。
// ==============================================================================

#define LUMI_MAXV 200

// 圆周最短距离（0..128）
static inline uint8_t lumiWrapD(uint8_t a, uint8_t b) {
  int d = int(a) - int(b);
  if (d < 0) d = -d;
  return (d > 128) ? (uint8_t)(256 - d) : (uint8_t)d;
}

// 多色标渐变（t = 0..255）
static inline uint32_t lumiRamp4(uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3, uint8_t t) {
  if (t < 85)  return color_blend(c0, c1, (uint8_t)(t * 3));
  if (t < 170) return color_blend(c1, c2, (uint8_t)((t - 85) * 3));
  return color_blend(c2, c3, (uint8_t)((t - 170) * 3));
}

static inline uint32_t lumiRamp5(uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4, uint8_t t) {
  if (t < 64)  return color_blend(c0, c1, (uint8_t)(t * 4));
  if (t < 128) return color_blend(c1, c2, (uint8_t)((t - 64) * 4));
  if (t < 192) return color_blend(c2, c3, (uint8_t)((t - 128) * 4));
  return color_blend(c3, c4, (uint8_t)((t - 192) * 4));
}

static inline uint32_t lumiRamp6(uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4, uint32_t c5, uint8_t t) {
  if (t < 51)  return color_blend(c0, c1, (uint8_t)(t * 5));
  if (t < 102) return color_blend(c1, c2, (uint8_t)((t - 51) * 5));
  if (t < 153) return color_blend(c2, c3, (uint8_t)((t - 102) * 5));
  if (t < 204) return color_blend(c3, c4, (uint8_t)((t - 153) * 5));
  return color_blend(c4, c5, (uint8_t)((t - 204) * 5));
}

// 上下端 12 个归一化单位内渐变到 40% 亮度（端部收边，不硬切）
static inline uint8_t lumiGuard(uint8_t posY) {
  if (posY < 12)  return (uint8_t)(40 + (posY * 215) / 12);
  if (posY > 243) return (uint8_t)(40 + ((255 - posY) * 215) / 12);
  return 255;
}

// 归一化高度 -> 行号
static inline uint16_t lumiRow(uint8_t posY, uint16_t rows) {
  return (uint16_t)(rows - 1) - (uint16_t)(((uint32_t)posY * (rows - 1)) / 255);
}

// 1. 林间萤光（自然配色：苔绿 -> 嫩芽 -> 黄绿 + 暖白萤火）
void mode_lumi_forest(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct LumiFirefly { uint8_t px, py, ph, drift; };   // px: 周向角度, py: 基准高度
  const uint8_t maxFl = 12;
  if (!SEGENV.allocateData(sizeof(LumiFirefly) * maxFl)) FX_FALLBACK_STATIC;
  LumiFirefly *ff = reinterpret_cast<LumiFirefly*>(SEGENV.data);

  uint8_t count = 1 + (uint8_t)(((uint16_t)SEGMENT.intensity * (maxFl - 1)) / 255);
  if (count > maxFl) count = maxFl;

  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < maxFl; i++) {
      ff[i].px    = prng.random8();
      ff[i].py    = (uint8_t)(20 + prng.random8(216));                                  // 8%..92% 高度
      ff[i].ph    = prng.random8();
      ff[i].drift = (uint8_t)(prng.random8(2) ? (1 + prng.random8(3)) : (0x80 | (1 + prng.random8(3))));
    }
  }

  const uint32_t t  = strip.now;
  const uint8_t  t8 = (uint8_t)(t >> 6);
  const uint8_t  spd = 1 + (SEGMENT.speed >> 6);                                    // 1..4
  const uint8_t  amp = 4 + (SEGMENT.custom1 >> 4);                                  // 4..19 归一化单位

  // 背景：纵向苔绿 -> 黄绿，叠加圆周慢波
  const uint32_t cMoss = 0x1E5B2E, cLeaf = 0x3FA34D, cSprout = 0x8BD450, cBud = 0xC8E85A;
  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = (uint8_t)(((uint32_t)(rows - 1 - y) * 255) / (rows - 1));
    uint8_t g    = lumiGuard(posY);
    for (uint16_t x = 0; x < cols; x++) {
      uint8_t ux = (uint8_t)((x * 256) / cols);
      int16_t idx = (int16_t)posY + (((int16_t)sin8_t((uint8_t)(ux + t8)) - 128) / 4);
      if (idx < 0) idx = 0; else if (idx > 255) idx = 255;
      CRGB c(lumiRamp4(cMoss, cLeaf, cSprout, cBud, (uint8_t)idx));
      c.nscale8(g);
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }

  // 萤火：周向环绕漂移 + 纵向呼吸
  for (uint8_t i = 0; i < count; i++) {
    int8_t vx = (ff[i].drift & 0x80) ? -(int8_t)(ff[i].drift & 0x7F) : (int8_t)(ff[i].drift & 0x7F);
    ff[i].px += (uint8_t)(vx * (int16_t)spd);
    ff[i].ph += 1 + (SEGMENT.speed >> 5);

    int16_t pyc = (int16_t)ff[i].py + (((int16_t)sin8_t(ff[i].ph) - 128) * (int16_t)amp) / 128;
    if (pyc < 4) pyc = 4; else if (pyc > 251) pyc = 251;

    uint16_t fx = (uint16_t)(((uint32_t)ff[i].px * cols) >> 8) % cols;
    uint16_t fy = lumiRow((uint8_t)pyc, rows);

    uint8_t breath = 40 + scale8(sin8_t((uint8_t)(ff[i].ph * 3 + t8)), 160);
    CRGB core(0xFFE9A8);
    core.nscale8(breath);
    SEGMENT.addPixelColorXY(fx, fy, core);

    CRGB halo(0xFFE9A8);
    halo.nscale8(breath >> 2);
    uint16_t xm = (fx + cols - 1) % cols;
    uint16_t xp = (fx + 1) % cols;
    SEGMENT.addPixelColorXY(xm, fy, halo);
    SEGMENT.addPixelColorXY(xp, fy, halo);
    if (fy > 0)        { SEGMENT.addPixelColorXY(xm, fy - 1, halo); SEGMENT.addPixelColorXY(xp, fy - 1, halo); }
    if (fy + 1 < rows) { SEGMENT.addPixelColorXY(xm, fy + 1, halo); SEGMENT.addPixelColorXY(xp, fy + 1, halo); }
  }
} // mode_lumi_forest()
static const char _data_FX_MODE_LUMI_FOREST[] PROGMEM = "Lumi Forest@Speed,Fireflies,Breath;;!;2;sx=96,ix=128,c1=128";


// 2. 暮色晚霞（23% 高度色带：底红 -> 橙 -> 琥珀 -> 品红 -> 紫 -> 顶青）
void mode_lumi_dusk(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t t  = strip.now;
  const uint8_t  t8 = (uint8_t)(t >> 5);
  const uint8_t  cloud = SEGMENT.intensity;
  // 落日高度：25%..85% 高度区间缓慢升落
  const uint8_t  sunY = (uint8_t)(64 + scale8(sin8_t((uint8_t)(t >> 9)), 153));

  const uint32_t cRed = 0xE23A1E, cOrange = 0xFF7A2E, cAmber = 0xFFC24A;
  const uint32_t cMagenta = 0xE85CC4, cPurple = 0x7B5BE0, cCyan = 0x4FD8E8;

  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = (uint8_t)(((uint32_t)(rows - 1 - y) * 255) / (rows - 1));
    uint8_t g    = lumiGuard(posY);
    // 云层按行取 perlin（每帧 <= rows 次），像素级只做 sin
    uint8_t clRow = perlin8((uint16_t)(y * 24), (uint16_t)(t >> 9));
    for (uint16_t x = 0; x < cols; x++) {
      uint8_t ux = (uint8_t)((x * 256) / cols);
      int16_t idx = (int16_t)posY + (((int16_t)sin8_t((uint8_t)(ux + (uint8_t)(t >> 7))) - 128) / 8);
      idx += (((int16_t)clRow - 128) * (int16_t)cloud) / 1024;
      if (idx < 0) idx = 0; else if (idx > 255) idx = 255;

      CRGB c(lumiRamp6(cRed, cOrange, cAmber, cMagenta, cPurple, cCyan, (uint8_t)idx));
      c.nscale8(scale8(qadd8(200, (uint8_t)(clRow >> 2)), g));

      // 正面（角度 128）落日高斯光斑
      uint8_t  d  = lumiWrapD(ux, 128);
      int16_t  dy = (int16_t)posY - (int16_t)sunY;
      uint32_t dd = (uint32_t)d * d + (uint32_t)(dy * dy);
      if (dd < 2200) {
        uint8_t glow = (uint8_t)(255 - (dd * 255) / 2200);
        glow = scale8(glow, (uint8_t)(60 + (SEGMENT.custom1 >> 1)));
        CRGB s(0xFFE7C0);
        s.nscale8(glow);
        c.r = qadd8(c.r, s.r);
        c.g = qadd8(c.g, s.g);
        c.b = qadd8(c.b, s.b);
      }
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }
} // mode_lumi_dusk()
static const char _data_FX_MODE_LUMI_DUSK[] PROGMEM = "Lumi Dusk@Speed,Clouds,Sun level;;!;2;sx=60,ix=120,c1=128";


// 3. 极地冰川（21% 高度底品红 -> 顶极光绿 + 纵向帘幕 + 星点）
void mode_lumi_polar(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct LumiStar { uint8_t x, y, ph; };
  const uint8_t maxStars = 8;
  if (!SEGENV.allocateData(sizeof(LumiStar) * maxStars)) FX_FALLBACK_STATIC;
  LumiStar *st = reinterpret_cast<LumiStar*>(SEGENV.data);

  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < maxStars; i++) {
      st[i].x  = prng.random8();
      st[i].y  = (uint8_t)(40 + prng.random8(191));   // 星点高度：16%..90%
      st[i].ph = prng.random8();
    }
  }

  const uint32_t t  = strip.now;
  const uint8_t  t8 = (uint8_t)(t >> 6);
  // 帘宽为圆周百分比
  const uint8_t  widthA = (uint8_t)(24 + (SEGMENT.intensity >> 2));
  const uint8_t  widthB = (widthA > 8) ? (uint8_t)(widthA - 8) : widthA;

  const uint32_t cMag = 0xE855B8, cPur = 0x9B5BE8, cBlue = 0x5B7CF0;
  const uint32_t cCyan = 0x3FD0F0, cGreen = 0x2FE38A;

  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = (uint8_t)(((uint32_t)(rows - 1 - y) * 255) / (rows - 1));
    uint8_t g    = lumiGuard(posY);
    uint8_t centerA = sin8_t((uint8_t)((posY * 3) / 2 + (uint8_t)(t >> 6)));
    uint8_t centerB = sin8_t((uint8_t)(posY + (uint8_t)(t >> 5) + 85));
    uint8_t tear    = perlin8((uint16_t)(posY * 3), (uint16_t)(t >> 8));   // 每行一次

    for (uint16_t x = 0; x < cols; x++) {
      uint8_t ux = (uint8_t)((x * 256) / cols);
      CRGB c(lumiRamp5(cMag, cPur, cBlue, cCyan, cGreen, posY));

      uint8_t dA = lumiWrapD(ux, centerA);
      uint8_t dB = lumiWrapD(ux, centerB);
      uint8_t gA = (dA < widthA) ? (uint8_t)(255 - (dA * 255) / widthA) : 0;
      uint8_t gB = (dB < widthB) ? (uint8_t)(255 - (dB * 255) / widthB) : 0;
      if (gA) gA = scale8(gA, (uint8_t)(150 + (tear >> 2)));
      if (gB) gB = scale8(gB, (uint8_t)(150 + (tear >> 2)));
      uint8_t curtain = (gA > gB) ? gA : gB;

      if (curtain) {
        CRGB cc(0x9FFFE0);
        cc.nscale8(scale8(curtain, 150));
        c.r = qadd8(c.r, cc.r);
        c.g = qadd8(c.g, cc.g);
        c.b = qadd8(c.b, cc.b);
      }
      c.nscale8(g);
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }

  // 星点
  uint8_t starCount = 1 + (SEGMENT.custom1 >> 5);   // 1..8
  if (starCount > maxStars) starCount = maxStars;
  for (uint8_t i = 0; i < starCount; i++) {
    uint8_t tw = sin8_t((uint8_t)(st[i].ph + t8 * 2));
    uint8_t br = (uint8_t)(40 + scale8(tw, 150));
    CRGB c(0xE8F6FF);
    c.nscale8(scale8(br, LUMI_MAXV));
    uint16_t fx = (uint16_t)(((uint32_t)st[i].x * cols) >> 8) % cols;
    uint16_t fy = lumiRow(st[i].y, rows);
    SEGMENT.addPixelColorXY(fx, fy, c);
  }
} // mode_lumi_polar()
static const char _data_FX_MODE_LUMI_POLAR[] PROGMEM = "Lumi Polar@Speed,Curtain width,Stars;;!;2;sx=80,ix=110,c1=160";


// 4. 壁炉火焰：2D 热场 + 火舌驱动
void mode_lumi_hearth(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  if ((uint32_t)cols * rows > 1024) FX_FALLBACK_STATIC;   // 热场上限 1024 B
  if (!SEGENV.allocateData((size_t)cols * rows)) FX_FALLBACK_STATIC;
  uint8_t *heat = SEGENV.data;

  const uint32_t t  = strip.now;
  const uint8_t  t8 = (uint8_t)(t >> 4);

  // 冷却 + 上移（每 shiftDiv 帧上移一次，速度越快越频繁）
  const uint8_t cool     = 1 + (SEGMENT.speed >> 6);
  const uint8_t shiftDiv = 1 + (uint8_t)((255 - SEGMENT.speed) / 32);
  const uint32_t n = (uint32_t)cols * rows;
  for (uint32_t i = 0; i < n; i++) heat[i] = (heat[i] > cool) ? (uint8_t)(heat[i] - cool) : 0;

  if ((SEGENV.call % shiftDiv) == 0) {
    for (uint16_t y = 0; y + 1 < rows; y++) {      // y=0 是顶部，热从下方 y+1 升上来
      uint8_t *dst = heat + (uint32_t)y * cols;
      uint8_t *src = heat + (uint32_t)(y + 1) * cols;
      for (uint16_t x = 0; x < cols; x++) dst[x] = (uint8_t)((src[x] * 3 + dst[x]) >> 2);
    }
  }

  // 底部注入（约 6% 高度）
  uint16_t injRows = 1 + (rows * 6) / 100;
  for (uint16_t j = 0; j < injRows; j++) {
    uint8_t *dst = heat + (uint32_t)(rows - 1 - j) * cols;
    for (uint16_t x = 0; x < cols; x++) {
      uint8_t noise = perlin8((uint16_t)(x * 40), (uint16_t)(t8 + j * 17));
      uint8_t v = (uint8_t)(150 + scale8(noise, 105));
      dst[x] = (v > dst[x]) ? v : dst[x];
    }
  }

  // 着色：黑 -> 橙红 -> 亮橙 -> 白热，火舌行波只抬升高热区
  const uint32_t cBlack = 0x000000, cDeep = 0x8A1400, cRed = 0xFF5A1E;
  const uint32_t cOrange = 0xFFB43C, cWhiteHot = 0xFFF3D0;
  for (uint16_t y = 0; y < rows; y++) {
    for (uint16_t x = 0; x < cols; x++) {
      int16_t h = heat[(uint32_t)y * cols + x];
      uint8_t tongue = sin8_t((uint8_t)((uint16_t)y * 8 + (t8 >> 1) + x * 37));
      if (h > 100) h += (((int16_t)tongue - 128) * (int16_t)SEGMENT.intensity) / 512;
      if (h < 20) h = 20; else if (h > 255) h = 255;

      CRGB c(lumiRamp5(cBlack, cDeep, cRed, cOrange, cWhiteHot, (uint8_t)h));
      if (h > 200) c.nscale8(LUMI_MAXV);     // 白热像素封顶
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }
} // mode_lumi_hearth()
static const char _data_FX_MODE_LUMI_HEARTH[] PROGMEM = "Lumi Hearth@Speed,Tongue,Flicker;;!;2;sx=100,ix=140,c1=90";


// 5. 熔岩灯：少量大色团缓慢融合 + 上升气泡
void mode_lumi_lava(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct LumiBlob  { uint8_t cx, cy; };
  struct LumiBubble{ uint8_t x, y; };
  const uint8_t maxBlobs = 8, maxBubbles = 6;
  if (!SEGENV.allocateData(sizeof(LumiBlob) * maxBlobs + sizeof(LumiBubble) * maxBubbles)) FX_FALLBACK_STATIC;
  LumiBlob   *blob = reinterpret_cast<LumiBlob*>(SEGENV.data);
  LumiBubble *bub  = reinterpret_cast<LumiBubble*>(SEGENV.data + sizeof(LumiBlob) * maxBlobs);

  uint8_t nBlob = 4 + (SEGMENT.speed >> 6);         // 4..7
  if (nBlob > maxBlobs) nBlob = maxBlobs;

  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < maxBubbles; i++) {
      bub[i].x = prng.random8();
      bub[i].y = prng.random8();
    }
  }

  const uint32_t t  = strip.now;
  const uint8_t  radius = (uint8_t)(55 + (SEGMENT.intensity >> 3));   // 归一化半径 55..86
  const uint32_t r2 = (uint32_t)radius * radius;
  const uint16_t inv = (uint16_t)(65535UL / r2);

  // 团块中心：极慢 perlin 漂移（每帧 <= maxBlobs 次）
  uint8_t cxA[8], cyA[8];
  for (uint8_t i = 0; i < maxBlobs; i++) {
    cxA[i] = perlin8((uint16_t)((t >> 9) + i * 41), 0);
    cyA[i] = (uint8_t)(64 + (perlin8((uint16_t)((t >> 10) + i * 67), 128) >> 1));  // 25%..75% 高度
  }

  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = (uint8_t)(((uint32_t)(rows - 1 - y) * 255) / (rows - 1));
    for (uint16_t x = 0; x < cols; x++) {
      uint8_t ux = (uint8_t)((x * 256) / cols);
      uint16_t sum = 0;
      for (uint8_t b = 0; b < nBlob; b++) {
        uint8_t dx = lumiWrapD(ux, cxA[b]);
        int16_t dy = (int16_t)posY - (int16_t)cyA[b];
        uint32_t d2 = (uint32_t)dx * dx + (uint32_t)(dy * dy);
        if (d2 < r2) {
          uint16_t q = (uint16_t)((((r2 - d2) * inv) >> 8));
          sum += q;
          if (sum > 255) { sum = 255; break; }
        }
      }
      uint32_t col;
      if (sum < 12) col = 0x050103;
      else          col = lumiRamp4(0x1A0004, 0xB3001B, 0xFF6B1A, 0xE0457B, (uint8_t)(sum > 128 ? 255 : sum * 2));
      CRGB c(col);
      if (sum >= 12) c.nscale8(200);
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }

  // 气泡上升
  for (uint8_t i = 0; i < maxBubbles; i++) {
    if (bub[i].y < 6) {
      bub[i].y = (uint8_t)(230 + prng.random8(25));
      bub[i].x = prng.random8();
    } else {
      bub[i].y -= (uint8_t)(1 + (SEGMENT.custom1 >> 6));
    }
    uint16_t fx = (uint16_t)(((uint32_t)bub[i].x * cols) >> 8) % cols;
    uint16_t fy = lumiRow(bub[i].y, rows);
    CRGB c(0xFFB070);
    c.nscale8(120);
    SEGMENT.addPixelColorXY(fx, fy, c);
  }
} // mode_lumi_lava()
static const char _data_FX_MODE_LUMI_LAVA[] PROGMEM = "Lumi Lava@Speed,Blob size,Rise;;!;2;sx=128,ix=120,c1=90";


// 6. 深海波光：三重干涉的焦散网纹
void mode_lumi_caustics(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;

  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t t  = strip.now;
  const uint8_t  t1 = (uint8_t)(t >> 6), t2 = (uint8_t)(t >> 5), t3 = (uint8_t)(t >> 4);
  const uint8_t  k  = 1 + (SEGMENT.intensity * 3) / 255;        // 网眼密度 1..4
  const uint8_t  sharp = (uint8_t)(128 + (SEGMENT.custom1 >> 1));

  const uint32_t cDeep = 0x012A33, cTeal = 0x0E6B7A, cBright = 0x7FF2FF, cWhite = 0xDFFFFF;

  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = (uint8_t)(((uint32_t)(rows - 1 - y) * 255) / (rows - 1));
    uint8_t g    = lumiGuard(posY);
    for (uint16_t x = 0; x < cols; x++) {
      uint8_t ux = (uint8_t)((x * 256) / cols);
      uint16_t w = (uint16_t)sin8_t((uint8_t)(ux * k + t1))
                 + (uint16_t)sin8_t((uint8_t)((posY * 5) / 2 - t2))
                 + (uint16_t)sin8_t((uint8_t)((ux + posY) * 2 + t3));
      int16_t dev = (int16_t)w - 384;
      if (dev < 0) dev = -dev;
      uint16_t cut = (uint16_t)((dev * 2) / 3);
      if (cut > 255) cut = 255;
      uint8_t ridge = (uint8_t)(255 - cut);
      ridge = scale8(ridge, ridge);
      ridge = scale8(ridge, sharp);

      CRGB c(lumiRamp4(cDeep, cTeal, cBright, cWhite, ridge));
      c.nscale8(g);
      SEGMENT.setPixelColorXY(x, y, c);
    }
  }
} // mode_lumi_caustics()
static const char _data_FX_MODE_LUMI_CAUSTICS[] PROGMEM = "Lumi Caustics@Speed,Grid,Sharpness;;!;2;sx=70,ix=100,c1=150";


// 舞台灯：低/中/高三个频段各自对应一种爆闪颜色（col[0..2]），c1 的 bit0..2 选择启用哪些频段。
// 每个频段使用自身近期峰值做相对归一化，安静段的重拍同样能触发，不会因为 AGC 抹平而变成常亮灯。
void mode_stagelight(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  struct StageData {
    uint8_t pulse[3];   // 每频段爆闪包络，0 = 熄灭
    uint8_t ref[3];     // 每频段自适应峰值参考
    uint8_t prev[3];    // 上一帧原始能量，用于上升沿检测
    uint8_t curBand;    // 当前显示的频段，0xFF = 无（全黑）
  };
  if (!SEGENV.allocateData(sizeof(StageData))) FX_FALLBACK_STATIC;
  StageData *d = (StageData*)SEGENV.data;
  if (SEGENV.call == 0) {
    for (uint8_t b = 0; b < 3; b++) { d->pulse[b] = 0; d->ref[b] = 0; d->prev[b] = 0; }
    d->curBand = 0xFF;
  }

  // 至少关联一个频段，掩码为 0 时回落到默认的低频
  const uint8_t mask = (SEGMENT.custom1 & 0x07) ? (SEGMENT.custom1 & 0x07) : 0x01;

  SEGMENT.fill(BLACK);

  uint8_t raw[3] = {0, 0, 0};
  uint8_t peak = 0;
  bool haveAudio = false;
  um_data_t *um_data = getAudioData();
  if (um_data) {
    uint8_t *fft = (uint8_t*)um_data->u_data[2];
    if (fft) {
      raw[0] = fft[0]; for (uint8_t i = 1; i < 3; i++)  if (fft[i] > raw[0]) raw[0] = fft[i];
      raw[1] = fft[3]; for (uint8_t i = 4; i < 8; i++)  if (fft[i] > raw[1]) raw[1] = fft[i];
      raw[2] = fft[8]; for (uint8_t i = 9; i < 16; i++) if (fft[i] > raw[2]) raw[2] = fft[i];
      haveAudio = true;
    }
    if (um_data->u_data[3]) peak = *(uint8_t*)um_data->u_data[3];
    // AGC 前原始响度：只用来判断"是否真的在放声音"，避免静音时被噪声放大后误闪
    if (um_data->u_size > 8 && um_data->u_data[8] && *(uint8_t*)um_data->u_data[8] < 3) haveAudio = false;
  }

  // 自适应参考：每个频段独立跟踪近期峰值，上行立即跟随、下行缓慢回落；
  // 归一化能量只反映当前这一下相对本段素材有多响，与手机音量、链路 AGC 无关。
  uint8_t norm[3] = {0, 0, 0};
  uint8_t strongest = 0, strongestNorm = 0;
  for (uint8_t b = 0; b < 3; b++) {
    if (raw[b] > d->ref[b]) d->ref[b] = raw[b];
    else if (d->ref[b] > 32) d->ref[b] = (uint8_t)(d->ref[b] - ((d->ref[b] >> 6) + 1));
    if (d->ref[b] < 96) d->ref[b] = 96;   // 噪声底，避免极小声音被放大成爆闪
    uint16_t n = ((uint16_t)raw[b] * 255) / d->ref[b];
    norm[b] = (uint8_t)(n > 255 ? 255 : n);
    // 节拍只认已关联频段里的最强者，避免最强的那个频段没被选中时整拍不闪
    if ((mask & (1 << b)) && norm[b] > strongestNorm) { strongestNorm = norm[b]; strongest = b; }
  }

  // 触发：上升沿（能量比上一帧高出一截）或统一层节拍；
  // 节拍只认已关联频段里归一化最强的那个，避免无关频段抢走节拍。
  static const uint8_t kTierBri[4] = {110, 160, 210, 255};
  uint8_t hits = 0;
  for (uint8_t b = 0; b < 3; b++) {
    if (haveAudio && (mask & (1 << b))) {
      bool rising = (raw[b] > d->prev[b] + 6) && (norm[b] > 120);
      bool beat   = (peak != 0) && (b == strongest) && (norm[b] > 100);
      if (rising || beat) {
        hits |= (1 << b);
        uint8_t tier = norm[b] > 230 ? 3 : (norm[b] > 185 ? 2 : (norm[b] > 150 ? 1 : 0));
        if (kTierBri[tier] > d->pulse[b]) d->pulse[b] = kTierBri[tier];
      }
    }
    d->prev[b] = raw[b];
    // 快攻慢释：每帧衰减约 25%，肉眼可见拖尾但不会残留常亮底色
    d->pulse[b] = scale8(d->pulse[b], 190);
    if (d->pulse[b] < 6) d->pulse[b] = 0;
  }

  // 同一瞬间多个频段触发时只显示一个颜色，优先级：低频 > 中频 > 高频；不做混色
  if (hits) {
    d->curBand = (hits & 0x01) ? 0 : ((hits & 0x02) ? 1 : 2);
  }
  if (d->curBand > 2 || !(mask & (1 << d->curBand))) {
    d->curBand = 0xFF;
    return;   // 无触发时保持全黑
  }
  if (d->pulse[d->curBand] == 0) {
    d->curBand = 0xFF;
    return;   // 爆闪拖尾结束，回到全黑
  }

  uint32_t col = SEGCOLOR(d->curBand) & 0xFFFFFF;
  if (col == 0) col = 0xFFFFFF;   // 未设置颜色时默认白色
  CRGB fc(col);
  fc.nscale8(d->pulse[d->curBand]);
  SEGMENT.fill(((uint32_t)fc.r << 16) | ((uint32_t)fc.g << 8) | fc.b);  // Segment::fill 仅接受 uint32_t
}
static const char _data_FX_MODE_STAGELIGHT[] PROGMEM = "Stage Light@,,,;;!;2f;sx=128,ix=192,c1=1";
void mode_tribreath(void) {
  // 三频呼吸：低频/中频/高频各占灯柱高度的三分之一（自下而上堆叠）。
  // 每个频段内点亮的行数与该频段响度正相关，静音时该段熄灭，形成三段音柱。
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  // 每频段：波峰/波谷跟踪 + 快攻慢释包络
  struct TriEnv { float env[3]; float lo[3]; float hi[3]; uint32_t lastMs; };
  if (!SEGENV.allocateData(sizeof(TriEnv))) FX_FALLBACK_STATIC;
  TriEnv *d = (TriEnv*)SEGENV.data;
  SEGMENT.fill(BLACK);
  um_data_t *um_data = getAudioData();
  if (!um_data) return;
  uint8_t *fft = (uint8_t*)um_data->u_data[2]; if (!fft) return;

  // 频段划分与其它音律灯效一致：低频 bin 0..2、中频 3..7、高频 8..15，各取最大值。
  // fftResult 已由音频层统一做 AGC + 快攻慢释平滑。
  uint8_t energy[3];
  energy[0] = fft[0]; for (int i=1;i<3;i++)  if (fft[i]>energy[0]) energy[0]=fft[i];
  energy[1] = fft[3]; for (int i=4;i<8;i++)  if (fft[i]>energy[1]) energy[1]=fft[i];
  energy[2] = fft[8]; for (int i=9;i<16;i++) if (fft[i]>energy[2]) energy[2]=fft[i];

  // 帧间隔归一化，避免不同帧率下包络速度不一致
  uint32_t now = strip.now;
  if (SEGENV.call == 0) {
    d->lastMs = now ? now : 1;
    for (uint8_t b=0;b<3;b++) {
      float raw = (float)energy[b] / 255.0f;
      d->env[b] = 0.0f;
      d->lo[b] = d->hi[b] = raw;   // 从当前值起跟踪，避免首帧误闪满格
    }
  }
  float dt = (float)(now - d->lastMs) * 0.001f;
  d->lastMs = now;
  if (dt < 0.0f) dt = 0.0f;
  if (dt > 0.1f) dt = 0.1f;

  // 与绝对音量解耦：每段用自身波峰/波谷动态范围做归一化，
  // 波峰时行数上冲、波谷时回落熄灭，持续恒定的声音不常亮。
  const float kLoRiseTau = 0.80f;   // 波谷基线：缓慢抬升
  const float kHiFallTau = 2.50f;   // 波峰参考：缓慢回落
  const float kMinRange  = 0.06f;   // 动态范围过小视为稳态，不点亮
  const float kAttackTau = 0.020f;  // 20ms：波峰立即跟上
  const float kReleaseTau= 0.180f;  // 180ms：波谷后快速回落
  for (uint8_t b=0;b<3;b++) {
    float raw = (float)energy[b] / 255.0f;
    if (raw < d->lo[b]) d->lo[b] = raw;                                    // 立即跟随更低的谷
    else d->lo[b] += (raw - d->lo[b]) * (1.0f - expf(-dt / kLoRiseTau));
    if (raw > d->hi[b]) d->hi[b] = raw;                                    // 立即跟随更高的峰
    else d->hi[b] -= (d->hi[b] - raw) * (1.0f - expf(-dt / kHiFallTau));

    float range = d->hi[b] - d->lo[b];
    float target = (range > kMinRange) ? (raw - d->lo[b]) / range : 0.0f;  // 位于峰谷之间的相对位置
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;

    float tau = (target > d->env[b]) ? kAttackTau : kReleaseTau;
    d->env[b] += (target - d->env[b]) * (1.0f - expf(-dt / tau));
    if (d->env[b] < 0.0f) d->env[b] = 0.0f;
    if (d->env[b] > 1.0f) d->env[b] = 1.0f;
  }

  // 颜色取自段色卡 col[0..2]（低/中/高），未设置时回落为暖橙/薄荷/亮蓝。
  static const uint32_t kDefaultCol[3] = {0xFF7020, 0x30FF90, 0x5080FF};
  CRGB bandCol[3];
  for (uint8_t b=0;b<3;b++) {
    uint32_t c = SEGCOLOR(b) & 0xFFFFFF;
    bandCol[b] = CRGB(c ? c : kDefaultCol[b]);
  }

  const uint16_t bandRows = (rows + 2) / 3;   // 每段行数（向上取整），三段覆盖整根灯柱
  for (uint8_t b=0;b<3;b++) {
    uint16_t start = (uint16_t)b * bandRows;  // 该段底部距灯柱底部的行数
    if (start >= rows) break;
    uint16_t height = rows - start; if (height > bandRows) height = bandRows;
    // 行数 ∝ 包络值，四舍五入让慢释阶段逐行回落
    uint16_t lit = (uint16_t)((float)height * d->env[b] + 0.5f);
    if (lit > height) lit = height;
    for (uint16_t k=0;k<lit;k++) {
      uint16_t y = rows - 1 - (start + k);    // y=0 为物理顶部，自下而上点亮
      for (uint16_t x=0;x<cols;x++) SEGMENT.setPixelColorXY(x, y, bandCol[b]);
    }
  }
}
static const char _data_FX_MODE_TRIBREATH[] PROGMEM = "Tri-band Breath@速度,强度;;!;;";
void mode_audiospiral(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  // 音频螺旋：两条主链之间夹一条 6 列宽的音频响应填充带，整体按固定转速螺旋上升
  struct SpiralData {
    float scroll;      // 螺旋滚动（圈，0~1）
    float blink[6];    // 6 个子列闪烁相位（rad）
    float flash;       // 节拍闪光 0~1
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(SpiralData))) FX_FALLBACK_STATIC;
  SpiralData *d = (SpiralData*)SEGENV.data;
  if (d->lastMs == 0){
    d->scroll = 0.0f; d->flash = 0.0f;
    for (int i=0;i<6;i++){
      d->blink[i] = (float)i * 1.05f;
    }
    d->lastMs = strip.now ? strip.now : 1;
  }
  const float fTWO_PI = 6.2831853f;

  // 主链配色：默认暖橙 + 亮蓝；用户改了段色卡（非纯白）则跟随用户
  CRGB strandA(245, 110, 15), strandB(20, 145, 255);
  uint32_t userA = SEGCOLOR(0), userB = SEGCOLOR(1);
  if (userA && userA != 0xFFFFFF) strandA = CRGB(userA);
  if (userB && userB != 0xFFFFFF) strandB = CRGB(userB);

  // 音频特征：6 个子列分别取 fft[0,2,4,6,8,10]（低频→高频），节拍取 samplePeak
  uint8_t fftv[6] = {0,0,0,0,0,0};
  float volRaw = 0.0f;
  uint8_t peakHit = 0;
  if (um_data_t *um_data = getAudioData()){
    if (um_data->u_data[0]) volRaw = (*(float*)um_data->u_data[0]) / 255.0f;
    uint8_t *fft = (uint8_t*)um_data->u_data[2];
    if (fft){
      for (int i=0;i<6;i++){
        int fi = i * 2; if (fi > 15) fi = 15;
        fftv[i] = fft[fi];
      }
    }
    if (um_data->u_data[3]) peakHit = *(uint8_t*)um_data->u_data[3];
  }
  if (volRaw < 0.0f) volRaw = 0.0f; else if (volRaw > 1.0f) volRaw = 1.0f;
  uint32_t now = strip.now;
  float dt = (float)(now - d->lastMs) * 0.001f;
  d->lastMs = now;
  if (dt > 0.05f) dt = 0.05f; if (dt < 0.0f) dt = 0.0f;

  // 转速由速度滑杆决定（与音频无关）：默认 128 约 5 秒一圈
  const float rotSpeed = 0.06f + (float)SEGMENT.speed / 255.0f * 0.26f;
  d->scroll += rotSpeed * dt;
  if (d->scroll >= 1.0f) d->scroll -= 1.0f;

  // 填充带亮度增益由强度滑杆决定：默认 128 约等于原观感
  const float fillGain = 0.40f + (float)SEGMENT.intensity / 255.0f * 1.20f;

  // 节拍闪光
  if (peakHit) d->flash = 1.0f; else d->flash *= expf(-7.0f * dt);

  // 每个子列：闪烁相位（能量越高闪得越快，0.5~5.5Hz；能量由统一层平滑）
  for (int i=0;i<6;i++){
    float e = (float)fftv[i] / 255.0f;
    d->blink[i] += (0.5f + e * 5.0f) * fTWO_PI * dt;
    if (d->blink[i] >= fTWO_PI) d->blink[i] -= fTWO_PI;
  }

  const float pitch = 1.15f;                  // 底到顶的螺旋圈数（固定）
  float bandW = 6.0f / (float)cols;           // 两主链之间的圆周宽度：6 列
  if (bandW > 0.90f) bandW = 0.90f;
  float halfW = 0.70f / (float)cols;          // 主链半宽约 1.4 列，避免断线
  if (halfW > bandW * 0.22f) halfW = bandW * 0.22f;
  float chainBoost = 0.86f + 0.14f * volRaw;  // 主链随总音量轻微提亮

  for (uint16_t y=0;y<rows;y++){
    float ny = (rows > 1) ? ((float)y / (float)(rows-1)) : 0.0f;  // 0=底部, 1=顶部
    uint16_t sy = rows - 1 - y;                                   // 本项目矩阵 y=0 在物理顶部，写入时翻转
    float azA = ny * pitch - d->scroll;                           // A 链方位（圈），固定螺旋上升
    azA -= (float)(int)azA;
    if (azA < 0.0f) azA += 1.0f;
    for (uint16_t x=0;x<cols;x++){
      float px = (float)x / (float)cols;
      float dxx = px - azA;                     // 相对 A 链的方位差（圈，0~1）
      if (dxx < 0.0f) dxx += 1.0f;
      if (dxx >= 1.0f) dxx -= 1.0f;
      CRGB fc(2, 3, 6);                         // 近黑底色
      // 填充带：A → B 之间顺时针 6 列，按位置分 6 个子列，各自由对应频段驱动
      if (dxx > 0.0f && dxx < bandW){
        float t = dxx / bandW;
        int bi = (int)(t * 6.0f); if (bi > 5) bi = 5; if (bi < 0) bi = 0;
        float e = (float)fftv[bi] / 255.0f;
        float osc = 0.5f + 0.5f * sin_approx(d->blink[bi]);
        float v = (0.10f + 0.90f * e) * (0.40f + 0.60f * osc) * fillGain;
        v *= 1.0f + 0.35f * d->flash; if (v > 1.0f) v = 1.0f;
        int hue = 132 + bi * 18 + (int)(e * 24.0f) + (int)(d->flash * 18.0f);
        if (hue > 255) hue -= 256; if (hue < 0) hue += 256;
        int sat = 240 - (int)(e * 45.0f);
        if (sat < 180) sat = 180; else if (sat > 255) sat = 255;
        fc = CHSV((uint8_t)hue, (uint8_t)sat, (uint8_t)(v * 255.0f));
      }
      // 主链 A（默认暖橙）：覆盖在填充带之上
      float dA = fabsf(dxx); if (dA > 0.5f) dA = 1.0f - dA;
      if (dA < halfW){
        float r = dA / halfW;
        uint8_t amt = (uint8_t)((1.0f - r * r) * chainBoost * 255.0f), inv = 255U - amt;
        fc.r = (uint8_t)((fc.r * inv + strandA.r * amt) / 255U);
        fc.g = (uint8_t)((fc.g * inv + strandA.g * amt) / 255U);
        fc.b = (uint8_t)((fc.b * inv + strandA.b * amt) / 255U);
      }
      // 主链 B（默认亮蓝）
      float dB = fabsf(dxx - bandW); if (dB > 0.5f) dB = 1.0f - dB;
      if (dB < halfW){
        float r = dB / halfW;
        uint8_t amt = (uint8_t)((1.0f - r * r) * chainBoost * 255.0f), inv = 255U - amt;
        fc.r = (uint8_t)((fc.r * inv + strandB.r * amt) / 255U);
        fc.g = (uint8_t)((fc.g * inv + strandB.g * amt) / 255U);
        fc.b = (uint8_t)((fc.b * inv + strandB.b * amt) / 255U);
      }
      SEGMENT.setPixelColorXY(x, sy, fc);
    }
  }
}
static const char _data_FX_MODE_AUDIOSPIRAL[] PROGMEM = "Audio Spiral@速度,强度;;!;;";
// 声波脉冲：每检测到一个频段波峰，就从灯柱中心向上下两侧各发出一条声波。
// custom1 bit0..2 选择关联频段（低/中/高），col[0..2] 为各频段颜色，默认蓝 + 青、只关联低频。
// 波峰判定用各频段自身的自适应参考做相对归一化，安静段的重拍同样会触发。
void mode_sonicpulse(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  struct Wave { uint8_t pos; int8_t dir; uint8_t life; uint8_t band; };
  struct SonicData {
    Wave wave[8];        // 同时最多 4 个波峰 x 上下两侧
    uint8_t ref[3];      // 每频段自适应峰值参考
    uint8_t prev[3];     // 上一帧原始能量，用于上升沿检测
    uint8_t energy[3];   // 归一化能量，驱动中心余晖
    uint32_t coolMs[3];  // 每频段触发冷却，避免一次鼓点连发多条
  };
  if (!SEGENV.allocateData(sizeof(SonicData))) FX_FALLBACK_STATIC;
  SonicData *d = (SonicData*)SEGENV.data;
  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < 8; i++) d->wave[i].life = 0;
    for (uint8_t b = 0; b < 3; b++) {
      d->ref[b] = 96; d->prev[b] = 0; d->energy[b] = 0; d->coolMs[b] = 0;
    }
  }

  // 至少关联一个频段，掩码为 0 时回落到默认的低频
  const uint8_t mask = (SEGMENT.custom1 & 0x07) ? (SEGMENT.custom1 & 0x07) : 0x01;
  static const uint32_t kDefaultCol[3] = {0x2060FF, 0x00E5FF, 0x66FFFF};   // 蓝 / 青 / 青白
  auto bandColor = [](uint8_t b) -> uint32_t {
    uint32_t c = SEGCOLOR(b) & 0xFFFFFF;
    return (c == 0 || c == 0xFFFFFF) ? kDefaultCol[b] : c;
  };

  SEGMENT.fill(BLACK);

  // 频段划分与其它音律灯效一致：低频 bin 0..2、中频 3..7、高频 8..15，各取最大值。
  uint8_t raw[3] = {0, 0, 0};
  bool haveAudio = false;
  if (um_data_t *um_data = getAudioData()) {
    uint8_t *fft = (uint8_t*)um_data->u_data[2];
    if (fft) {
      raw[0] = fft[0]; for (uint8_t i = 1; i < 3; i++)  if (fft[i] > raw[0]) raw[0] = fft[i];
      raw[1] = fft[3]; for (uint8_t i = 4; i < 8; i++)  if (fft[i] > raw[1]) raw[1] = fft[i];
      raw[2] = fft[8]; for (uint8_t i = 9; i < 16; i++) if (fft[i] > raw[2]) raw[2] = fft[i];
      haveAudio = true;
    }
    // AGC 前原始响度：静音时不要把噪声放大成假波峰
    if (um_data->u_size > 8 && um_data->u_data[8] && *(uint8_t*)um_data->u_data[8] < 3) haveAudio = false;
  }

  const uint32_t now = strip.now;
  for (uint8_t b = 0; b < 3; b++) {
    // 自适应参考：上行立即跟随、下行缓慢回落，归一化能量与手机音量、链路 AGC 无关
    if (raw[b] > d->ref[b]) d->ref[b] = raw[b];
    else if (d->ref[b] > 40) d->ref[b] = (uint8_t)(d->ref[b] - ((d->ref[b] >> 6) + 1));
    if (d->ref[b] < 96) d->ref[b] = 96;
    uint16_t n = ((uint16_t)raw[b] * 255) / d->ref[b];
    uint8_t norm = n > 255 ? 255 : (uint8_t)n;
    d->energy[b] = norm;

    bool peakHit = haveAudio && (mask & (1 << b))
                && raw[b] > d->prev[b] + 6 && norm > 110
                && (uint32_t)(now - d->coolMs[b]) > 120;
    if (peakHit) {
      d->coolMs[b] = now;
      // 一次波峰向上下两侧各发一条，颜色取触发频段的颜色
      uint8_t spawned = 0;
      for (uint8_t i = 0; i < 8 && spawned < 2; i++) {
        if (d->wave[i].life) continue;
        d->wave[i].pos  = 128;
        d->wave[i].dir  = spawned ? -1 : +1;
        d->wave[i].life = 255;
        d->wave[i].band = b;
        spawned++;
      }
    }
    d->prev[b] = raw[b];
  }

  // 中心余晖：标出即将发波的起点，亮度跟随已关联频段里最强的那个
  uint8_t maxE = 0, dom = 0;
  for (uint8_t b = 0; b < 3; b++) {
    if ((mask & (1 << b)) && d->energy[b] > maxE) { maxE = d->energy[b]; dom = b; }
  }
  uint16_t cy = lumiRow(128, rows);
  CRGB core(bandColor(dom));
  core.nscale8((uint8_t)(8 + (maxE >> 3)));
  for (uint16_t x = 0; x < cols; x++) SEGMENT.setPixelColorXY(x, cy, core);

  // 双环推进：越接近灯柱两端越暗，形成向外扩散的拖尾
  uint8_t step = 3 + (SEGMENT.speed >> 5);   // 3..10，约 12~40 帧走完半根灯柱
  for (uint8_t i = 0; i < 8; i++) {
    Wave &w = d->wave[i];
    if (!w.life) continue;
    int16_t np = (int16_t)w.pos + w.dir * (int16_t)step;
    w.life = scale8(w.life, 232);
    if (np < 4 || np > 251 || w.life < 16) { w.life = 0; continue; }
    w.pos = (uint8_t)np;
    uint16_t y = lumiRow(w.pos, rows);
    CRGB fc(bandColor(w.band));
    fc.nscale8(w.life);
    for (uint16_t x = 0; x < cols; x++) SEGMENT.addPixelColorXY(x, y, fc);
  }
}
static const char _data_FX_MODE_SONICPULSE[] PROGMEM = "Sonic Pulse@,,,;;!;2f;sx=32,c1=1";
static CRGB sampleLavaColor(float energy) {
  struct LS { float p; uint32_t c; };
  static const LS LAVA[5] = {
    { 0.00f, 0x12041C }, // 深邃暗紫底色
    { 0.35f, 0x8C0F37 }, // 熔岩外晕：酒红
    { 0.68f, 0xFF4B14 }, // 熔岩主体：珊瑚橙
    { 0.90f, 0xFFC32D }, // 高能内核：琥珀金
    { 1.00f, 0xFFFADC }  // 重低音爆点：暖白高光
  };
  if (energy < 0.0f) energy = 0.0f;
  if (energy > 1.0f) energy = 1.0f;
  for (uint8_t i = 0; i < 4; i++) {
    if (energy >= LAVA[i].p && energy <= LAVA[i+1].p) {
      float span = LAVA[i+1].p - LAVA[i].p;
      float t = (span > 0.0001f) ? ((energy - LAVA[i].p) / span) : 0.0f;
      float st = t * t * (3.0f - 2.0f * t); // smoothstep，奶油混光
      return CRGB(color_blend(LAVA[i].c, LAVA[i+1].c, (uint8_t)(st * 255.0f)));
    }
  }
  return CRGB(LAVA[4].c);
}


void mode_basslava(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  struct LavaBlob { float x, y, vx, vy, baseRadius, phase; };
  struct LVData { LavaBlob b[4]; float pumpPos, pumpVel, smoothBass; uint32_t lastMs; bool inited; };
  if (!SEGENV.allocateData(sizeof(LVData))) FX_FALLBACK_STATIC;
  LVData *d = (LVData*)SEGENV.data;
  const float aspectRatio = 0.90f;   // 物理长宽比：内芯周长125.6mm / 发光高140mm
  if (!d->inited){
    d->b[0] = { 0.15f, 0.25f,  0.025f,  0.055f, 0.16f, 0.0f };
    d->b[1] = { 0.55f, 0.72f, -0.020f, -0.048f, 0.15f, 1.6f };
    d->b[2] = { 0.80f, 0.40f,  0.018f,  0.062f, 0.13f, 3.1f };
    d->b[3] = { 0.35f, 0.82f, -0.028f, -0.040f, 0.14f, 4.7f };
    d->pumpPos = 0.0f; d->pumpVel = 0.0f; d->smoothBass = 0.0f;
    d->lastMs = strip.now; d->inited = true;
  }
  // 低频输入：前3个重低音FFT频段(约40~150Hz)取最大值，归一化 0~1
  float bassInput = 0.0f;
  um_data_t *um_data = getAudioData();
  if (um_data){
    uint8_t *fft = (uint8_t*)um_data->u_data[2];
    if (fft){
      uint8_t bv = fft[0];
      if (fft[1] > bv) bv = fft[1];
      if (fft[2] > bv) bv = fft[2];
      bassInput = (float)bv / 255.0f;
    }
  }
  if (bassInput < 0.0f) bassInput = 0.0f; if (bassInput > 1.0f) bassInput = 1.0f;
  uint32_t now = strip.now;
  float dt = (float)(now - d->lastMs) * 0.001f;
  d->lastMs = now;
  if (dt > 0.05f) dt = 0.05f; if (dt < 0.0f) dt = 0.0f;   // 防止掉帧导致物理步长爆炸
  float timeSec = (float)now * 0.001f;
  // 滑杆映射：速度控制熔岩球漂移快慢（默认 1.0x），强度控制低频泵浦的膨胀与提亮幅度
  const float flowSpeed = 0.40f + (float)SEGMENT.speed / 255.0f * 1.20f;
  const float pumpGain  = 0.55f + (float)SEGMENT.intensity / 255.0f * 0.90f;
  // A. 重低音包络直接取统一层输出 + 二阶弹簧阻尼(瞬间膨胀 + 弹性回弹)
  d->smoothBass = bassInput;      // 统一层已平滑，效果内不再重复
  float targetPump = (d->smoothBass > 0.15f) ? ((d->smoothBass - 0.15f) / 0.85f) : 0.0f;  // 0.15死区抑制底噪微颤
  targetPump = powf(targetPump, 1.3f);                    // 增强重低音动态对比
  const float stiffness = 180.0f, damping = 14.0f;        // 阻尼略低于临界，收缩时Q弹回弹
  float force = (targetPump - d->pumpPos) * stiffness - d->pumpVel * damping;
  d->pumpVel += force * dt;
  d->pumpPos += d->pumpVel * dt;
  if (d->pumpPos < -0.15f) d->pumpPos = -0.15f;           // 允许内缩过冲，强化心脏搏动感
  // B. 熔岩球缓慢漂浮（音乐越强内部对流稍快）
  float flowBoost = 1.0f + (d->pumpPos > 0.0f ? d->pumpPos : 0.0f) * 0.8f;
  for (uint8_t i=0;i<4;i++){
    d->b[i].x += d->b[i].vx * dt * flowBoost * flowSpeed;
    d->b[i].y += d->b[i].vy * dt * flowBoost * flowSpeed;
    if (d->b[i].x >= 1.0f) d->b[i].x -= 1.0f;             // 圆周无缝环绕
    if (d->b[i].x < 0.0f)  d->b[i].x += 1.0f;
    if (d->b[i].y > 0.88f){ d->b[i].y = 0.88f; d->b[i].vy = -fabsf(d->b[i].vy); }  // 上下端盖留12%边距平滑折返
    else if (d->b[i].y < 0.12f){ d->b[i].y = 0.12f; d->b[i].vy = fabsf(d->b[i].vy); }
  }
  // C. 预计算动态半径（静态微呼吸 + 低频泵浦膨胀；每帧仅4次sin，避免逐像素开销）
  float audioScale = 1.0f + d->pumpPos * 0.55f * pumpGain;
  float rad[4];
  for (uint8_t i=0;i<4;i++){
    float idleBreath = 1.0f + 0.06f * sin_approx(timeSec * 1.5f + d->b[i].phase);
    rad[i] = d->b[i].baseRadius * idleBreath * audioScale;
  }
  float brightnessBoost = 0.72f + (d->pumpPos > 0.0f ? d->pumpPos : 0.0f) * 0.35f * pumpGain;
  // D. Metaball 等势面渲染（本项目矩阵 y=0 在物理顶部，写入时翻转）
  for (uint16_t y=0;y<rows;y++){
    float ny = (rows > 1) ? ((float)y / (float)(rows-1)) : 0.5f;  // 0=底部, 1=顶部
    uint16_t sy = rows - 1 - y;
    for (uint16_t x=0;x<cols;x++){
      float nx = (float)x / (float)cols;
      float fieldSum = 0.0f;
      for (uint8_t i=0;i<4;i++){
        float dx = fabsf(nx - d->b[i].x);
        if (dx > 0.5f) dx = 1.0f - dx;       // 柱面最短环绕距离，消除背面拼缝
        dx *= aspectRatio;                   // 长宽比校正，光团呈正圆
        float dy = ny - d->b[i].y;
        float distSq = dx*dx + dy*dy + 0.0025f;  // 防除零过曝
        fieldSum += (rad[i]*rad[i]) / distSq;    // 势能叠加，靠近时自动粘连融合
      }
      float energy = (fieldSum - 0.35f) * 0.52f * brightnessBoost;
      if (energy < 0.0f) energy = 0.0f; else if (energy > 1.0f) energy = 1.0f;
      SEGMENT.setPixelColorXY(x, sy, sampleLavaColor(energy));
    }
  }
}
static const char _data_FX_MODE_BASSLAVA[] PROGMEM = "Bass Lava@速度,强度;;!;;";
void mode_spectrumlamp(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  struct SLData { uint8_t lowS, midS, highS; };
  if (!SEGENV.allocateData(sizeof(SLData))) FX_FALLBACK_STATIC;
  SLData *d = (SLData*)SEGENV.data;
  um_data_t *um_data = getAudioData();
  SEGMENT.fill(BLACK);
  uint8_t low=0,mid=0,high=0;
  if (um_data){
    uint8_t *fft=(uint8_t*)um_data->u_data[2];
    if (fft){
      low=fft[0]; for(int i=1;i<3;i++) if(fft[i]>low) low=fft[i];
      mid=fft[3]; for(int i=4;i<8;i++) if(fft[i]>mid) mid=fft[i];
      high=fft[8]; for(int i=9;i<16;i++) if(fft[i]>high) high=fft[i];
    }
  }
  // 三频段能量直接取统一层输出（已完成 AGC 与平滑）
  d->lowS = low; d->midS = mid; d->highS = high;
  // 三频配色：col[0..2] 依次为低/中/高；未设置（黑或纯白）时回落默认色
  static const uint32_t kDefaultCol[3] = {0xFF4020, 0x20FF80, 0x4060FF};
  uint32_t bandCol[3];
  for (uint8_t b=0;b<3;b++){
    uint32_t c = SEGCOLOR(b) & 0xFFFFFF;
    bandCol[b] = (c && c != 0xFFFFFF) ? c : kDefaultCol[b];
  }
  // 列宽按百分比镜像分配，与灯珠数量无关：
  // 外缘低频各占 12.5%（合计 25%）、中频各占 25%（合计 50%）、中心高频占 25%。
  const float center = (float)(cols - 1) * 0.5f;
  const float span = (float)(cols - 1);
  for (uint16_t x=0;x<cols;x++){
    float u = fabsf((float)x - center) / span;   // 0=灯柱中心, 0.5=左右边缘
    uint8_t band; uint8_t level;
    if (u <= 0.125f)      { band=2; level=d->highS; }
    else if (u <= 0.375f) { band=1; level=d->midS; }
    else                  { band=0; level=d->lowS; }
    uint8_t fillH = level; // 0..255 posY
    CRGB bandColor(bandCol[band]);
    for (uint16_t y=0;y<rows;y++){
      uint8_t posY = (uint8_t)(((uint32_t)(rows-1-y)*255)/(rows-1));
      if (posY <= fillH){
        uint8_t t = (fillH>0)?(uint8_t)(((uint32_t)posY*255)/fillH):0;
        CRGB c = bandColor; c.nscale8((uint8_t)(120 + (255-t)/2));
        SEGMENT.setPixelColorXY(x,y,c);
      }
    }
  }
}
static const char _data_FX_MODE_SPECTRUMLAMP[] PROGMEM = "Spectrum Lamp@速度,强度;;!;;";

// AI: below section was generated by an AI
// 音律溶液（Audio Solution）：圆柱内“底部溶液”与“顶部常亮色”的拉锯战。
// 底部势力按琥珀金 -> 暗红 -> 深靛紫随高度加深；战线高度由平滑音量驱动，
// 节拍（samplePeak）给战线一次向上冲锋并由弹簧阻尼拉回，交界处叠加低频涡流。
// 顶部基色取用户第一个颜色槽（SEGCOLOR(0)），未设置时回落冰青。
// 纵向位置全部用归一化高度计算，不依赖固定行列数；本机 y=0 在物理顶部，写入时翻转。
static uint32_t solutionInvaderColor(float depthRatio) {
  depthRatio = constrain(depthRatio, 0.0f, 1.0f);
  const uint32_t colBottomRoot  = 0xFFA523;   // 0%   底部根源：明亮琥珀金
  const uint32_t colMidCrimson  = 0xA50E1C;   // 48%  中段推进：深邃血红
  const uint32_t colVanguardInk = 0x1A083A;   // 100% 交战前锋：极深暗靛紫
  if (depthRatio < 0.48f) {
    float t = depthRatio / 0.48f;
    t = t * t * (3.0f - 2.0f * t);
    return color_blend(colBottomRoot, colMidCrimson, (uint8_t)(t * 255.0f));
  }
  float t = (depthRatio - 0.48f) / 0.52f;
  t = t * t * (3.0f - 2.0f * t);
  return color_blend(colMidCrimson, colVanguardInk, (uint8_t)(t * 255.0f));
}

void mode_audiosolution(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  // 战线物理状态：弹簧阻尼拉锯系统（约 24B，切换效果时由 SEGENV.call 重置）
  struct SolutionData {
    float frontAltitude;   // 主战线基准高度 (0=底部, 1=顶部)
    float surgePos;        // 节拍触发的瞬时冲锋位移
    float surgeVel;        // 冲锋速度
    float swirlPhase;      // 交界处流体涡流累计相位
    float smoothBass;      // 平滑低频能量
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(SolutionData))) FX_FALLBACK_STATIC;
  SolutionData *d = (SolutionData*)SEGENV.data;

  const uint32_t now = strip.now;
  if (SEGENV.call == 0 || d->lastMs == 0) {
    d->frontAltitude = 0.12f;
    d->surgePos      = 0.0f;
    d->surgeVel      = 0.0f;
    d->swirlPhase    = 0.0f;
    d->smoothBass    = 0.0f;
    d->lastMs        = now ? now : 1;
  }
  float dt = (float)(now - d->lastMs) * 0.001f;
  d->lastMs = now;
  if (dt > 0.05f) dt = 0.05f;

  // A. 三路音频特征：平滑音量、低频能量、节拍标志
  float volumeSmth = 0.0f;
  const uint8_t *fft = nullptr;
  uint8_t samplePeak = 0;
  bool quiet = false;
  if (um_data_t *um_data = getAudioData()) {
    if (um_data->u_data[0]) volumeSmth = *(float*)um_data->u_data[0];
    fft = (const uint8_t*)um_data->u_data[2];
    if (um_data->u_data[3]) samplePeak = *(uint8_t*)um_data->u_data[3];
    // AGC 前原始响度：底噪阶段不触发节拍冲锋
    if (um_data->u_size > 8 && um_data->u_data[8] && *(uint8_t*)um_data->u_data[8] < 3) quiet = true;
  }

  float normVol = constrain(volumeSmth / 255.0f, 0.0f, 1.0f);
  normVol = (normVol > 0.04f) ? ((normVol - 0.04f) / 0.96f) : 0.0f;

  float rawBass = 0.0f;
  if (fft) rawBass = (fft[0] * 0.45f + fft[1] * 0.35f + fft[2] * 0.20f) / 255.0f;
  d->smoothBass += (rawBass - d->smoothBass) * ((rawBass > d->smoothBass) ? 0.55f : 0.15f);

  if (!quiet && samplePeak >= 1 && d->surgeVel < 0.8f) {
    d->surgeVel += 0.95f + rawBass * 0.65f;   // 重低音越强，冲锋越猛
  }

  // B. 战线高度与弹簧阻尼回弹
  float targetAlt = 0.08f + powf(normVol, 0.85f) * 0.70f;   // 安静 8% -> 满音量 78%
  d->frontAltitude += (targetAlt - d->frontAltitude) * ((targetAlt > d->frontAltitude) ? 0.35f : 0.12f);

  const float springK = 65.0f, damping = 11.0f;
  float force = -d->surgePos * springK - d->surgeVel * damping;
  d->surgeVel += force * dt;
  d->surgePos += d->surgeVel * dt;
  d->surgePos = constrain(d->surgePos, -0.05f, 0.22f);

  d->swirlPhase += (0.8f + d->smoothBass * 5.5f) * dt;

  // 顶部常亮基色：用户第一个颜色槽；未设置（黑/纯白）时回落冰青
  uint32_t baseCode = SEGCOLOR(0) & 0xFFFFFF;
  if (baseCode == 0 || baseCode == 0xFFFFFF) baseCode = 0x00F5FF;
  const CRGB baseColor(baseCode);

  const float swirlAmp = 0.035f + d->smoothBass * 0.11f;
  const float transitionBand = 0.14f;

  // C. 逐像素渲染颜色争夺场
  for (uint16_t y = 0; y < rows; y++) {
    const float ny = (float)y / (float)(rows - 1);   // 0 = 物理底部, 1 = 物理顶部
    const uint16_t sy = rows - 1 - y;                // 本机 y=0 在物理顶部，写入时翻转
    for (uint16_t x = 0; x < cols; x++) {
      const float theta = ((float)x / (float)cols) * 6.2831853f;

      // 360° 环形流体暗流扰动：低频越强，交界边缘卷得越高
      const float eddyWave = sin_approx(theta * 2.0f + d->swirlPhase + ny * 4.5f) * 0.60f
                           + cos_approx(theta * 3.0f - d->swirlPhase * 1.3f + ny * 7.0f) * 0.40f;
      const float localLine = constrain(d->frontAltitude + d->surgePos + eddyWave * swirlAmp, 0.05f, 0.96f);
      const float distToLine = ny - localLine;

      CRGB finalColor;
      if (distToLine > transitionBand * 0.5f) {
        // 完全处于战线之上：显示用户设定的常亮基色
        finalColor = baseColor;
      } else {
        // 战线之下或交战混合带：按溶液内部深度取色
        const float invasionDepth = constrain(ny / ((localLine > 0.05f) ? localLine : 0.05f), 0.0f, 1.0f);
        CRGB invaderCol(solutionInvaderColor(invasionDepth));

        // 边缘暗流纹理明暗起伏，增强“墨汁在水中扩散”的丝缕感
        const float smokeTexture = 0.85f + 0.15f * sin_approx(theta * 4.0f - d->swirlPhase * 1.6f + ny * 10.0f);
        invaderCol.nscale8((uint8_t)(smokeTexture * 255.0f));

        if (distToLine < -transitionBand * 0.5f) {
          finalColor = invaderCol;
        } else {
          // 交战拉锯混合带：深靛紫前锋与顶部常亮基色平滑交融
          float mixFactor = (distToLine + transitionBand * 0.5f) / transitionBand;
          mixFactor = mixFactor * mixFactor * (3.0f - 2.0f * mixFactor);
          finalColor = CRGB(color_blend((uint32_t)invaderCol.r << 16 | (uint32_t)invaderCol.g << 8 | invaderCol.b,
                                        baseCode, (uint8_t)(mixFactor * 255.0f)));
        }
      }
      SEGMENT.setPixelColorXY(x, sy, finalColor);
    }
  }
}
static const char _data_FX_MODE_AUDIOSOLUTION[] PROGMEM = "Audio Solution@;;!;2";
// AI: end

// =============================================================================
// 通用圆柱灯专有灯效套件（10 款，FX ID 85..94）
// 适用设备：所有圆柱形 2D 矩阵灯具，包括但不限于：
//   - G01 (ESP32-C3-MINI-1U, 17 列 × 21 行 = 357 颗 WS2812B)
//   - C01 (ESP32-S3,          9 列 × 23 行 = 207 颗 WS2812B)
//   - 未来任意 SEG_W × SEG_H 圆柱矩阵灯具
//
// 核心通用设计原则：
//   1. 零硬编码行列数：所有高度、宽度、拖尾、水花、横梁间距均采用归一化百分比坐标系
//      - 横向（圆周）：ux = cylAngleX(x, cols) ∈ [0..255]（对应 0%..100% 圆周，x % cols 闭环无接缝）
//      - 纵向（高度）：posY = cylPosY(y, rows) ∈ [0..255]（0 = 物理底部 0%，255 = 物理顶部 100%）
//   2. 窄柱防断线保护：通过 cylMinAngW(cols) 按当前列数动态保证最小角宽（>= 1 列角距），
//      确保在 C01 (9 列) 上无闪烁断线、在 G01 (17 列) 及更密矩阵上保持细腻锐利。
//   3. 极致轻量（ESP32-C3 / S3 通用）：100% 纯整数/定点运算（零 float/double），
//      动态按 SEG_W 分配极小堆内存（多数灯效为 0 字节），单核 160MHz 轻松高帧率运行。
//   4. 功耗与调色板兼容：上下端 lumiGuard() 柔光收边 + LUMI_MAXV 限幅；
//      pal == 0 呈现专属调校配色，pal != 0 自动跟随用户所选 WLED 调色板。
// =============================================================================

// ---------- 通用圆柱百分比坐标辅助函数 ----------

// 柱面水平坐标取模闭环（对任意列数 cols 无缝衔接首尾列）
static inline uint16_t cylWrapX(int16_t x, uint16_t cols) {
  int16_t r = x % (int16_t)cols;
  return (uint16_t)(r < 0 ? r + (int16_t)cols : r);
}

// 将列号 x (0..cols-1) 映射为 0..255 圆周百分比方位角（0%..100% 闭环无接缝）
static inline uint8_t cylAngleX(int16_t x, uint16_t cols) {
  uint16_t wx = cylWrapX(x, cols);
  return (uint8_t)(((uint32_t)wx * 256U) / cols);
}

// 将物理行号 y (0=顶 .. rows-1=底) 映射为 0..255 归一化高度百分比（0=柱底, 255=柱顶）
static inline uint8_t cylPosY(uint16_t y, uint16_t rows) {
  if (rows <= 1) return 128;
  return (uint8_t)(((uint32_t)(rows - 1 - y) * 255U) / (rows - 1));
}

// 按当前列数计算最小安全角半宽，避免窄柱（如 C01 9 列）出现细线漏采样闪烁
static inline uint8_t cylMinAngW(uint16_t cols, uint8_t desiredW) {
  uint16_t step = (256U + cols - 1U) / cols; // 单列圆周角跨度（9 列约 29，17 列约 16）
  uint16_t minW = step + 4U;
  if (minW > 96U) minW = 96U;
  return (desiredW < minW) ? (uint8_t)minW : desiredW;
}

// 统一取色：pal != 0 时跟随用户所选 WLED 调色板，否则使用专属默认色
static inline uint32_t cylColor(uint8_t idx, uint32_t defaultRGB, uint8_t bri = 255) {
  if (SEGMENT.palette != 0) {
    return SEGMENT.color_from_palette(idx, false, PALETTE_SOLID_WRAP, 0, bri);
  }
  if (bri == 255) return defaultRGB;
  CRGB c(defaultRGB);
  c.nscale8(bri);
  return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
}

// 快速饱和叠加两个 CRGB
static inline void cylAddColor(CRGB &dst, const CRGB &src) {
  dst.r = qadd8(dst.r, src.r);
  dst.g = qadd8(dst.g, src.g);
  dst.b = qadd8(dst.b, src.b);
}

// =============================================================================
// 1. 霓虹流光旋涡 (Govee Table Lamp 2 宣传页经典霓虹螺旋流光风格)
//    ID: 85 | FX_MODE_CYL_NEON_VORTEX
//    3 条高饱和度霓虹丝带按圆周百分比 360° 无缝螺旋上升，交叉处呈现高亮通透辉光
// =============================================================================
void mode_cyl_neon_vortex(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 16 + (SEGMENT.speed >> 2);
  const uint8_t phase = (uint8_t)((now * spd) >> 9);
  const uint8_t lift  = (uint8_t)((now * (spd + 10)) >> 10);
  // 丝带角宽（百分比）并按当前列数保底防断线
  const uint8_t bandW  = cylMinAngW(cols, (uint8_t)(28 + (SEGMENT.intensity >> 3)));
  const uint8_t bandWC = cylMinAngW(cols, (uint8_t)(bandW > 6 ? bandW - 6 : bandW));
  const uint8_t twist  = 64 + (SEGMENT.custom1 >> 1);

  const uint32_t c0 = 0x00F0FF, c1 = 0xFF1E9C, c2 = 0x7A2BFF, c3 = 0xFF6B2B;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    const uint8_t swirl = (uint8_t)(((uint16_t)posY * twist) >> 7);
    const uint8_t cA = (uint8_t)(swirl + phase);
    const uint8_t cB = (uint8_t)(swirl + phase + 85);
    const uint8_t cC = (uint8_t)(swirl - (phase >> 1) + 170);

    const uint8_t hueA = (uint8_t)(posY + lift);
    const uint8_t hueB = (uint8_t)(posY + lift + 96);
    const uint8_t hueC = (uint8_t)(255 - posY + (lift >> 1));

    const uint32_t colA = cylColor(hueA, lumiRamp4(c0, c1, c2, c3, hueA));
    const uint32_t colB = cylColor(hueB, lumiRamp4(c1, c2, c3, c0, hueB));
    const uint32_t colC = cylColor(hueC, lumiRamp4(c2, c0, c1, c3, hueC));

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      const uint8_t dA = lumiWrapD(ax, cA);
      const uint8_t dB = lumiWrapD(ax, cB);
      const uint8_t dC = lumiWrapD(ax, cC);

      uint8_t gA = (dA < bandW)  ? (uint8_t)(255 - ((uint16_t)dA * 255U) / bandW)  : 0;
      uint8_t gB = (dB < bandW)  ? (uint8_t)(255 - ((uint16_t)dB * 255U) / bandW)  : 0;
      uint8_t gC = (dC < bandWC) ? (uint8_t)(255 - ((uint16_t)dC * 255U) / bandWC) : 0;
      gA = scale8(gA, gA);
      gB = scale8(gB, gB);
      gC = scale8(scale8(gC, gC), 180);

      CRGB px(4, 2, 12);
      if (gA) { CRGB t(colA); t.nscale8(gA); cylAddColor(px, t); }
      if (gB) { CRGB t(colB); t.nscale8(gB); cylAddColor(px, t); }
      if (gC) { CRGB t(colC); t.nscale8(gC); cylAddColor(px, t); }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_NEON_VORTEX[] PROGMEM = "Cyl Neon Vortex@Speed,Glow Width,Twist;;!;2;sx=110,ix=140,c1=128";


// =============================================================================
// 2. 日落熔岩灯 (Govee 圆柱灯经典暖色熔岩/液态光球风格)
//    ID: 86 | FX_MODE_CYL_LAVA_LAMP
//    3–5 个浮力熔岩球在归一化柱面坐标 (0..255 × 0..255) 中自然融合、升降与环绕漂移
// =============================================================================
void mode_cyl_lava_lamp(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 8 + (SEGMENT.speed >> 3);
  const uint16_t t = (uint16_t)((now * spd) >> 10);

  const uint8_t blobCount = 3 + (uint8_t)(((uint16_t)SEGMENT.intensity * 2U) / 255U);
  const uint8_t warmth = SEGMENT.custom1;

  uint8_t bx[5], by[5];
  static const uint8_t kRateX[5] = { 3, 5, 2, 4, 6 };
  static const uint8_t kRateY[5] = { 5, 3, 7, 4, 6 };
  static const uint8_t kOffX[5]  = { 0, 52, 118, 180, 224 };
  static const uint8_t kOffY[5]  = { 20, 95, 165, 45, 210 };

  for (uint8_t i = 0; i < blobCount; i++) {
    bx[i] = (uint8_t)((t * kRateX[i]) / 4 + kOffX[i]);
    uint8_t s = sin8_t((uint8_t)((t * kRateY[i]) / 3 + kOffY[i]));
    by[i] = 28 + scale8(s, 198); // 11%..89% 柱高区间内浮沉
  }

  const uint32_t cDeep = 0x2A0412;
  const uint32_t cRed  = 0xD91A2A;
  const uint32_t cOrg  = 0xFF5A14;
  const uint32_t cGold = 0xFFB82E;
  const uint32_t cCore = (warmth > 128) ? 0xFFE690 : 0xFF70B8;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      uint16_t field = 0;

      for (uint8_t i = 0; i < blobCount; i++) {
        uint16_t dx = lumiWrapD(ax, bx[i]);
        int16_t  dy = (int16_t)posY - (int16_t)by[i];
        if (dy < 0) dy = -dy;
        uint32_t d2 = (uint32_t)(dx * dx) + (uint32_t)(dy * dy);
        field += (uint16_t)(110000UL / (d2 + 420UL));
      }

      uint8_t level = (field > 255) ? 255 : (uint8_t)field;
      uint8_t colorIdx = (level < 48) ? (uint8_t)(level >> 1) : level;
      uint32_t rgb = cylColor(colorIdx, lumiRamp5(cDeep, cRed, cOrg, cGold, cCore, colorIdx));

      CRGB px(rgb);
      uint8_t lum = (level < 45) ? (uint8_t)(40 + level) : qadd8(85, scale8(level - 45, 195));
      px.nscale8(scale8(lum, guard));
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_LAVA_LAMP[] PROGMEM = "Cyl Lava Lamp@Speed,Blobs,Warmth;;!;2;sx=70,ix=140,c1=128";


// =============================================================================
// 3. 赛博脉冲光环 (Govee 宣传页叠层光环 + 律动脉冲风格)
//    ID: 87 | FX_MODE_CYL_CYBER_RINGS
//    光环位置、前沿宽度、尾焰长度及 360° 倾斜幅度全部按高度百分比计算，支持音频节拍加速
// =============================================================================
void mode_cyl_cyber_rings(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct RingState {
    uint32_t pos[4];   // Q8.8 (280<<8 超 uint16 上限，必须 32 位) 归一化高度百分比 (0..255<<8)
    uint8_t  hue[4];
    uint8_t  active[4];
    uint8_t  spawnCool;
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(RingState))) FX_FALLBACK_STATIC;
  RingState *st = reinterpret_cast<RingState*>(SEGENV.data);

  const uint32_t now = strip.now;
  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < 4; i++) {
      st->pos[i] = (uint32_t)i * (64U << 8);
      st->hue[i] = (uint8_t)(i * 64);
      st->active[i] = 1;
    }
    st->spawnCool = 0;
    st->lastMs = now;
  }

  uint16_t dt = (uint16_t)(now - st->lastMs);
  st->lastMs = now;
  if (dt > 50) dt = 50;

  uint8_t peakHit = 0;
  uint8_t volBoost = 0;
  if (um_data_t *um = getAudioData()) {
    if (um->u_data[3]) peakHit = *(uint8_t*)um->u_data[3];
    if (um->u_data[0]) {
      int v = (int)(*(float*)um->u_data[0]);
      if (v > 0) volBoost = (v > 255) ? 255 : (uint8_t)v;
    }
  }

  const uint8_t maxRings = 2 + (uint8_t)(((uint16_t)SEGMENT.intensity * 2U) / 255U);
  const uint16_t stepY = (uint16_t)(((uint32_t)(18 + (SEGMENT.speed >> 1) + (volBoost >> 2)) * dt) >> 1);
  const uint8_t tiltAmp = (uint8_t)(SEGMENT.custom1 >> 3); // 0..12% 柱高倾斜波幅
  const uint8_t tiltPhase = (uint8_t)(now >> 4);

  if (st->spawnCool > 0) st->spawnCool--;

  for (uint8_t i = 0; i < maxRings; i++) {
    if (st->active[i]) {
      uint32_t np = (uint32_t)st->pos[i] + stepY;
      if (np >= (280UL << 8)) {
        st->pos[i] = 0;
        st->hue[i] = (uint8_t)(st->hue[i] + 53 + prng.random8(32));
      } else {
        st->pos[i] = np;
      }
    } else if (peakHit && st->spawnCool == 0) {
      st->active[i] = 1;
      st->pos[i] = 0;
      st->hue[i] = (uint8_t)(now >> 5);
      st->spawnCool = 8;
    }
  }

  const uint32_t c0 = 0x00D8FF, c1 = 0x8A2BE2, c2 = 0xFF1493, c3 = 0x00FFA8;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      int16_t tilt = (((int16_t)sin8_t((uint8_t)(ax + tiltPhase)) - 128) * (int16_t)tiltAmp) >> 7;
      int16_t effY = (int16_t)posY + tilt;

      CRGB px(2, 4, 10);
      for (uint8_t i = 0; i < maxRings; i++) {
        if (!st->active[i]) continue;
        int16_t ry = (int16_t)(st->pos[i] >> 8);
        int16_t dy = ry - effY;

        uint8_t bri = 0;
        if (dy >= -14 && dy <= 0) {          // 前沿约占 5.5% 柱高
          bri = (uint8_t)(255 - ((-dy) * 255) / 14);
        } else if (dy > 0 && dy < 52) {      // 尾焰约占 20% 柱高
          uint8_t k = (uint8_t)(255 - ((uint16_t)dy * 255U) / 52U);
          bri = scale8(k, k);
        }

        if (bri > 0) {
          uint8_t cIdx = (uint8_t)(st->hue[i] + (ax >> 3));
          CRGB rc(cylColor(cIdx, lumiRamp4(c0, c1, c2, c3, cIdx)));
          rc.nscale8(bri);
          cylAddColor(px, rc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_CYBER_RINGS[] PROGMEM = "Cyl Cyber Rings@Speed,Ring Count,Tilt;;!;2v;sx=120,ix=130,c1=100";


// =============================================================================
// 4. 晨曦破晓渐变 (Govee 招牌日出/日落治愈系氛围渐层)
//    ID: 88 | FX_MODE_CYL_SUNRISE_HALO
//    全百分比高度渐变与 360° 环形地平线光晕，任意尺寸圆柱呈现一致的日出氛围比例
// =============================================================================
void mode_cyl_sunrise_halo(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 6 + (SEGMENT.speed >> 4);
  const uint8_t tSlow = (uint8_t)((now * spd) >> 10);
  const uint8_t tRot  = (uint8_t)((now * (spd + 4)) >> 9);

  const int16_t baseHorizon = 60 + ((int16_t)SEGMENT.intensity >> 1);
  const int16_t breath = ((int16_t)sin8_t(tSlow) - 128) >> 3;
  const uint8_t shimmerAmp = SEGMENT.custom1 >> 3;

  const uint32_t c0 = 0xFF6A1A, c1 = 0xFF9E44, c2 = 0xFFD488, c3 = 0xC86DD7, c4 = 0x1D3A8A;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      int16_t wave = (((int16_t)sin8_t((uint8_t)(ax + tRot)) - 128) * (int16_t)(8 + shimmerAmp)) >> 7;
      int16_t wave2 = (((int16_t)cos8_t((uint8_t)((ax << 1) - (tRot >> 1))) - 128) * (int16_t)shimmerAmp) >> 8;

      int16_t relY = (int16_t)posY - (baseHorizon + breath) + 128 + wave + wave2;
      if (relY < 0) relY = 0;
      if (relY > 255) relY = 255;

      uint32_t rgb = cylColor((uint8_t)relY, lumiRamp5(c0, c1, c2, c3, c4, (uint8_t)relY));
      CRGB px(rgb);

      int16_t distH = (int16_t)posY - (baseHorizon + breath + (wave >> 1));
      if (distH < 0) distH = -distH;
      if (distH < 44) { // 地平线光晕占约 17% 柱高
        uint8_t halo = (uint8_t)(255 - ((uint16_t)distH * 255U) / 44U);
        halo = scale8(scale8(halo, halo), 90);
        CRGB glow(0xFFE8B0);
        glow.nscale8(halo);
        cylAddColor(px, glow);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_SUNRISE_HALO[] PROGMEM = "Cyl Sunrise Halo@Speed,Horizon,Shimmer;;!;2;sx=50,ix=128,c1=120";


// =============================================================================
// 5. 海浪极光幕 (Govee 深海/波浪环绕宣传页风格)
//    ID: 89 | FX_MODE_CYL_OCEAN_WAVE
//    双层 360° 百分比海浪实时计算，无列数上限限制，适配 C01/G01 及任意宽度灯柱
// =============================================================================
void mode_cyl_ocean_wave(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 12 + (SEGMENT.speed >> 3);
  const uint8_t t1 = (uint8_t)((now * spd) >> 8);
  const uint8_t t2 = (uint8_t)((now * (spd + 7)) >> 9);

  const uint8_t amp  = 24 + (SEGMENT.intensity >> 2); // 浪高占柱高 9%..34%
  const uint8_t foam = SEGMENT.custom1;

  const uint32_t cAbyss = 0x021238;
  const uint32_t cDeep  = 0x0044AA;
  const uint32_t cTeal  = 0x00B8C8;
  const uint32_t cAqua  = 0x40FFD4;
  const uint32_t cFoam  = 0xD8FFFF;

  // 外层按列循环，每列只算一次浪峰高度，零固定数组上限，支持任意列数 cols
  for (uint16_t x = 0; x < cols; x++) {
    const uint8_t ax = cylAngleX(x, cols);
    int16_t w1 = (((int16_t)sin8_t((uint8_t)(ax + t1)) - 128) * (int16_t)amp) >> 7;
    int16_t w2 = (((int16_t)cos8_t((uint8_t)((ax << 1) - t2)) - 128) * (int16_t)(amp >> 1)) >> 7;
    int16_t h1 = 132 + w1 + (w2 >> 1);
    int16_t h2 = 104 - (w1 >> 1) + w2;
    uint8_t c1H = (h1 < 20) ? 20 : ((h1 > 235) ? 235 : (uint8_t)h1);
    uint8_t c2H = (h2 < 20) ? 20 : ((h2 > 235) ? 235 : (uint8_t)h2);
    const uint8_t topH = (c1H > c2H) ? c1H : c2H;

    for (uint16_t y = 0; y < rows; y++) {
      const uint8_t posY = cylPosY(y, rows);
      const uint8_t guard = lumiGuard(posY);

      CRGB px(0, 0, 0);
      if (posY <= topH) {
        uint8_t depth = topH - posY;
        uint8_t waterIdx = (depth < 160) ? (uint8_t)(255 - ((uint16_t)depth * 255U) / 160U) : 0;
        uint8_t ripple = sin8_t((uint8_t)((ax << 1) + posY - t1)) >> 4;
        waterIdx = qadd8(waterIdx, ripple);

        uint32_t rgb = cylColor(waterIdx, lumiRamp4(cAbyss, cDeep, cTeal, cAqua, waterIdx));
        px = CRGB(rgb);

        if (depth < 20 && foam > 10) { // 浪峰泡沫带约占 8% 柱高
          uint8_t f = (uint8_t)(255 - ((uint16_t)depth * 255U) / 20U);
          f = scale8(scale8(f, f), foam);
          CRGB fc(cFoam);
          fc.nscale8(f);
          cylAddColor(px, fc);
        }
      } else {
        uint8_t above = posY - topH;
        if (above < 56) {
          uint8_t glow = (uint8_t)(255 - ((uint16_t)above * 255U) / 56U);
          glow = scale8(scale8(glow, glow), 96);
          CRGB mist(cylColor(180, cTeal));
          mist.nscale8(glow);
          px = mist;
        } else {
          px = CRGB(1, 5, 16);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_OCEAN_WAVE[] PROGMEM = "Cyl Ocean Wave@Speed,Wave Height,Foam;;!;2;sx=90,ix=140,c1=140";


// =============================================================================
// 6. 双螺旋星轨 (原创圆柱专有灯效)
//    ID: 90 | FX_MODE_CYL_DOUBLE_HELIX
//    180° 双螺旋主链按列数自适应角宽，连接横梁按 20% 柱高百分比均匀分布
// =============================================================================
void mode_cyl_double_helix(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 12 + (SEGMENT.speed >> 3);
  const uint8_t rot = (uint8_t)((now * spd) >> 8);
  const uint8_t rungPulse = (uint8_t)((now * (spd + 6)) >> 9);
  const uint8_t rungBri = SEGMENT.intensity;
  const uint8_t twist = 100 + (SEGMENT.custom1 >> 1);
  // 主链角半宽：窄柱（如 9 列）自动保底防断线
  const uint8_t strandW = cylMinAngW(cols, 30);

  const uint32_t colA    = cylColor(32,  0x00E5FF);
  const uint32_t colB    = cylColor(192, 0xFF3CAC);
  const uint32_t colRung = cylColor(112, 0xFFE29A);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    const uint8_t angA = (uint8_t)(((uint16_t)posY * twist) >> 7) + rot;
    const uint8_t angB = (uint8_t)(angA + 128);

    // 按柱高百分比布置 5 道连接横梁（每 20% 高度即 51 单位一道，带宽约 5.5% 高度）
    uint8_t rungPhase = (uint8_t)((posY + (rungPulse >> 1)) % 51U);
    uint8_t rungDist = (rungPhase < 26U) ? rungPhase : (uint8_t)(51U - rungPhase);
    uint8_t rungGlow = 0;
    if (rungDist < 10U && rungBri > 8) {
      uint8_t band = (uint8_t)(255 - ((uint16_t)rungDist * 255U) / 10U);
      uint8_t wave = sin8_t((uint8_t)((posY << 1) - rungPulse));
      rungGlow = scale8(scale8(band, wave), scale8(rungBri, 175));
    }

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      const uint8_t dA = lumiWrapD(ax, angA);
      const uint8_t dB = lumiWrapD(ax, angB);

      CRGB px(2, 3, 10);

      if (dA < strandW) {
        uint8_t g = (uint8_t)(255 - ((uint16_t)dA * 255U) / strandW);
        g = scale8(g, g);
        CRGB c(colA);
        c.nscale8(g);
        cylAddColor(px, c);
      }

      if (dB < strandW) {
        uint8_t g = (uint8_t)(255 - ((uint16_t)dB * 255U) / strandW);
        g = scale8(g, g);
        CRGB c(colB);
        c.nscale8(g);
        cylAddColor(px, c);
      }

      if (rungGlow > 0) {
        uint8_t bridge = sin8_t((uint8_t)(dA << 1));
        uint8_t rb = scale8(rungGlow, 96 + (bridge >> 1));
        CRGB rc(colRung);
        rc.nscale8(rb);
        cylAddColor(px, rc);
      }

      // 稀疏闪烁星尘（按归一化坐标哈希，不同分辨率密度一致）
      uint8_t starHash = (uint8_t)(((ax >> 3) * 73 + (posY >> 3) * 137) ^ ((x + 3) * 29));
      if (starHash > 240) {
        uint8_t tw = sin8_t((uint8_t)((now >> 4) + starHash * 7));
        if (tw > 180) {
          uint8_t sb = (uint8_t)((tw - 180) * 3);
          CRGB sc(200, 220, 255);
          sc.nscale8(sb);
          cylAddColor(px, sc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_DOUBLE_HELIX[] PROGMEM = "Cyl Double Helix@Speed,Rung Pulse,Twist;;!;2;sx=100,ix=150,c1=120";


// =============================================================================
// 7. 沙漏流金 (原创圆柱专有灯效)
//    ID: 91 | FX_MODE_CYL_HOURGLASS
//    上下腔比例、中腰位置与下落砂线宽度全百分比自适应，兼容 C01/G01 任意分辨率
// =============================================================================
void mode_cyl_hourglass(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint16_t spd = 10 + (SEGMENT.speed >> 3);
  const uint16_t pauseLen = 128 + ((uint16_t)SEGMENT.custom1 << 1);
  const uint16_t flipLen  = 256;
  const uint16_t drainLen = 2048;
  const uint16_t totalCycle = drainLen + pauseLen + flipLen;
  const uint16_t phase = (uint16_t)(((now * spd) >> 6) % totalCycle);

  uint8_t prog = 255;
  bool flipping = false;
  uint8_t flipProg = 0;
  if (phase < drainLen) {
    prog = (uint8_t)(((uint32_t)phase * 255UL) / drainLen);
  } else if (phase < drainLen + pauseLen) {
    prog = 255;
  } else {
    flipping = true;
    flipProg = (uint8_t)(((uint32_t)(phase - drainLen - pauseLen) * 255UL) / flipLen);
  }

  const uint8_t swirlSpd = (uint8_t)((now * (12 + (SEGMENT.intensity >> 3))) >> 8);
  const uint8_t streamW = cylMinAngW(cols, 18); // 窄柱保底，确保流沙光束不闪烁
  const uint32_t cSandDark  = 0x9A4808;
  const uint32_t cSandGold  = 0xFFB830;
  const uint32_t cSandSpark = 0xFFF0B0;
  const uint32_t cGlass     = 0x0A1828;

  // 上腔 53%..97% 高度，下腔 3%..47% 高度
  uint8_t topLevel = (uint8_t)(248 - (((uint16_t)prog * 112U) / 255U));
  uint8_t botLevel = (uint8_t)(8 + (((uint16_t)prog * 112U) / 255U));

  for (uint16_t y = 0; y < rows; y++) {
    uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    if (flipping) {
      uint8_t wavePos = flipProg;
      uint8_t effY = (posY < wavePos) ? (255 - posY) : posY;
      int16_t dWave = (int16_t)posY - (int16_t)wavePos;
      if (dWave < 0) dWave = -dWave;
      for (uint16_t x = 0; x < cols; x++) {
        uint8_t ax = cylAngleX(x, cols);
        CRGB px(cGlass);
        if (effY > 136) {
          uint8_t grain = sin8_t((uint8_t)((ax << 1) + effY + swirlSpd));
          CRGB s(cylColor((uint8_t)(160 + (grain >> 2)), lumiRamp4(cSandDark, cSandGold, cSandSpark, cSandGold, grain)));
          s.nscale8(scale8(180 + (grain >> 2), guard));
          px = s;
        }
        if (dWave < 24) {
          uint8_t f = (uint8_t)(255 - ((uint16_t)dWave * 255U) / 24U);
          CRGB flash(cSandSpark);
          flash.nscale8(scale8(f, 180));
          cylAddColor(px, flash);
        }
        SEGMENT.setPixelColorXY(x, y, px);
      }
      continue;
    }

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      int8_t rimWave = (int8_t)(((int16_t)sin8_t((uint8_t)((ax << 1) + swirlSpd)) - 128) >> 4);
      CRGB px(cGlass);

      int16_t topLim = (int16_t)topLevel + rimWave;
      int16_t botLim = (int16_t)botLevel + (rimWave >> 1);
      if (topLim > 255) topLim = 255;
      if (botLim < 0) botLim = 0;

      if (posY >= 134 && (int16_t)posY <= topLim) {
        uint8_t shimmer = sin8_t((uint8_t)(ax * 3 - swirlSpd + (posY << 1)));
        uint8_t cIdx = (uint8_t)(90 + (shimmer >> 1));
        CRGB s(cylColor(cIdx, lumiRamp4(cSandDark, cSandGold, cSandSpark, cSandGold, shimmer)));
        uint8_t lum = (posY < 156) ? 235 : (uint8_t)(150 + (shimmer >> 2));
        s.nscale8(lum);
        px = s;
      } else if ((int16_t)posY <= botLim) {
        uint8_t shimmer = sin8_t((uint8_t)((ax << 1) + swirlSpd - posY));
        uint8_t distTop = (uint8_t)(botLim - (int16_t)posY);
        uint8_t cIdx = (distTop < 18) ? 220 : (uint8_t)(80 + (shimmer >> 2));
        CRGB s(cylColor(cIdx, lumiRamp4(cSandDark, cSandGold, cSandSpark, cSandGold, cIdx)));
        uint8_t lum = (distTop < 16) ? 240 : (uint8_t)(135 + (shimmer >> 2));
        s.nscale8(lum);
        px = s;
      } else if (posY > botLevel && posY < 138 && prog < 252) {
        uint8_t streamA = (uint8_t)(swirlSpd >> 1);
        uint8_t d1 = lumiWrapD(ax, streamA);
        uint8_t d2 = lumiWrapD(ax, (uint8_t)(streamA + 85));
        uint8_t d3 = lumiWrapD(ax, (uint8_t)(streamA + 170));
        uint8_t dMin = d1 < d2 ? d1 : d2;
        if (d3 < dMin) dMin = d3;

        if (dMin < streamW) {
          uint8_t drop = sin8_t((uint8_t)(posY * 6 + (now >> 2)));
          uint8_t g = (uint8_t)(255 - ((uint16_t)dMin * 255U) / streamW);
          g = scale8(g, 110 + (drop >> 1));
          CRGB s(cylColor(200, cSandSpark));
          s.nscale8(g);
          cylAddColor(px, s);
        }
      }

      // 沙漏中腰微光带（47%..55% 高度）
      int16_t waist = (int16_t)posY - 130;
      if (waist < 0) waist = -waist;
      if (waist < 10) {
        uint8_t wg = (uint8_t)(60 - waist * 6);
        cylAddColor(px, CRGB(wg, wg, scale8(wg, 220)));
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_HOURGLASS[] PROGMEM = "Cyl Hourglass@Flow Speed,Swirl,Pause;;!;2;sx=90,ix=128,c1=100";


// =============================================================================
// 8. 灯塔探照扫光 (原创圆柱专有灯效)
//    ID: 92 | FX_MODE_CYL_LIGHTHOUSE
//    全百分比角宽与透镜剖面，柱底海平面微光按底部 11% 高度渐变，支持单/双光束
// =============================================================================
void mode_cyl_lighthouse(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 10 + (SEGMENT.speed >> 2);
  const uint8_t beamAngle = (uint8_t)((now * spd) >> 8);
  const uint8_t baseWidth = cylMinAngW(cols, (uint8_t)(22 + (SEGMENT.intensity >> 2)));
  const bool dualBeam = (SEGMENT.custom1 >= 128);

  const uint32_t cNight = 0x040C24;
  const uint32_t cHalo  = cylColor(96,  0xFF9E2C);
  const uint32_t cCore  = cylColor(210, 0xFFF3D0);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    int16_t dy = (int16_t)posY - 128;
    if (dy < 0) dy = -dy;
    uint8_t lensBoost = (uint8_t)(255 - ((uint16_t)dy * 135U) / 128U);
    uint8_t rowWidth = qadd8(baseWidth, (uint8_t)(dy >> 3));

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      uint8_t d = lumiWrapD(ax, beamAngle);
      if (dualBeam) {
        uint8_t d2 = lumiWrapD(ax, (uint8_t)(beamAngle + 128));
        if (d2 < d) d = d2;
      }

      CRGB px(cNight);
      if (d < rowWidth) {
        uint8_t k = (uint8_t)(255 - ((uint16_t)d * 255U) / rowWidth);
        uint8_t k2 = scale8(k, k);
        uint8_t coreK = scale8(k2, k);

        CRGB halo(cHalo);
        halo.nscale8(scale8(k2, lensBoost));
        cylAddColor(px, halo);

        CRGB core(cCore);
        core.nscale8(scale8(coreK, scale8(lensBoost, LUMI_MAXV)));
        cylAddColor(px, core);
      }

      // 柱底 11% 高度区间柔和海平面微光（不写死行数）
      if (posY < 28) {
        uint8_t sea = (uint8_t)(48 - ((uint16_t)posY * 48U) / 28U);
        cylAddColor(px, CRGB(0, sea >> 1, sea));
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_LIGHTHOUSE[] PROGMEM = "Cyl Lighthouse@Rotation,Beam Width,Dual Beam;;!;2;sx=85,ix=110,c1=0";


// =============================================================================
// 9. 霓虹雨瀑 (原创圆柱专有灯效 — 100% 百分比自适应版)
//    ID: 93 | FX_MODE_CYL_NEON_RAIN
//    按实际 SEG_W 动态分配列状态，雨滴位置/尾长/柱底水花全部基于 0..255 高度百分比；
//    触底时向 (x ± 1) % cols 环形相邻列溅射水花涟漪
// =============================================================================
void mode_cyl_neon_rain(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct RainCol {
    int32_t  posPct;  // Q8.8 (255<<8 超 int16 上限，必须 32 位) 归一化下落进度：0=顶部(posY=255), 255<<8=底部(posY=0), <0=等待发射
    uint8_t  speed;
    uint8_t  hue;
    uint8_t  splash;
  };
  struct RainHeader {
    uint32_t lastMs;
    uint16_t allocCols;
  };

  // 按实际列数动态分配（C01 9列仅占 62B，G01 17列占 110B，支持任意宽度灯柱）
  const uint16_t activeCols = (cols <= 64) ? cols : 64;
  const size_t needBytes = sizeof(RainHeader) + (size_t)activeCols * sizeof(RainCol);
  if (!SEGENV.allocateData(needBytes)) FX_FALLBACK_STATIC;

  RainHeader *hdr = reinterpret_cast<RainHeader*>(SEGENV.data);
  RainCol *rc = reinterpret_cast<RainCol*>(SEGENV.data + sizeof(RainHeader));

  const uint32_t now = strip.now;
  if (SEGENV.call == 0 || hdr->allocCols != activeCols) {
    hdr->lastMs = now;
    hdr->allocCols = activeCols;
    for (uint16_t x = 0; x < activeCols; x++) {
      rc[x].posPct = -((int32_t)prng.random8(200) << 8);
      rc[x].speed  = 90 + prng.random8(110);
      rc[x].hue    = (uint8_t)(cylAngleX(x, activeCols) + prng.random8(32));
      rc[x].splash = 0;
    }
  }

  uint16_t dt = (uint16_t)(now - hdr->lastMs);
  hdr->lastMs = now;
  if (dt > 50) dt = 50;

  // 下落速度、头长、尾长均以柱高百分比 (0..255) 表示，与实际行数完全解耦
  const uint16_t baseSpd    = 28 + (SEGMENT.speed >> 1);
  const uint8_t  density    = SEGMENT.intensity;
  const uint8_t  splashGain = SEGMENT.custom1;
  const int16_t  tailPct    = 52 + (int16_t)(density >> 2); // 拖尾占 20%..45% 柱高
  const int16_t  headPct    = 18;                           // 彗星亮头占 ~7% 柱高

  for (uint16_t x = 0; x < activeCols; x++) {
    if (rc[x].splash > 14) rc[x].splash -= 14;
    else rc[x].splash = 0;

    // 每帧推进百分比步长 (Q8.8)
    int16_t dPct = (int16_t)(((uint32_t)baseSpd * rc[x].speed * dt) >> 8);
    if (dPct < 64) dPct = 64;
    int32_t prevPos = rc[x].posPct;
    rc[x].posPct += dPct;

    // 刚好触底 (255<<8)：向 (x ± 1) % activeCols 注入 360° 环形水花
    const int32_t hitPos = 255 << 8;
    if (rc[x].posPct >= hitPos && prevPos < hitPos) {
      if (splashGain > 16) {
        rc[x].splash = qadd8(rc[x].splash, splashGain);
        uint16_t lx = cylWrapX((int16_t)x - 1, activeCols);
        uint16_t rx = cylWrapX((int16_t)x + 1, activeCols);
        rc[lx].splash = qadd8(rc[lx].splash, splashGain >> 1);
        rc[rx].splash = qadd8(rc[rx].splash, splashGain >> 1);
      }
    }

    // 尾迹完全离开底部后重生
    if (rc[x].posPct > ((255 + tailPct) << 8)) {
      uint8_t maxWait = (uint8_t)(24 + ((255 - density) >> 1));
      rc[x].posPct = -((int32_t)prng.random8(maxWait) << 8);
      rc[x].speed  = 85 + prng.random8(120);
      rc[x].hue    = (uint8_t)(rc[x].hue + 29 + prng.random8(48));
    }
  }

  const uint32_t c0 = 0x00F5D4, c1 = 0x00BBF9, c2 = 0x9B5DE5, c3 = 0xF15BB5;

  for (uint16_t x = 0; x < cols; x++) {
    const uint16_t cx = cylWrapX((int16_t)x, activeCols);
    const int16_t headDown = rc[cx].posPct >> 8; // 0=顶 .. 255=底
    const uint32_t dropCol = cylColor(rc[cx].hue, lumiRamp4(c0, c1, c2, c3, rc[cx].hue));
    const uint8_t sp = rc[cx].splash;

    for (uint16_t y = 0; y < rows; y++) {
      const uint8_t posY = cylPosY(y, rows);       // 255=顶 .. 0=底
      const int16_t pixDown = 255 - (int16_t)posY; // 0=顶 .. 255=底
      CRGB px(1, 3, 8);

      // dist >= 0 表示像素位于雨滴头上方（拖尾区）
      int16_t dist = headDown - pixDown;
      if (dist >= -(headPct >> 1) && dist < headPct) {
        CRGB headCol(color_blend(dropCol, 0xE8FFFF, 140));
        uint8_t hb = (dist < 0) ? (uint8_t)(255 + (dist * 255) / (headPct >> 1)) : 255;
        headCol.nscale8(scale8(hb, LUMI_MAXV));
        cylAddColor(px, headCol);
      } else if (dist >= headPct && dist <= tailPct) {
        uint8_t k = (uint8_t)(255 - ((uint16_t)(dist - headPct) * 255U) / (uint16_t)(tailPct - headPct + 1));
        k = scale8(k, k);
        CRGB tc(dropCol);
        tc.nscale8(k);
        cylAddColor(px, tc);
      }

      // 柱底 12% 高度区间叠加 360° 环形水花溅射光晕（不写死行数）
      if (sp > 0 && posY < 32) {
        uint8_t sb = scale8(sp, (uint8_t)(255 - ((uint16_t)posY * 255U) / 32U));
        CRGB sc(color_blend(dropCol, 0xD0FFFF, 100));
        sc.nscale8(sb);
        cylAddColor(px, sc);
      }

      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_NEON_RAIN[] PROGMEM = "Cyl Neon Rain@Fall Speed,Density,Splash;;!;2;sx=130,ix=150,c1=160";


// =============================================================================
// 10. 音波能量柱 (原创圆柱 360° 音频龙卷风，通用百分比自适应版)
//     ID: 94 | FX_MODE_CYL_SONIC_TORNADO
//     低频柱底 30% 冲击环 + 中频螺旋能量带（窄柱自动保底角宽）+ 高频柱顶 25% 电光冠冕
// =============================================================================
void mode_cyl_sonic_tornado(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct SonicState {
    uint8_t  bassEnv;
    uint8_t  midEnv;
    uint8_t  highEnv;
    uint16_t spinAcc;
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(SonicState))) FX_FALLBACK_STATIC;
  SonicState *st = reinterpret_cast<SonicState*>(SEGENV.data);

  const uint32_t now = strip.now;
  if (SEGENV.call == 0) {
    st->bassEnv = 40;
    st->midEnv  = 40;
    st->highEnv = 20;
    st->spinAcc = 0;
    st->lastMs  = now;
  }

  uint16_t dt = (uint16_t)(now - st->lastMs);
  st->lastMs = now;
  if (dt > 50) dt = 50;

  uint8_t rawBass = 0, rawMid = 0, rawHigh = 0;
  bool hasAudio = false;
  if (um_data_t *um = getAudioData()) {
    uint8_t *fft = (uint8_t*)um->u_data[2];
    if (fft) {
      for (uint8_t i = 0; i < 3; i++)  if (fft[i] > rawBass) rawBass = fft[i];
      for (uint8_t i = 3; i < 8; i++)  if (fft[i] > rawMid)  rawMid  = fft[i];
      for (uint8_t i = 8; i < 16; i++) if (fft[i] > rawHigh) rawHigh = fft[i];
      if ((rawBass | rawMid | rawHigh) > 6) hasAudio = true;
    }
  }

  if (!hasAudio) {
    rawBass = 60 + (sin8_t((uint8_t)(now >> 4)) >> 2);
    rawMid  = 70 + (sin8_t((uint8_t)((now >> 4) + 85)) >> 2);
    rawHigh = 40 + (sin8_t((uint8_t)((now >> 3) + 170)) >> 3);
  }

  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  rawBass = qadd8(scale8(rawBass, sens), rawBass >> 3);
  rawMid  = qadd8(scale8(rawMid,  sens), rawMid  >> 3);
  rawHigh = qadd8(scale8(rawHigh, sens), rawHigh >> 3);

  st->bassEnv = (rawBass > st->bassEnv) ? rawBass : (uint8_t)((st->bassEnv * 13 + rawBass * 3) >> 4);
  st->midEnv  = (rawMid  > st->midEnv)  ? rawMid  : (uint8_t)((st->midEnv  * 13 + rawMid  * 3) >> 4);
  st->highEnv = (rawHigh > st->highEnv) ? rawHigh : (uint8_t)((st->highEnv * 12 + rawHigh * 4) >> 4);

  uint16_t spinStep = (uint16_t)(((uint32_t)(16 + (SEGMENT.speed >> 2) + (st->midEnv >> 2)) * dt) >> 3);
  st->spinAcc += spinStep;
  const uint8_t spin = (uint8_t)(st->spinAcc >> 4);
  const uint8_t twist = 80 + (SEGMENT.custom1 >> 1);

  const uint8_t vortexTop = (uint8_t)(72 + scale8(qadd8(st->bassEnv >> 1, st->midEnv >> 1), 183));

  const uint32_t cBass = cylColor(16,  0xFF3320);
  const uint32_t cMidA = cylColor(96,  0x00F0FF);
  const uint32_t cMidB = cylColor(176, 0x9B28FF);
  const uint32_t cHigh = cylColor(232, 0xD8F8FF);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    uint8_t hMask = 255;
    if (posY > vortexTop) {
      uint8_t over = posY - vortexTop;
      hMask = (over < 48) ? (uint8_t)(255 - ((uint16_t)over * 255U) / 48U) : 0;
    }

    const uint8_t swirl = (uint8_t)(((uint16_t)posY * twist) >> 7);
    const uint8_t ang1 = (uint8_t)(swirl + spin);
    const uint8_t ang2 = (uint8_t)(swirl + spin + 128);
    // 顶部收束同时通过 cylMinAngW 保底，确保窄柱（C01 9列）不出现断线
    const uint8_t ribbonW = cylMinAngW(cols, (uint8_t)(52 - (posY >> 3)));

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      CRGB px(2, 2, 8);

      if (hMask > 0) {
        uint8_t d1 = lumiWrapD(ax, ang1);
        uint8_t d2 = lumiWrapD(ax, ang2);
        if (d1 < ribbonW) {
          uint8_t g = (uint8_t)(255 - ((uint16_t)d1 * 255U) / ribbonW);
          g = scale8(scale8(g, g), hMask);
          CRGB c(color_blend(cBass, cMidA, posY));
          c.nscale8(g);
          cylAddColor(px, c);
        }
        if (d2 < ribbonW) {
          uint8_t g = (uint8_t)(255 - ((uint16_t)d2 * 255U) / ribbonW);
          g = scale8(scale8(g, g), scale8(hMask, 210));
          CRGB c(color_blend(cBass, cMidB, posY));
          c.nscale8(g);
          cylAddColor(px, c);
        }
      }

      if (posY < 76) { // 底 30% 柱高冲击波光环
        uint8_t baseFall = (uint8_t)(255 - ((uint16_t)posY * 255U) / 76U);
        uint8_t ringPulse = scale8(scale8(baseFall, baseFall), st->bassEnv);
        CRGB bc(cBass);
        bc.nscale8(ringPulse);
        cylAddColor(px, bc);
      }

      if (posY > 192 && st->highEnv > 45) { // 顶 25% 柱高电光冠冕
        uint8_t topFall = (uint8_t)(((uint16_t)(posY - 192) * 255U) / 63U);
        uint8_t spark = sin8_t((uint8_t)(ax * 3 - (spin << 1) + posY));
        if (spark > 150) {
          uint8_t hb = scale8(scale8(topFall, (uint8_t)((spark - 150) * 2)), st->highEnv);
          CRGB hc(cHigh);
          hc.nscale8(scale8(hb, LUMI_MAXV));
          cylAddColor(px, hc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_SONIC_TORNADO[] PROGMEM = "Cyl Sonic Tornado@Swirl Speed,Sensitivity,Twist;;!;2f;sx=110,ix=180,c1=140";

// =============================================================================
// 通用圆柱灯「新一代」专有灯效套件（10 款，FX ID 95..104）
// 分类：5 款幻彩（可爱 + 科幻 + 现代光学） + 5 款音乐律动（可爱 + 科幻 + 现代声学）
// 兼容：G01 (ESP32-C3, 17×21)、C01 (ESP32-S3, 9×23) 及任意 SEG_W × SEG_H 圆柱矩阵
//
// 技术约定：
//   - 100% 归一化百分比坐标：cylAngleX(x, SEG_W) ∈ [0..255], cylPosY(y, SEG_H) ∈ [0..255]
//   - 窄柱防断线保底：cylMinAngW(cols, w)
//   - 100% 纯整数/定点运算（零 float/double），ESP32-C3 单核 160MHz 轻松高帧率
//   - 所有音乐律动灯效均内置静音/无音频自主呼吸兜底，不开麦也有灵动观感
//   - 依赖 cylindrical_fx.h 中的 cylWrapX / cylAngleX / cylPosY / cylMinAngW / cylColor / cylAddColor
// =============================================================================

// ---------- 辅助：快速读取三频 FFT 与节拍包络（无音频时安全返回 false） ----------
static inline bool cylReadAudio3(uint8_t &bass, uint8_t &mid, uint8_t &high, uint8_t &peak) {
  bass = mid = high = peak = 0;
  um_data_t *um = getAudioData();
  if (!um) return false;
  if (um->u_data[3]) peak = *(uint8_t*)um->u_data[3];
  uint8_t *fft = (uint8_t*)um->u_data[2];
  if (!fft) return false;
  for (uint8_t i = 0; i < 3; i++)  if (fft[i] > bass) bass = fft[i];
  for (uint8_t i = 3; i < 8; i++)  if (fft[i] > mid)  mid  = fft[i];
  for (uint8_t i = 8; i < 16; i++) if (fft[i] > high) high = fft[i];
  return ((bass | mid | high) > 6) || (peak > 0);
}

// =============================================================================
// 【幻彩 · 可爱】95. 啵啵奶茶派对 (Cyl Boba Parade)
//  三色马卡龙奶盖液面柔和晃动 + 6 颗 Q 弹发光珍珠/果冻气泡绕 360° 柱面浮动
// =============================================================================
void mode_cyl_boba_parade(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 10 + (SEGMENT.speed >> 3);
  const uint8_t t = (uint8_t)((now * spd) >> 8);
  const uint8_t bubbleCount = 3 + (uint8_t)(((uint16_t)SEGMENT.intensity * 3U) / 255U); // 3..6
  const bool altTheme = (SEGMENT.custom1 >= 128);

  // 马卡龙双主题：草莓芋泥奶昔 vs 薄荷抹茶奶盖
  const uint32_t cBot   = altTheme ? 0x26C690 : 0xB86BFF;
  const uint32_t cMid   = altTheme ? 0xA8F5C8 : 0xFF77B7;
  const uint32_t cCream = altTheme ? 0xFFF6D6 : 0xFFE8CC;
  const uint32_t cSky   = altTheme ? 0x102838 : 0x1E1236;
  const uint32_t cBobA  = altTheme ? 0xFF9EB5 : 0xFFD966;
  const uint32_t cBobB  = altTheme ? 0x7CE8FF : 0x7BF1FF;

  // 预计算 6 颗 Q 弹气泡的归一化位置 (0..255 × 0..255)
  uint8_t bx[6], by[6], br[6];
  static const uint8_t kSpdY[6] = { 13, 17, 11, 19, 15, 21 };
  static const uint8_t kOffX[6] = { 18, 72, 128, 176, 215, 44 };
  static const uint8_t kOffY[6] = { 0, 50, 110, 160, 210, 85 };
  for (uint8_t i = 0; i < bubbleCount; i++) {
    uint8_t p = (uint8_t)(((uint16_t)t * kSpdY[i]) / 12U + kOffY[i]);
    by[i] = p; // 0(柱底) -> 255(柱顶) 循环上升
    int8_t sway = (int8_t)(((int16_t)sin8_t((uint8_t)(p * 2 + i * 51)) - 128) >> 3);
    bx[i] = (uint8_t)(kOffX[i] + sway);
    // 随呼吸轻微 Q 弹缩放
    uint8_t pulse = sin8_t((uint8_t)(t * 3 + i * 43));
    br[i] = (uint8_t)(22 + (pulse >> 4));
  }
  const uint8_t bMinW = cylMinAngW(cols, 24);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 柔和晃动的 360° 奶盖波浪线（约 48% 柱高）
      int16_t wave = (((int16_t)sin8_t((uint8_t)(ax + t)) - 128) * 14) >> 7;
      int16_t foamLine = 122 + wave;

      CRGB px(cylColor(20, cSky));
      if ((int16_t)posY <= foamLine) {
        // 下半部奶昔分层渐变
        uint8_t f = (uint8_t)(((uint16_t)posY * 255U) / (uint16_t)(foamLine > 1 ? foamLine : 1));
        uint32_t col = (f < 160) ? color_blend(cBot, cMid, (uint8_t)((f * 255U) / 160U))
                                 : color_blend(cMid, cCream, (uint8_t)(((f - 160) * 255U) / 95U));
        px = CRGB(cylColor(f, col));
        // 顶部奶盖厚边高光
        if (foamLine - (int16_t)posY < 22) {
          uint8_t mg = (uint8_t)(255 - ((uint16_t)(foamLine - (int16_t)posY) * 255U) / 22U);
          CRGB cr(cCream);
          cr.nscale8(scale8(mg, 130));
          cylAddColor(px, cr);
        }
      } else {
        // 上半部轻盈果冻微雾
        uint8_t d = (uint8_t)((int16_t)posY - foamLine);
        if (d < 42) {
          uint8_t glow = (uint8_t)(255 - ((uint16_t)d * 255U) / 42U);
          CRGB mist(cylColor(180, cMid));
          mist.nscale8(scale8(scale8(glow, glow), 68));
          cylAddColor(px, mist);
        }
      }

      // 叠加圆润 Q 弹珍珠/果冻气泡（带左上角小白高光点）
      for (uint8_t i = 0; i < bubbleCount; i++) {
        uint8_t dx = lumiWrapD(ax, bx[i]);
        int16_t dy = (int16_t)posY - (int16_t)by[i];
        if (dy < 0) dy = -dy;
        uint8_t rad = (br[i] < bMinW) ? bMinW : br[i];
        uint32_t d2 = (uint32_t)dx * dx + (uint32_t)dy * dy;
        uint32_t r2 = (uint32_t)rad * rad;
        if (d2 < r2) {
          uint8_t core = (uint8_t)(255 - (d2 * 255U) / r2);
          CRGB bc(cylColor((uint8_t)(i * 42 + 64), (i & 1) ? cBobB : cBobA));
          bc.nscale8(scale8(core, 220));
          cylAddColor(px, bc);
          if (d2 < (r2 >> 2)) {
            CRGB hi(255, 250, 240);
            hi.nscale8(scale8(core, 120));
            cylAddColor(px, hi);
          }
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_BOBA_PARADE[] PROGMEM = "Cyl Boba Parade@Speed,Bubbles,Theme;;!;2;sx=100,ix=180,c1=40";


// =============================================================================
// 【幻彩 · 可爱】96. 云朵小萌宠 (Cyl Cloud Pet)
//  柔和棉花糖云朵 + 绕柱好奇张望的发光萌系大眼睛（自动眨眼 + 粉嫩害羞腮红）
// =============================================================================
void mode_cyl_cloud_pet(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 8 + (SEGMENT.speed >> 3);
  const uint8_t t = (uint8_t)((now * spd) >> 9);

  // 视线左右轻柔环绕游弋（约 ±35° 圆周范围）
  const uint8_t gazeCenter = (uint8_t)(128 + (((int16_t)sin8_t(t) - 128) >> 2));
  const uint8_t gazeY = (uint8_t)(138 + (((int16_t)cos8_t((uint8_t)(t * 2)) - 128) >> 4));

  // 自动眨眼节拍（约 90% 睁眼，10% 轻柔闭合）
  uint8_t blinkPhase = (uint8_t)((now * (10 + (SEGMENT.speed >> 4))) >> 9);
  uint8_t eyeOpen = 255;
  if (blinkPhase > 228) {
    uint8_t b = (uint8_t)(blinkPhase - 228); // 0..27
    int16_t v = (b < 14) ? (255 - b * 18) : ((b - 14) * 18);
    eyeOpen = (v < 28) ? 28 : (v > 255 ? 255 : (uint8_t)v);
  }
  const uint8_t mood = SEGMENT.custom1; // <100 圆眼眨眼，100-180 开心弯眼，>180 慵懒眯眼
  if (mood > 180) eyeOpen = scale8(eyeOpen, 130);

  const uint8_t blushGain = SEGMENT.intensity;
  const uint8_t eyeW = cylMinAngW(cols, 18);
  const uint8_t eyeSep = (cols <= 10) ? 44 : 36; // 窄柱略拉开双眼角距更可爱

  const uint32_t cTop = 0x5CE1E6;
  const uint32_t cMid = 0xB892FF;
  const uint32_t cBot = 0xFF9EBB;
  const uint32_t cEye = 0xFFF9E6;
  const uint32_t cBlush = 0xFF4D8D;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    uint32_t bgRgb = (posY < 128) ? color_blend(cBot, cMid, (uint8_t)(posY << 1))
                                  : color_blend(cMid, cTop, (uint8_t)((posY - 128) << 1));

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 柔和呼吸云朵底光
      uint8_t cloudWave = sin8_t((uint8_t)(ax + t + (posY >> 1)));
      CRGB px(cylColor(posY, bgRgb));
      px.nscale8(72 + (cloudWave >> 2));

      // 左右双眼
      uint8_t dL = lumiWrapD(ax, (uint8_t)(gazeCenter - eyeSep));
      uint8_t dR = lumiWrapD(ax, (uint8_t)(gazeCenter + eyeSep));
      uint8_t dEye = (dL < dR) ? dL : dR;

      int16_t targetEyeY = (int16_t)gazeY;
      // 开心弯眼模式：靠近眼角略微下弯成微笑弧线
      if (mood >= 100 && mood <= 180 && dEye < eyeW) {
        targetEyeY += (int16_t)((eyeW - dEye) >> 1);
      }
      int16_t dyEye = (int16_t)posY - targetEyeY;
      if (dyEye < 0) dyEye = -dyEye;
      int16_t eyeH = 8 + (int16_t)scale8(eyeOpen, 22);
      if (dEye < eyeW && dyEye < eyeH) {
        uint8_t gx = (uint8_t)(255 - ((uint16_t)dEye * 255U) / eyeW);
        uint8_t gy = (uint8_t)(255 - ((uint16_t)dyEye * 255U) / (uint16_t)eyeH);
        uint8_t eBri = scale8(gx, gy);
        CRGB ec(cEye);
        ec.nscale8(scale8(eBri, LUMI_MAXV + 40));
        cylAddColor(px, ec);
      }

      // 粉嫩害羞腮红（位于双眼外下方）
      uint8_t dbL = lumiWrapD(ax, (uint8_t)(gazeCenter - eyeSep - 22));
      uint8_t dbR = lumiWrapD(ax, (uint8_t)(gazeCenter + eyeSep + 22));
      uint8_t dBlush = (dbL < dbR) ? dbL : dbR;
      int16_t dyB = (int16_t)posY - (int16_t)(gazeY - 38);
      if (dyB < 0) dyB = -dyB;
      if (dBlush < 28 && dyB < 26 && blushGain > 10) {
        uint8_t bx = (uint8_t)(255 - ((uint16_t)dBlush * 255U) / 28U);
        uint8_t by = (uint8_t)(255 - ((uint16_t)dyB * 255U) / 26U);
        uint8_t bb = scale8(scale8(bx, by), blushGain);
        CRGB bc(cBlush);
        bc.nscale8(bb);
        cylAddColor(px, bc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_CLOUD_PET[] PROGMEM = "Cyl Cloud Pet@Play Speed,Blush,Mood;;!;2;sx=90,ix=180,c1=130";


// =============================================================================
// 【幻彩 · 科幻】97. 量子晶格场 (Cyl Quantum Lattice)
//  360° 干涉晶格 + 量子态跃迁节点，致敬超导量子计算与全息光学装置
// =============================================================================
void mode_cyl_quantum_lattice(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 12 + (SEGMENT.speed >> 3);
  const uint8_t t = (uint8_t)((now * spd) >> 8);
  const uint8_t sharpness = SEGMENT.intensity;
  const uint8_t freq = 2 + (SEGMENT.custom1 >> 6); // 2..5 晶格周期

  const uint32_t cVoid   = 0x030618;
  const uint32_t cGrid   = 0x00A8FF;
  const uint32_t cViolet = 0x8A3FFC;
  const uint32_t cNode   = 0x9EF9FF;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 柱面双正交螺旋驻波干涉（无缝闭环）
      uint8_t w1 = sin8_t((uint8_t)(ax * freq + posY * 2 + t));
      uint8_t w2 = cos8_t((uint8_t)(ax * freq - posY * 2 - (t >> 1)));
      uint8_t w3 = sin8_t((uint8_t)(posY * 3 - t));

      uint8_t inter = (uint8_t)(((uint16_t)w1 * w2) >> 8);
      // 锐化能量脊线，制造精密激光晶格质感
      if (sharpness > 100) {
        inter = scale8(inter, qadd8(inter, (uint8_t)(sharpness >> 2)));
      }

      CRGB px(cVoid);
      uint32_t lineCol = cylColor((uint8_t)(posY + (w3 >> 1)), color_blend(cViolet, cGrid, w3));
      CRGB lc(lineCol);
      lc.nscale8(qadd8(24, inter));
      cylAddColor(px, lc);

      // 交叉量子节点跃迁闪光
      if (w1 > 205 && w2 > 205) {
        uint8_t node = scale8((uint8_t)((w1 - 205) * 5), (uint8_t)((w2 - 205) * 5));
        CRGB nc(cylColor(220, cNode));
        nc.nscale8(scale8(node, LUMI_MAXV + 30));
        cylAddColor(px, nc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_QUANTUM_LATTICE[] PROGMEM = "Cyl Quantum Lattice@Phase,Sharpness,Density;;!;2;sx=110,ix=180,c1=128";


// =============================================================================
// 【幻彩 · 科幻】98. 神经网络突触 (Cyl Neural Pulse)
//  AI 大模型/脑机接口脉冲美学：多层信号光包沿 360° 螺旋神经通路接力攀升并点亮节点
// =============================================================================
void mode_cyl_neural_pulse(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 14 + (SEGMENT.speed >> 2);
  const uint8_t t = (uint8_t)((now * spd) >> 8);
  const uint8_t pulses = 3 + (uint8_t)(((uint16_t)SEGMENT.intensity * 3U) / 255U); // 3..6
  const bool bioTheme = (SEGMENT.custom1 >= 128);
  const uint8_t minW = cylMinAngW(cols, 20);

  const uint32_t cBase   = bioTheme ? 0x031814 : 0x040A20;
  const uint32_t cPath   = bioTheme ? 0x00C896 : 0x1A6DFF;
  const uint32_t cPulse  = bioTheme ? 0xFFD166 : 0xC86BFF;
  const uint32_t cSpark  = bioTheme ? 0xFFF4CC : 0x9EF9FF;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    // 4 层神经网络环带（约 20%, 45%, 70%, 92% 柱高）
    uint8_t layerGlow = 0;
    uint8_t dL = 255;
    static const uint8_t kLayers[4] = { 48, 112, 176, 232 };
    for (uint8_t l = 0; l < 4; l++) {
      uint8_t dl = (posY > kLayers[l]) ? (posY - kLayers[l]) : (kLayers[l] - posY);
      if (dl < dL) dL = dl;
    }
    if (dL < 16) layerGlow = (uint8_t)(255 - ((uint16_t)dL * 255U) / 16U);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      CRGB px(cBase);

      // 微弱的背景神经层级连线
      if (layerGlow > 0) {
        CRGB lc(cylColor(100, cPath));
        lc.nscale8(scale8(layerGlow, 72));
        cylAddColor(px, lc);
      }

      // 沿 360° 螺旋神经通路飞速传输的脉冲光包
      for (uint8_t i = 0; i < pulses; i++) {
        uint8_t pY = (uint8_t)(t + i * (256U / pulses));
        uint8_t pX = (uint8_t)(i * 67 + (((uint16_t)pY * 140U) >> 8) + ((i & 1) ? 0 : 90));
        uint8_t dx = lumiWrapD(ax, pX);
        int16_t dy = (int16_t)posY - (int16_t)pY;

        // 细长突触拖尾（dy <= 0 表示信号包后方）
        if (dx < minW && dy <= 16 && dy >= -64) {
          uint8_t fx = (uint8_t)(255 - ((uint16_t)dx * 255U) / minW);
          uint8_t fy = (dy >= 0) ? (uint8_t)(255 - ((uint16_t)dy * 255U) / 16U)
                                 : (uint8_t)(255 - ((uint16_t)(-dy) * 255U) / 64U);
          uint8_t b = scale8(fx, scale8(fy, fy));
          CRGB pc(cylColor((uint8_t)(i * 45 + pY), color_blend(cPath, cPulse, fx)));
          pc.nscale8(b);
          cylAddColor(px, pc);

          // 脉冲穿过神经元层时激发出高亮白芯闪光
          if (layerGlow > 120 && dy > -14) {
            CRGB sc(cSpark);
            sc.nscale8(scale8(scale8(b, layerGlow), LUMI_MAXV));
            cylAddColor(px, sc);
          }
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_NEURAL_PULSE[] PROGMEM = "Cyl Neural Pulse@Signal Speed,Synapses,Theme;;!;2;sx=125,ix=180,c1=40";


// =============================================================================
// 【幻彩 · 现代光学】99. 液态全息棱镜 (Cyl Prism Glass)
//  Liquid Glass 极简美学：珍珠银白液态底光 + 绕柱折射的薄膜干涉虹彩高光带
// =============================================================================
void mode_cyl_prism_glass(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 8 + (SEGMENT.speed >> 3);
  const uint8_t t = (uint8_t)((now * spd) >> 8);
  const uint8_t iridSat = SEGMENT.intensity;
  const bool warmGlass = (SEGMENT.custom1 >= 128);

  const uint32_t cGlass = warmGlass ? 0xFFF3E4 : 0xE6F2FF;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 两道缓慢交叉的曲面折射相位
      uint8_t waveA = sin8_t((uint8_t)(ax + (posY >> 1) - t));
      uint8_t waveB = cos8_t((uint8_t)((ax << 1) - posY + (t >> 1)));
      uint8_t sheen = (uint8_t)(((uint16_t)waveA + waveB) >> 1);

      // 柔和的液态玻璃基底
      CRGB px(cGlass);
      px.nscale8(72 + (sheen >> 2));

      // 薄膜干涉虹彩高光带（纯色相环查表）
      uint8_t prismIdx = (uint8_t)(ax + posY + (waveA >> 2) + t);
      uint32_t iridRgb = cylColor(prismIdx, lumiRamp5(0x70E8FF, 0xA89BFF, 0xFF9EE4, 0xFFE69A, 0x7CFFCB, prismIdx));
      CRGB ic(iridRgb);
      uint8_t icAmt = scale8(scale8(sheen, sheen), iridSat);
      ic.nscale8(icAmt);
      cylAddColor(px, ic);

      // 锐利玻璃镜面细高光
      if (waveA > 218 && waveB > 180) {
        uint8_t sp = scale8((uint8_t)((waveA - 218) * 6), (uint8_t)((waveB - 180) * 3));
        CRGB sc(255, 255, 255);
        sc.nscale8(scale8(sp, 140));
        cylAddColor(px, sc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_PRISM_GLASS[] PROGMEM = "Cyl Prism Glass@Flow Speed,Iridescence,Warmth;;!;2;sx=85,ix=190,c1=60";


// =============================================================================
// 【音乐律动 · 可爱】100. 果冻蹦蹦糖 (Cyl Jelly Bounce)
//  Q 弹果冻柱随低音鼓点挤压回弹 + 高音触发绕柱飞舞的彩色糖果碎屑 (Sprinkles)
// =============================================================================
void mode_cyl_jelly_bounce(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct JellyState {
    uint8_t envBass;
    uint8_t envHigh;
    uint8_t squash;   // 节拍瞬态回弹能量
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(JellyState))) FX_FALLBACK_STATIC;
  JellyState *st = reinterpret_cast<JellyState*>(SEGENV.data);

  const uint32_t now = strip.now;
  if (SEGENV.call == 0) {
    st->envBass = 70;
    st->envHigh = 40;
    st->squash = 0;
    st->lastMs = now;
  }

  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 72 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 64 + (cos8_t((uint8_t)(now >> 4)) >> 2);
    high = 52 + (sin8_t((uint8_t)(now >> 2)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  high = qadd8(scale8(high, sens), high >> 4);

  st->envBass = (bass > st->envBass) ? bass : (uint8_t)((st->envBass * 12 + bass * 4) >> 4);
  st->envHigh = (high > st->envHigh) ? high : (uint8_t)((st->envHigh * 11 + high * 5) >> 4);
  if (peak) st->squash = 255;
  else if (st->squash > 18) st->squash -= 18;
  else st->squash = 0;

  const uint8_t t = (uint8_t)((now * (14 + (SEGMENT.speed >> 3))) >> 8);
  const bool altCol = (SEGMENT.custom1 >= 128);
  const uint32_t cJellyBot = altCol ? 0x2CEAA3 : 0xFF5DA2;
  const uint32_t cJellyTop = altCol ? 0xA2F5FF : 0xFFE26A;
  const uint32_t cBg       = altCol ? 0x0A1C24 : 0x1A0B24;

  // 果冻主体高度随低音弹跳（40%..92% 柱高）
  const uint8_t jellyH = (uint8_t)(102 + scale8(st->envBass, 132));

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 果冻顶面呈双峰 Q 弹晃动波浪
      int16_t wobble = (((int16_t)sin8_t((uint8_t)((ax << 1) + t)) - 128) * (int16_t)(10 + (st->squash >> 3))) >> 7;
      int16_t topY = (int16_t)jellyH + wobble;
      if (topY < 48) topY = 48;
      if (topY > 246) topY = 246;

      CRGB px(cBg);
      if ((int16_t)posY <= topY) {
        uint8_t f = (uint8_t)(((uint16_t)posY * 255U) / (uint16_t)topY);
        CRGB jc(cylColor(f, color_blend(cJellyBot, cJellyTop, f)));
        // 果冻顶端 Q 弹高光边缘
        if (topY - (int16_t)posY < 20) {
          uint8_t rim = (uint8_t)(255 - ((uint16_t)(topY - (int16_t)posY) * 255U) / 20U);
          cylAddColor(jc, CRGB(scale8(rim, 140), scale8(rim, 140), scale8(rim, 120)));
        }
        px = jc;
      } else if (st->envHigh > 36) {
        // 顶部跳跃的彩色糖果碎屑（Sprinkles）
        uint8_t h = (uint8_t)(((ax >> 3) * 53 + (posY >> 3) * 97 + (t >> 2)) ^ 0x5A);
        if (h > 224) {
          uint8_t sb = scale8((uint8_t)((h - 224) * 8), st->envHigh);
          CRGB sc(cylColor(h, lumiRamp4(0xFF6B6B, 0xFFE66D, 0x4ECDC4, 0xC77DFF, h)));
          sc.nscale8(sb);
          cylAddColor(px, sc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_JELLY_BOUNCE[] PROGMEM = "Cyl Jelly Bounce@Bounce Speed,Sensitivity,Candy;;!;2f;sx=130,ix=180,c1=40";


// =============================================================================
// 【音乐律动 · 可爱】101. 猫耳音浪舞 (Cyl Cat Ears EQ)
//  360° 对称猫耳频谱随中低频俏皮抖动 + 中部粉嫩腮红呼吸环 + 顶部闪烁星光
// =============================================================================
void mode_cyl_cat_eq(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct CatState {
    uint8_t bassEnv;
    uint8_t midEnv;
    uint8_t highEnv;
  };
  if (!SEGENV.allocateData(sizeof(CatState))) FX_FALLBACK_STATIC;
  CatState *st = reinterpret_cast<CatState*>(SEGENV.data);

  const uint32_t now = strip.now;
  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 68 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 78 + (sin8_t((uint8_t)((now >> 4) + 64)) >> 2);
    high = 50 + (cos8_t((uint8_t)(now >> 3)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  mid  = qadd8(scale8(mid,  sens), mid  >> 4);
  high = qadd8(scale8(high, sens), high >> 4);

  st->bassEnv = (bass > st->bassEnv) ? bass : (uint8_t)((st->bassEnv * 12 + bass * 4) >> 4);
  st->midEnv  = (mid  > st->midEnv)  ? mid  : (uint8_t)((st->midEnv  * 12 + mid  * 4) >> 4);
  st->highEnv = (high > st->highEnv) ? high : (uint8_t)((st->highEnv * 11 + high * 5) >> 4);

  const uint8_t t = (uint8_t)((now * (10 + (SEGMENT.speed >> 3))) >> 8);
  const bool mint = (SEGMENT.custom1 >= 128);
  const uint32_t cEar   = mint ? 0x56F2C5 : 0xFF6BB5;
  const uint32_t cInner = mint ? 0xFFF3B0 : 0xFFD4EC;
  const uint32_t cBand  = mint ? 0x5CE1E6 : 0x8F7BFF;
  const uint32_t cBg    = mint ? 0x081A1C : 0x160924;

  // 双猫耳随音乐微微摇摆，在柱面 360° 呈对称布局
  const uint8_t earCenter = (uint8_t)(128 + (((int16_t)sin8_t(t) - 128) >> 3));
  const uint8_t earSep = 54;
  const uint8_t earH = (uint8_t)(108 + scale8(qadd8(st->bassEnv >> 1, st->midEnv >> 1), 132));

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      CRGB px(cBg);

      // 底部软萌腮红呼吸基座（底部 35% 柱高）
      if (posY < 90) {
        uint8_t bf = (uint8_t)(255 - ((uint16_t)posY * 255U) / 90U);
        CRGB bc(cylColor(160, cBand));
        bc.nscale8(scale8(scale8(bf, bf), qadd8(60, st->bassEnv)));
        cylAddColor(px, bc);
      }

      // 两只尖尖的三角猫耳轮廓（随中低频长高闪烁）
      uint8_t d1 = lumiWrapD(ax, (uint8_t)(earCenter - earSep));
      uint8_t d2 = lumiWrapD(ax, (uint8_t)(earCenter + earSep));
      uint8_t dEar = (d1 < d2) ? d1 : d2;
      if (dEar < 44 && posY >= 64) {
        int16_t peakH = (int16_t)earH - (int16_t)dEar * 2;
        if ((int16_t)posY <= peakH) {
          uint8_t edgeDist = (uint8_t)(peakH - (int16_t)posY);
          CRGB ec(cylColor((uint8_t)(posY + 40), (edgeDist < 22) ? cEar : cInner));
          uint8_t eb = (edgeDist < 22) ? 245 : 155;
          ec.nscale8(scale8(eb, qadd8(90, st->midEnv)));
          cylAddColor(px, ec);
        }
      }

      // 高频头顶小星星点缀
      if (posY > 195 && st->highEnv > 42) {
        uint8_t sp = sin8_t((uint8_t)(ax * 4 + t * 3 + posY));
        if (sp > 205) {
          CRGB sc(255, 248, 210);
          sc.nscale8(scale8((uint8_t)((sp - 205) * 5), st->highEnv));
          cylAddColor(px, sc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_CAT_EQ[] PROGMEM = "Cyl Cat Ears EQ@Sway Speed,Sensitivity,Theme;;!;2f;sx=110,ix=180,c1=40";


// =============================================================================
// 【音乐律动 · 科幻】102. 曲率跃迁引擎 (Cyl Warp Drive)
//  低音触发柱心向两极喷射 360° 超光速能量环，高频激发出纵向拉伸星轨
// =============================================================================
void mode_cyl_warp_drive(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct WarpState {
    uint16_t ringPos[3]; // Q8.8 从赤道(0)向两极(140)扩散的距离
    uint8_t  ringBri[3];
    uint8_t  nextIdx;
    uint8_t  bassEnv;
    uint8_t  highEnv;
    uint32_t lastMs;
  };
  if (!SEGENV.allocateData(sizeof(WarpState))) FX_FALLBACK_STATIC;
  WarpState *st = reinterpret_cast<WarpState*>(SEGENV.data);

  const uint32_t now = strip.now;
  if (SEGENV.call == 0) {
    for (uint8_t i = 0; i < 3; i++) {
      st->ringPos[i] = (uint16_t)i * (46U << 8);
      st->ringBri[i] = 190;
    }
    st->nextIdx = 0;
    st->bassEnv = 60;
    st->highEnv = 40;
    st->lastMs = now;
  }

  uint16_t dt = (uint16_t)(now - st->lastMs);
  st->lastMs = now;
  if (dt > 50) dt = 50;

  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 64 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    high = 56 + (cos8_t((uint8_t)(now >> 2)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  high = qadd8(scale8(high, sens), high >> 4);

  st->bassEnv = (bass > st->bassEnv) ? bass : (uint8_t)((st->bassEnv * 12 + bass * 4) >> 4);
  st->highEnv = (high > st->highEnv) ? high : (uint8_t)((st->highEnv * 11 + high * 5) >> 4);

  uint16_t step = (uint16_t)(((uint32_t)(24 + (SEGMENT.speed >> 1) + (st->bassEnv >> 1)) * dt) >> 1);
  for (uint8_t i = 0; i < 3; i++) {
    uint32_t np = (uint32_t)st->ringPos[i] + step;
    if (np >= (148UL << 8)) {
      st->ringPos[i] = 0;
      st->ringBri[i] = qadd8(110, st->bassEnv >> 1);
    } else {
      st->ringPos[i] = (uint16_t)np;
    }
  }
  if (peak) {
    st->ringPos[st->nextIdx] = 0;
    st->ringBri[st->nextIdx] = 255;
    st->nextIdx = (uint8_t)((st->nextIdx + 1) % 3);
  }

  const bool antiMatter = (SEGMENT.custom1 >= 128);
  const uint32_t cCore = antiMatter ? 0xFFF0D4 : 0xD8FFFF;
  const uint32_t cRing = antiMatter ? 0xB838FF : 0x00A8FF;
  const uint32_t cGlow = antiMatter ? 0xFF4D6D : 0x0055FF;

  const uint8_t spin = (uint8_t)(now >> 4);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    int16_t distEq = (int16_t)posY - 128;
    if (distEq < 0) distEq = -distEq; // 0(赤道) .. 128(两极)

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      CRGB px(1, 3, 12);

      // 赤道核心曲率引擎反应堆
      if (distEq < 28) {
        uint8_t core = (uint8_t)(255 - ((uint16_t)distEq * 255U) / 28U);
        CRGB cc(cylColor(200, color_blend(cRing, cCore, core)));
        cc.nscale8(scale8(core, qadd8(90, st->bassEnv >> 1)));
        cylAddColor(px, cc);
      }

      // 3 道从赤道向两极喷射的超光速脉冲环
      for (uint8_t i = 0; i < 3; i++) {
        int16_t rDist = (int16_t)(st->ringPos[i] >> 8);
        int16_t d = distEq - rDist;
        if (d < 0) d = -d;
        if (d < 20) {
          uint8_t k = (uint8_t)(255 - ((uint16_t)d * 255U) / 20U);
          k = scale8(scale8(k, k), st->ringBri[i]);
          CRGB rc(cylColor((uint8_t)(rDist * 2), color_blend(cGlow, cCore, k)));
          rc.nscale8(k);
          cylAddColor(px, rc);
        }
      }

      // 高频超空间拉伸星轨
      if (st->highEnv > 40) {
        uint8_t streak = sin8_t((uint8_t)(ax * 5 + spin));
        if (streak > 210 && distEq > 24) {
          uint8_t sb = scale8((uint8_t)((streak - 210) * 5), st->highEnv);
          CRGB sc(cCore);
          sc.nscale8(scale8(sb, 170));
          cylAddColor(px, sc);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_WARP_DRIVE[] PROGMEM = "Cyl Warp Drive@Cruise Speed,Sensitivity,Reactor;;!;2f;sx=125,ix=180,c1=40";


// =============================================================================
// 【音乐律动 · 科幻】103. 全息雷达扫描 (Cyl Holo HUD)
//  360° 环形雷达指针持续扫描，扫描线留下的余辉与目标点随音频频段明暗跃动
// =============================================================================
void mode_cyl_holo_hud(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 12 + (SEGMENT.speed >> 2);
  const uint8_t sweepAngle = (uint8_t)((now * spd) >> 8);
  const uint8_t beamW = cylMinAngW(cols, 18);

  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 70 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 80 + (sin8_t((uint8_t)((now >> 4) + 90)) >> 2);
    high = 55 + (cos8_t((uint8_t)(now >> 3)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  mid  = qadd8(scale8(mid,  sens), mid  >> 4);
  high = qadd8(scale8(high, sens), high >> 4);

  const bool amber = (SEGMENT.custom1 >= 128);
  const uint32_t cHud   = amber ? 0xFF9F1C : 0x00F5D4;
  const uint32_t cWarn  = amber ? 0xFF3355 : 0x00BBF9;
  const uint32_t cBase  = amber ? 0x160C02 : 0x021210;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    // 3 道全息水平刻度线（25%, 50%, 75% 柱高）
    bool isTick = (abs((int)posY - 64) < 6) || (abs((int)posY - 128) < 6) || (abs((int)posY - 192) < 6);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 雷达指针逆时针余辉角距（0..255）
      uint8_t trail = (uint8_t)(sweepAngle - ax);
      CRGB px(cBase);

      // 锐利主扫描线
      if (lumiWrapD(ax, sweepAngle) < beamW) {
        uint8_t b = (uint8_t)(255 - ((uint16_t)lumiWrapD(ax, sweepAngle) * 255U) / beamW);
        CRGB sc(cylColor(180, cHud));
        sc.nscale8(scale8(b, 220));
        cylAddColor(px, sc);
      } else if (trail < 120) {
        // 扇形余辉区：按音频中频能量点亮刻度与扫描尾光
        uint8_t tf = (uint8_t)(255 - ((uint16_t)trail * 255U) / 120U);
        tf = scale8(tf, tf);
        uint8_t tickBoost = isTick ? 190 : 72;
        CRGB tc(cylColor(120, cHud));
        tc.nscale8(scale8(scale8(tf, tickBoost), qadd8(80, mid >> 1)));
        cylAddColor(px, tc);
      }

      // 底部能量蓄力条（随低频升降，占底部 0..38% 柱高）
      uint8_t barH = scale8(bass, 98);
      if (posY < barH) {
        CRGB bc(cylColor(60, cWarn));
        bc.nscale8(150);
        cylAddColor(px, bc);
      }

      // 顶部高频微光战术警示环
      if (posY > 218 && high > 50) {
        uint8_t top = (uint8_t)(((uint16_t)(posY - 218) * 255U) / 37U);
        CRGB hc(cWarn);
        hc.nscale8(scale8(top, high));
        cylAddColor(px, hc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_HOLO_HUD[] PROGMEM = "Cyl Holo HUD@Scan Speed,Sensitivity,HUD Color;;!;2f;sx=115,ix=180,c1=40";


// =============================================================================
// 【音乐律动 · 现代声学】104. 超导赤道共振 (Cyl Cyber Equator)
//  以 50% 中腰为对称镜面：低频推动双面等离子浪潮向两极炸裂，高频激发赤道电弧
// =============================================================================
void mode_cyl_cyber_equator(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  struct EqState {
    uint8_t bassEnv;
    uint8_t midEnv;
    uint8_t highEnv;
  };
  if (!SEGENV.allocateData(sizeof(EqState))) FX_FALLBACK_STATIC;
  EqState *st = reinterpret_cast<EqState*>(SEGENV.data);

  const uint32_t now = strip.now;
  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 72 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 80 + (cos8_t((uint8_t)(now >> 4)) >> 2);
    high = 60 + (sin8_t((uint8_t)(now >> 2)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  mid  = qadd8(scale8(mid,  sens), mid  >> 4);
  high = qadd8(scale8(high, sens), high >> 4);

  st->bassEnv = (bass > st->bassEnv) ? bass : (uint8_t)((st->bassEnv * 12 + bass * 4) >> 4);
  st->midEnv  = (mid  > st->midEnv)  ? mid  : (uint8_t)((st->midEnv  * 12 + mid  * 4) >> 4);
  st->highEnv = (high > st->highEnv) ? high : (uint8_t)((st->highEnv * 10 + high * 6) >> 4);

  const uint8_t t = (uint8_t)((now * (14 + (SEGMENT.speed >> 3))) >> 8);
  const bool goldTheme = (SEGMENT.custom1 >= 128);
  const uint32_t cCore = goldTheme ? 0xFFF3C4 : 0xE0FFFF;
  const uint32_t cMid  = goldTheme ? 0xFF9F1C : 0x00F5D4;
  const uint32_t cEdge = goldTheme ? 0x9B28FF : 0x7A2BFF;

  for (uint16_t x = 0; x < cols; x++) {
    const uint8_t ax = cylAngleX(x, cols);
    // 每一列的 360° 流体波浪半高
    uint8_t wave = sin8_t((uint8_t)((ax << 1) + t));
    uint8_t wave2 = cos8_t((uint8_t)(ax * 3 - (t >> 1)));
    uint8_t reach = (uint8_t)(24 + scale8(st->bassEnv, 82) + scale8(wave, st->midEnv >> 3) + (wave2 >> 4));
    if (reach > 124) reach = 124;

    for (uint16_t y = 0; y < rows; y++) {
      const uint8_t posY = cylPosY(y, rows);
      const uint8_t guard = lumiGuard(posY);
      uint8_t dEq = (posY > 128) ? (posY - 128) : (128 - posY);

      CRGB px(2, 4, 14);
      if (dEq <= reach) {
        uint8_t norm = (uint8_t)(((uint16_t)dEq * 255U) / (uint16_t)(reach > 1 ? reach : 1));
        uint32_t col = (norm < 120) ? color_blend(cCore, cMid, (uint8_t)((norm * 255U) / 120U))
                                    : color_blend(cMid, cEdge, (uint8_t)(((norm - 120) * 255U) / 135U));
        CRGB pc(cylColor(norm, col));
        pc.nscale8(255 - (norm >> 2));
        cylAddColor(px, pc);
      }

      // 高频赤道共振电弧
      if (dEq < 18 && st->highEnv > 40) {
        uint8_t arc = sin8_t((uint8_t)(ax * 4 - (t << 1)));
        if (arc > 140) {
          uint8_t ab = scale8((uint8_t)(255 - ((uint16_t)dEq * 255U) / 18U), st->highEnv);
          CRGB ac(cCore);
          ac.nscale8(scale8(ab, LUMI_MAXV));
          cylAddColor(px, ac);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_CYBER_EQUATOR[] PROGMEM = "Cyl Cyber Equator@Flow Speed,Sensitivity,Theme;;!;2f;sx=120,ix=185,c1=40";

// AI: below section was generated by an AI (Gemini compute cylinder effects, reviewed)
// =============================================================================
// ESP32-C3 / S3 算力引擎系列：物理与数学实时解算圆柱灯效（6 款，FX ID 105..110）
// 分类：3 款幻彩实时仿真（Gray-Scott 反应扩散 / 半拉格朗日流体 / 3D 旋转投影）
//     + 3 款音乐律动物理场（2D 柱面波动方程 PDE / 磁流体弹簧耦合 / N-Body 引力轨道）
//
// 为什么专为 ESP32-C3 及以上打造：
//   - 原版 WLED 需兼容早期 80MHz/80KB 的 ESP8266，故大量效果仅做简单查表；
//   - ESP32-C3 拥有 160MHz 32 位 RISC-V 核心与 ~400KB SRAM，足以实时解算真正的
//     偏微分方程（PDE）、流体平流、弹簧动力学与 N-Body 轨道仿真！
//   - 全部 6 款均采用 100% 纯整数/定点数运算（零 float/double）+ 动态按 SEG_W×SEG_H
//     分配极紧凑状态缓冲（G01 下每款仅 16B~2.9KB），在 C01 (9×23) / G01 (17×21) 及
//     任意尺寸圆柱矩阵上均实现 360° 无缝闭环与高帧率流畅渲染。
// =============================================================================

// ---------- 辅助：快速整型有符号 sin/cos (-127..+127) ----------
static inline int16_t cylSinS8(uint8_t a) { return (int16_t)sin8_t(a) - 128; }
static inline int16_t cylCosS8(uint8_t a) { return (int16_t)cos8_t(a) - 128; }
// AI: compute effects must never starve WiFi/WS on the single-core C3: when the
// heap runs low (e.g. app polling + BLE audio + WS together), fall back to
// static instead of allocating solver buffers and risking a reboot loop.
static inline bool cylComputeHeapOk() {
#if defined(ARDUINO_ARCH_ESP32) && !defined(BOARD_HAS_PSRAM)
  return ESP.getFreeHeap() > 24576;
#else
  return true;
#endif
}

// =============================================================================
// 【算力幻彩 · 1】105. 反应扩散珊瑚 (Cyl Turing Coral)
//  真正的 Gray-Scott 偏微分方程（Q12 定点数）在 360° 柱面上实时演化图灵斑图，
//  有机珊瑚斑纹持续生长、分裂、绕柱流动，永不重复
// =============================================================================
void mode_cyl_turing_coral(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  const uint32_t N = (uint32_t)cols * rows;
  if (N > 1024) return; // 安全上限防极端大屏内存溢出

  struct TuringHdr {
    uint16_t w, h;
    uint16_t reseedTimer;
    uint8_t  hueShift;
  };
  // 双缓冲 U/V 化学浓度场（Q12: 0..4096），G01 17×21 仅占约 2.9KB
  const size_t bytes = sizeof(TuringHdr) + (size_t)N * sizeof(uint16_t) * 4;
  if (!SEGENV.allocateData(bytes)) FX_FALLBACK_STATIC;

  TuringHdr *hdr = reinterpret_cast<TuringHdr*>(SEGENV.data);
  uint16_t *u0 = reinterpret_cast<uint16_t*>(SEGENV.data + sizeof(TuringHdr));
  uint16_t *v0 = u0 + N;
  uint16_t *u1 = v0 + N;
  uint16_t *v1 = u1 + N;

  auto seedCluster = [&](uint16_t cx, uint16_t cy) {
    for (int16_t dy = -1; dy <= 1; dy++) {
      int16_t yy = (int16_t)cy + dy;
      if (yy < 0 || yy >= (int16_t)rows) continue;
      for (int16_t dx = -1; dx <= 1; dx++) {
        uint16_t xx = cylWrapX((int16_t)cx + dx, cols);
        uint32_t idx = (uint32_t)yy * cols + xx;
        u0[idx] = 2048;
        v0[idx] = 1024 + prng.random8(128);
      }
    }
  };

  if (SEGENV.call == 0 || hdr->w != cols || hdr->h != rows) {
    hdr->w = cols;
    hdr->h = rows;
    hdr->reseedTimer = 0;
    hdr->hueShift = 0;
    for (uint32_t i = 0; i < N; i++) {
      u0[i] = 4096;
      v0[i] = 0;
    }
    // 初始撒下 5 颗绕柱分布的生物珊瑚菌种
    for (uint8_t k = 0; k < 5; k++) {
      seedCluster((uint16_t)((k * cols) / 5), (rows > 4) ? (uint16_t)(2 + prng.random8((uint8_t)(rows - 4))) : (uint16_t)(rows / 2));
    }
  }

  // Gray-Scott 经典参数（Q12 定点）：F ≈ 0.037 (152), k ≈ 0.060 (246)
  // intensity 微调形态（从孤立斑点过渡到迷宫珊瑚条纹）
  const int32_t F = 128 + ((int32_t)SEGMENT.intensity >> 2);   // ~0.031..0.047
  const int32_t K = 242 + ((int32_t)SEGMENT.custom1 >> 4);     // ~0.059..0.063
#ifdef LUMI_G01
  const uint8_t subSteps = 1 + (SEGMENT.speed >> 7);           // C3 单核: 每帧迭代 1..2 步 PDE, 给 WiFi/WS 留时间
#else
  const uint8_t subSteps = 1 + (SEGMENT.speed >> 6);           // 每帧迭代 1..4 步 PDE
#endif

  uint32_t totalV = 0;
  for (uint8_t s = 0; s < subSteps; s++) {
    totalV = 0;
    for (uint16_t y = 0; y < rows; y++) {
      const uint16_t yU = (y > 0) ? (y - 1) : 0;
      const uint16_t yD = (y + 1 < rows) ? (y + 1) : (rows - 1);
      const uint32_t rowOff = (uint32_t)y * cols;
      const uint32_t rowU   = (uint32_t)yU * cols;
      const uint32_t rowD   = (uint32_t)yD * cols;

      for (uint16_t x = 0; x < cols; x++) {
        // 水平方向严格 x % cols 闭环拉普拉斯算子！
        const uint16_t xL = (x == 0) ? (cols - 1) : (x - 1);
        const uint16_t xR = (x + 1 == cols) ? 0 : (x + 1);
        const uint32_t idx = rowOff + x;

        const int32_t u = u0[idx];
        const int32_t v = v0[idx];

        // 5 点拉普拉斯算子：lap = (L + R + U + D)/4 - center
        const int32_t lapU = ((int32_t)u0[rowOff + xL] + u0[rowOff + xR] + u0[rowU + x] + u0[rowD + x]) - (u << 2);
        const int32_t lapV = ((int32_t)v0[rowOff + xL] + v0[rowOff + xR] + v0[rowU + x] + v0[rowD + x]) - (v << 2);

        // 反应项 uvv = (u * v * v) >> 24
        const int32_t vv  = (v * v) >> 12;
        const int32_t uvv = (u * vv) >> 12;

        // Du = 0.20 (lapU >> 2 / ~1.25), Dv = 0.10 (lapV >> 3)
        int32_t nu = u + (lapU >> 3) - uvv + (((4096 - u) * F) >> 12);
        int32_t nv = v + (lapV >> 4) + uvv - ((v * (F + K)) >> 12);

        if (nu < 0) nu = 0; else if (nu > 4096) nu = 4096;
        if (nv < 0) nv = 0; else if (nv > 4096) nv = 4096;

        u1[idx] = (uint16_t)nu;
        v1[idx] = (uint16_t)nv;
        totalV += (uint32_t)nv;
      }
    }
    memcpy(u0, u1, (size_t)N * sizeof(uint16_t));
    memcpy(v0, v1, (size_t)N * sizeof(uint16_t));
  }

  // 防停滞/熄灭保护：若总活性过低或定时注入新珊瑚芽
  hdr->reseedTimer++;
  if (totalV < N * 120U || hdr->reseedTimer > 220) {
    hdr->reseedTimer = 0;
    seedCluster(prng.random8((uint8_t)cols), prng.random8((uint8_t)rows));
  }
  if ((SEGENV.call & 3) == 0) hdr->hueShift++;

  // 深海生物荧光珊瑚色标：深靛 -> 荧光蓝青 -> 翠绿 -> 霓虹粉紫 -> 柔金脊
  const uint32_t c0 = 0x040B24, c1 = 0x0077CC, c2 = 0x00F5C4, c3 = 0xE83CFF, c4 = 0xFFE680;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    const uint32_t rowOff = (uint32_t)y * cols;

    for (uint16_t x = 0; x < cols; x++) {
      uint32_t vVal = v0[rowOff + x];
      // 将 V (0..1800) 拉伸映射至 0..255，凸显有机珊瑚纹理对比
      uint32_t scaled = (vVal * 255U) / 1500U;
      uint8_t level = (scaled > 255U) ? 255U : (uint8_t)scaled;
      uint8_t cIdx = (uint8_t)(level + (hdr->hueShift >> 2));
      CRGB px(cylColor(cIdx, lumiRamp5(c0, c1, c2, c3, c4, level)));
      uint8_t lum = (level < 20) ? 28 : qadd8(38, scale8(level, 217));
      px.nscale8(scale8(lum, guard));
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_TURING_CORAL[] PROGMEM = "Cyl Turing Coral@Evolve Speed,Pattern,Coral Type;;!;2;sx=128,ix=140,c1=96";


// =============================================================================
// 【算力幻彩 · 2】106. 流体涡旋烟雾 (Cyl Fluid Smoke)
//  半拉格朗日（Semi-Lagrangian）柱面流体平流 + 浮力上升 + 无散旋度速度场，
//  呈现真正带物理惯性与卷吸拖尾的赛博烟雾
// =============================================================================
void mode_cyl_fluid_smoke(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  const uint32_t N = (uint32_t)cols * rows;
  if (N > 1024) return;

  struct FluidHdr { uint16_t w, h; uint16_t tick; };
  // 密度场 + 色相场双缓冲（G01 17×21 仅占约 1.4KB）
  const size_t bytes = sizeof(FluidHdr) + (size_t)N * 4;
  if (!SEGENV.allocateData(bytes)) FX_FALLBACK_STATIC;

  FluidHdr *hdr = reinterpret_cast<FluidHdr*>(SEGENV.data);
  uint8_t *d0 = SEGENV.data + sizeof(FluidHdr);
  uint8_t *h0 = d0 + N;
  uint8_t *d1 = h0 + N;
  uint8_t *h1 = d1 + N;

  if (SEGENV.call == 0 || hdr->w != cols || hdr->h != rows) {
    hdr->w = cols;
    hdr->h = rows;
    hdr->tick = 0;
    memset(d0, 0, (size_t)N * 2);
  }
  hdr->tick++;

  const uint32_t now = strip.now;
  const uint8_t spd = 12 + (SEGMENT.speed >> 3);
  const uint8_t t = (uint8_t)((now * spd) >> 8);
  const uint8_t swirlGain = 32 + (SEGMENT.intensity >> 1); // 涡旋卷吸强度
  const uint8_t decay = 240 + (SEGMENT.custom1 >> 5);      // 烟雾消散留存率 240..247

  // 1) 在柱底与中下部注入 2 股旋转彩色热羽流（按列数百分比定位）
  uint16_t srcA = (uint16_t)(((uint32_t)t * cols) >> 8) % cols;
  uint16_t srcB = (srcA + (cols >> 1)) % cols;
  uint16_t botY = rows - 1;
  uint16_t botY2 = (rows > 2) ? (rows - 2) : botY;

  d0[(uint32_t)botY * cols + srcA] = 255;
  h0[(uint32_t)botY * cols + srcA] = (uint8_t)(t);
  d0[(uint32_t)botY2 * cols + srcA] = qadd8(d0[(uint32_t)botY2 * cols + srcA], 200);
  h0[(uint32_t)botY2 * cols + srcA] = (uint8_t)(t + 16);

  d0[(uint32_t)botY * cols + srcB] = 255;
  h0[(uint32_t)botY * cols + srcB] = (uint8_t)(t + 128);
  d0[(uint32_t)botY2 * cols + srcB] = qadd8(d0[(uint32_t)botY2 * cols + srcB], 200);
  h0[(uint32_t)botY2 * cols + srcB] = (uint8_t)(t + 144);

  // 2) 半拉格朗日反向追踪平流（Q4 定点坐标 + 双线性插值，水平 x % cols 闭环）
  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 旋度涡旋速度场：vx 绕柱交替卷吸，vy 向上浮力并受涡旋调制
      int16_t vx = (cylSinS8((uint8_t)(posY * 2 + t)) * (int16_t)swirlGain) >> 10; // Q4 偏移
      int16_t vy = 10 + ((cylCosS8((uint8_t)(ax * 2 - t)) * (int16_t)swirlGain) >> 11);
      if (vy < 4) vy = 4;

      // 反向追踪上一帧源坐标 (Q4: 16 = 1 格)
      int16_t sx = ((int16_t)x << 4) - vx;
      int16_t sy = ((int16_t)y << 4) + vy; // y=0 在顶部，向上飘所以溯源到 y+vy

      int16_t xInt = sx >> 4;
      uint8_t fx = (uint8_t)(sx & 15);
      uint16_t x0 = cylWrapX(xInt, cols);
      uint16_t x1 = cylWrapX(xInt + 1, cols);

      int16_t yInt = sy >> 4;
      uint8_t fy = (uint8_t)(sy & 15);
      if (yInt < 0) { yInt = 0; fy = 0; }
      else if (yInt >= (int16_t)(rows - 1)) { yInt = (int16_t)(rows - 1); fy = 0; }
      uint16_t y0 = (uint16_t)yInt;
      uint16_t y1 = (y0 + 1 < rows) ? (y0 + 1) : y0;

      // 双线性采样密度
      uint32_t i00 = (uint32_t)y0 * cols + x0;
      uint32_t i10 = (uint32_t)y0 * cols + x1;
      uint32_t i01 = (uint32_t)y1 * cols + x0;
      uint32_t i11 = (uint32_t)y1 * cols + x1;

      uint16_t topD = (uint16_t)d0[i00] * (16 - fx) + (uint16_t)d0[i10] * fx;
      uint16_t botD = (uint16_t)d0[i01] * (16 - fx) + (uint16_t)d0[i11] * fx;
      uint8_t newD = (uint8_t)((topD * (16 - fy) + botD * fy) >> 8);
      newD = scale8(newD, decay);

      // 色相跟随高密度源点
      uint32_t domIdx = (d0[i00] >= d0[i10]) ? i00 : i10;
      if (d0[i01] > d0[domIdx]) domIdx = i01;
      if (d0[i11] > d0[domIdx]) domIdx = i11;

      uint32_t dst = (uint32_t)y * cols + x;
      d1[dst] = newD;
      h1[dst] = h0[domIdx];
    }
  }
  memcpy(d0, d1, (size_t)N);
  memcpy(h0, h1, (size_t)N);

  // 3) 着色渲染：霓虹极光烟雾色带
  const uint32_t c0 = 0x00E5FF, c1 = 0x7A2BFF, c2 = 0xFF2E93, c3 = 0xFF9F1C;
  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    const uint32_t rowOff = (uint32_t)y * cols;

    for (uint16_t x = 0; x < cols; x++) {
      uint8_t den = d0[rowOff + x];
      uint8_t hue = h0[rowOff + x];
      CRGB px(2, 4, 12);
      if (den > 6) {
        CRGB sc(cylColor(hue, lumiRamp4(c0, c1, c2, c3, hue)));
        sc.nscale8(den);
        cylAddColor(px, sc);
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_FLUID_SMOKE[] PROGMEM = "Cyl Fluid Smoke@Flow Speed,Vortex,Persistence;;!;2;sx=120,ix=170,c1=160";


// =============================================================================
// 【算力幻彩 · 3】107. 3D 莫比乌斯光环 (Cyl 3D Mobius)
//  实时 3D 空间旋转矩阵 + 柱面射线最近距投影 + 透视深度色散（近亮青金/远深紫），
//  在圆柱磨砂灯体内部呈现真正立体旋转的三维光环与空间轨道
// =============================================================================
void mode_cyl_3d_mobius(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint32_t now = strip.now;
  const uint8_t spd = 10 + (SEGMENT.speed >> 3);
  const uint8_t yaw   = (uint8_t)((now * spd) >> 8);
  const uint8_t pitch = (uint8_t)((now * (spd + 5)) >> 9);
  const uint8_t roll  = (uint8_t)((now * (spd + 9)) >> 10);

  const int16_t sy = cylSinS8(yaw),   cy = cylCosS8(yaw);
  const int16_t sp = cylSinS8(pitch), cp = cylCosS8(pitch);
  const int16_t sr = cylSinS8(roll),  cr = cylCosS8(roll);

  // 线宽与第二道正交环强度
  const uint8_t thick = 26 + (SEGMENT.intensity >> 3); // 26..57
  const bool dualRing = (SEGMENT.custom1 >= 80);

  const uint32_t cNearA = 0x00F5FF, cFarA = 0x6A1BFF;
  const uint32_t cNearB = 0xFFD166, cFarB = 0xFF2E93;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    // 柱面归一化 3D 高度 z ∈ [-110..+110]
    const int16_t pz = ((int16_t)posY - 128) * 110 / 128;

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ax = cylAngleX(x, cols);
      // 柱面上的 3D 单位圆坐标 (px, py, pz) ∈ [-127..+127]
      const int16_t px0 = cylCosS8(ax);
      const int16_t py0 = cylSinS8(ax);

      // 绕 Z 轴旋转 (yaw)
      int16_t x1 = (px0 * cy - py0 * sy) >> 7;
      int16_t y1 = (px0 * sy + py0 * cy) >> 7;
      int16_t z1 = pz;

      // 绕 X 轴旋转 (pitch)
      int16_t y2 = (y1 * cp - z1 * sp) >> 7;
      int16_t z2 = (y1 * sp + z1 * cp) >> 7;
      int16_t x2 = x1;

      // 绕 Y 轴旋转 (roll)
      int16_t x3 = (x2 * cr + z2 * sr) >> 7;
      int16_t z3 = (-x2 * sr + z2 * cr) >> 7;
      int16_t y3 = y2;

      CRGB px(2, 3, 12);

      // 环 A：旋转后的赤道平面 (z3 ≈ 0) + 莫比乌斯扭转调制
      int16_t twistA = (cylSinS8((uint8_t)(ax + yaw)) * 18) >> 7;
      int16_t dA = z3 + twistA;
      if (dA < 0) dA = -dA;
      if (dA < thick) {
        uint8_t g = (uint8_t)(255 - ((uint16_t)dA * 255U) / thick);
        g = scale8(g, g);
        // 深度透视：根据 y3 (-127..+127) 决定近端高光与远端幽紫
        uint8_t depth = (uint8_t)(y3 + 128);
        CRGB cA(cylColor(depth, color_blend(cFarA, cNearA, depth)));
        cA.nscale8(scale8(g, 110 + (depth >> 1)));
        cylAddColor(px, cA);
      }

      // 环 B：正交旋转平面 (x3 ≈ 0)
      if (dualRing) {
        int16_t dB = x3;
        if (dB < 0) dB = -dB;
        if (dB < thick) {
          uint8_t g = (uint8_t)(255 - ((uint16_t)dB * 255U) / thick);
          g = scale8(g, g);
          uint8_t depth = (uint8_t)(z3 + 128);
          CRGB cB(cylColor((uint8_t)(depth + 96), color_blend(cFarB, cNearB, depth)));
          cB.nscale8(scale8(g, 95 + (depth >> 1)));
          cylAddColor(px, cB);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_3D_MOBIUS[] PROGMEM = "Cyl 3D Mobius@3D Spin,Ribbon Width,Dual Ring;;!;2;sx=105,ix=140,c1=180";


// =============================================================================
// 【算力律动 · 4】108. 柱面水波干涉 (Cyl Wave PDE)
//  真正的 2D 圆柱面波动方程偏微分方程实时解算！
//  低音鼓点在随机柱面点“投入石子”，水波绕圆柱 360° 传播、在背面碰撞叠加形成真实干涉条纹
// =============================================================================
void mode_cyl_wave_pde(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  const uint32_t N = (uint32_t)cols * rows;
  if (N > 1024) return;

  struct WaveHdr {
    uint16_t w, h;
    uint8_t  cur;
    uint8_t  dropCool;
    uint8_t  hueBase;
  };
  // 双缓冲有符号 int16_t 高度场，G01 17×21 仅占约 1.4KB
  const size_t bytes = sizeof(WaveHdr) + (size_t)N * sizeof(int16_t) * 2;
  if (!SEGENV.allocateData(bytes)) FX_FALLBACK_STATIC;

  WaveHdr *hdr = reinterpret_cast<WaveHdr*>(SEGENV.data);
  int16_t *bufA = reinterpret_cast<int16_t*>(SEGENV.data + sizeof(WaveHdr));
  int16_t *bufB = bufA + N;

  if (SEGENV.call == 0 || hdr->w != cols || hdr->h != rows) {
    hdr->w = cols;
    hdr->h = rows;
    hdr->cur = 0;
    hdr->dropCool = 0;
    hdr->hueBase = 0;
    memset(bufA, 0, (size_t)N * sizeof(int16_t) * 2);
  }

  int16_t *prev = hdr->cur ? bufB : bufA;
  int16_t *curr = hdr->cur ? bufA : bufB;

  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);

  if (hdr->dropCool > 0) hdr->dropCool--;

  // 触发石子落水：有音频时随低音节拍/大能量激发；静音时定时自主滴落水珠
  bool triggerDrop = false;
  int16_t dropAmp = 2200;
  if (hasAudio) {
    if ((peak || bass > 140) && hdr->dropCool == 0) {
      triggerDrop = true;
      dropAmp = 1800 + ((int16_t)bass << 3);
      hdr->dropCool = 4;
    }
  } else if (hdr->dropCool == 0) {
    triggerDrop = true;
    dropAmp = 2400;
    hdr->dropCool = (uint8_t)(16 - (SEGMENT.speed >> 5));
  }

  if (triggerDrop) {
    uint16_t dx = prng.random8((uint8_t)cols);
    uint16_t dy = (rows > 4) ? (uint16_t)(2 + prng.random8((uint8_t)(rows - 4))) : (uint16_t)(rows / 2);
    curr[(uint32_t)dy * cols + dx] = dropAmp;
    // 十字微扩让 9 列窄柱也有圆润波源
    curr[(uint32_t)dy * cols + cylWrapX((int16_t)dx - 1, cols)] = dropAmp >> 1;
    curr[(uint32_t)dy * cols + cylWrapX((int16_t)dx + 1, cols)] = dropAmp >> 1;
    hdr->hueBase += 19;
  }

  // 阻尼系数（custom1 越大，波纹回荡越久）
  const uint8_t dampShift = (SEGMENT.custom1 > 160) ? 5 : ((SEGMENT.custom1 > 80) ? 4 : 3);

  // 解算 2D 圆柱波动方程：next = (L + R + U + D)/2 - prev，水平 x % cols 闭环！
  for (uint16_t y = 0; y < rows; y++) {
    const uint16_t yU = (y > 0) ? (y - 1) : 0;
    const uint16_t yD = (y + 1 < rows) ? (y + 1) : (rows - 1);
    const uint32_t rC = (uint32_t)y * cols;
    const uint32_t rU = (uint32_t)yU * cols;
    const uint32_t rD = (uint32_t)yD * cols;

    for (uint16_t x = 0; x < cols; x++) {
      const uint16_t xL = (x == 0) ? (cols - 1) : (x - 1);
      const uint16_t xR = (x + 1 == cols) ? 0 : (x + 1);
      const uint32_t idx = rC + x;

      int32_t sum4 = (int32_t)curr[rC + xL] + curr[rC + xR] + curr[rU + x] + curr[rD + x];
      int32_t next = (sum4 >> 1) - prev[idx];
      next -= (next >> dampShift);
      if (next > 4096) next = 4096;
      else if (next < -4096) next = -4096;
      prev[idx] = (int16_t)next;
    }
  }
  hdr->cur ^= 1;
  int16_t *disp = hdr->cur ? bufA : bufB;

  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  const uint32_t cDeep = 0x03102C, cWave = 0x00C8FF, cCrest = 0xE0FFFF, cTrough = 0x5B2EFF;

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    const uint32_t rC = (uint32_t)y * cols;

    for (uint16_t x = 0; x < cols; x++) {
      int16_t h = disp[rC + x];
      CRGB px(cDeep);
      if (h > 20) {
        uint16_t mag = (uint16_t)((int32_t)h * sens / 1600);
        uint8_t b = (mag > 255) ? 255 : (uint8_t)mag;
        CRGB wc(cylColor((uint8_t)(hdr->hueBase + (b >> 1)), color_blend(cWave, cCrest, b)));
        wc.nscale8(b);
        cylAddColor(px, wc);
      } else if (h < -20) {
        uint16_t mag = (uint16_t)((int32_t)(-h) * sens / 1800);
        uint8_t b = (mag > 255) ? 255 : (uint8_t)mag;
        CRGB tc(cylColor((uint8_t)(hdr->hueBase + 128), cTrough));
        tc.nscale8(scale8(b, 190));
        cylAddColor(px, tc);
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_WAVE_PDE[] PROGMEM = "Cyl Wave PDE@Drop Rate,Sensitivity,Resonance;;!;2f;sx=120,ix=185,c1=170";


// =============================================================================
// 【算力律动 · 5】109. 磁流体尖峰 (Cyl Ferrofluid)
//  致敬磁流体音箱美学：每列独立 1D 弹簧-阻尼动力学模型并与左右相邻列 (x±1)%cols 耦合，
//  低中频脉冲激发出银黑液态金属质感尖峰与镜面蓝青边缘反光
// =============================================================================
void mode_cyl_ferrofluid(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;

  const uint16_t activeCols = (cols <= 64) ? cols : 64;
  struct FerroCol {
    int16_t height; // Q4 归一化高度 (0..255<<4)
    int16_t vel;    // Q4 速度
  };
  struct FerroHdr { uint16_t w; uint8_t tick; };
  const size_t bytes = sizeof(FerroHdr) + (size_t)activeCols * sizeof(FerroCol);
  if (!SEGENV.allocateData(bytes)) FX_FALLBACK_STATIC;

  FerroHdr *hdr = reinterpret_cast<FerroHdr*>(SEGENV.data);
  FerroCol *fc = reinterpret_cast<FerroCol*>(SEGENV.data + sizeof(FerroHdr));

  if (SEGENV.call == 0 || hdr->w != activeCols) {
    hdr->w = activeCols;
    hdr->tick = 0;
    for (uint16_t x = 0; x < activeCols; x++) {
      fc[x].height = 96 << 4;
      fc[x].vel = 0;
    }
  }
  hdr->tick++;

  const uint32_t now = strip.now;
  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 68 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 78 + (cos8_t((uint8_t)(now >> 4)) >> 2);
    high = 52 + (sin8_t((uint8_t)(now >> 2)) >> 3);
  }
  const uint8_t sens = 128 + (SEGMENT.intensity >> 1);
  bass = qadd8(scale8(bass, sens), bass >> 4);
  mid  = qadd8(scale8(mid,  sens), mid  >> 4);

  const uint8_t rot = (uint8_t)((now * (10 + (SEGMENT.speed >> 3))) >> 8);
  const bool chromeGold = (SEGMENT.custom1 >= 128);

  // 1) 更新弹簧-阻尼耦合动力学（水平闭环耦合）
  for (uint16_t x = 0; x < activeCols; x++) {
    uint8_t ax = cylAngleX(x, activeCols);
    // 磁场多极尖峰目标高度（3 极或 4 极磁铁旋转）
    uint8_t magLobe = sin8_t((uint8_t)(ax * 3 + rot));
    uint8_t magLobe2 = cos8_t((uint8_t)(ax * 5 - (rot >> 1)));
    int16_t target = (int16_t)(56 + scale8(bass, 85) + scale8(magLobe, (uint8_t)(30 + (mid >> 2))) + (magLobe2 >> 4)) << 4;
    if (peak && magLobe > 180) fc[x].vel += 260; // 节拍瞬态磁吸爆发

    uint16_t lx = (x == 0) ? (activeCols - 1) : (x - 1);
    uint16_t rx = (x + 1 == activeCols) ? 0 : (x + 1);
    int16_t neighborAvg = (fc[lx].height + fc[rx].height) >> 1;

    // 弹簧恢复力 + 邻列张力耦合 + 粘性阻尼
    int16_t force = ((target - fc[x].height) >> 3) + ((neighborAvg - fc[x].height) >> 2);
    fc[x].vel = (int16_t)(((int32_t)(fc[x].vel + force) * 210) >> 8);
    fc[x].height += fc[x].vel;
    if (fc[x].height < (20 << 4)) { fc[x].height = 20 << 4; fc[x].vel = 0; }
    if (fc[x].height > (248 << 4)) { fc[x].height = 248 << 4; fc[x].vel = -(fc[x].vel >> 1); }
  }

  // 液态金属配色：深曜石黑体 + 亮银白高光脊 + 冰蓝/香槟金磁场辉光
  const uint32_t cMetalBody = chromeGold ? 0x261B10 : 0x101C30;
  const uint32_t cRim       = chromeGold ? 0xFFD980 : 0x70E8FF;
  const uint32_t cSpec      = 0xFFFFFF;
  const uint32_t cAura      = chromeGold ? 0xFF7B29 : 0x3A6BFF;

  // 2) 渲染金属磁流体轮廓与液面镜面反光
  for (uint16_t x = 0; x < cols; x++) {
    uint16_t cx = cylWrapX((int16_t)x, activeCols);
    uint8_t topH = (uint8_t)(fc[cx].height >> 4);
    int16_t velAbs = fc[cx].vel < 0 ? -fc[cx].vel : fc[cx].vel;
    uint8_t energy = (velAbs > 255) ? 255 : (uint8_t)velAbs;

    for (uint16_t y = 0; y < rows; y++) {
      const uint8_t posY = cylPosY(y, rows);
      const uint8_t guard = lumiGuard(posY);
      CRGB px(2, 3, 8);

      if (posY <= topH) {
        uint8_t distTop = topH - posY;
        if (distTop < 26) {
          // 液态金属表面锐利反光壳（越接近尖峰顶端越呈高光银白）
          uint8_t k = (uint8_t)(255 - ((uint16_t)distTop * 255U) / 26U);
          uint8_t k2 = scale8(k, k);
          CRGB rim(cylColor((uint8_t)(posY + 40), color_blend(cRim, cSpec, k2)));
          rim.nscale8(qadd8(k, energy >> 2));
          px = rim;
        } else {
          // 内部深邃液态黑金属质感 + 微微磁场光泽
          CRGB body(cylColor(posY, cMetalBody));
          body.nscale8(120 + (posY >> 1));
          px = body;
        }
      } else {
        // 尖峰上方柔和电磁光晕
        uint8_t above = posY - topH;
        if (above < 48) {
          uint8_t g = (uint8_t)(255 - ((uint16_t)above * 255U) / 48U);
          CRGB ac(cylColor(180, cAura));
          ac.nscale8(scale8(scale8(g, g), qadd8(70, high)));
          cylAddColor(px, ac);
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_FERROFLUID[] PROGMEM = "Cyl Ferrofluid@Magnet Spin,Sensitivity,Metal;;!;2f;sx=115,ix=185,c1=40";


// =============================================================================
// 【算力律动 · 6】110. 粒子引力奇点 (Cyl Gravity Well)
//  真正的 16 粒子柱面 N-Body 引力轨道仿真 + 磷光余辉场！
//  双引力奇点在圆柱面游弋，低音鼓点触发引力反转弹射，粒子拖出 360° 流星轨道
// =============================================================================
void mode_cyl_gravity_well(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  const uint32_t N = (uint32_t)cols * rows;
  if (N > 1024) return;

  static const uint8_t kNumP = 16;
  struct Particle {
    int16_t x, y;   // Q4 归一化坐标 (0..255<<4)
    int16_t vx, vy; // Q4 速度
    uint8_t hue;
  };
  struct GravHdr {
    uint16_t w, h;
    Particle p[kNumP];
  };
  // 粒子状态 + 3 字节 RGB 磷光余辉缓冲（G01 17×21 仅占约 1.2KB）
  const size_t bytes = sizeof(GravHdr) + (size_t)N * 3;
  if (!SEGENV.allocateData(bytes)) FX_FALLBACK_STATIC;

  GravHdr *hdr = reinterpret_cast<GravHdr*>(SEGENV.data);
  uint8_t *trail = SEGENV.data + sizeof(GravHdr);

  if (SEGENV.call == 0 || hdr->w != cols || hdr->h != rows) {
    hdr->w = cols;
    hdr->h = rows;
    memset(trail, 0, (size_t)N * 3);
    for (uint8_t i = 0; i < kNumP; i++) {
      hdr->p[i].x = (int16_t)prng.random8() << 4;
      hdr->p[i].y = (int16_t)(32 + prng.random8(192)) << 4;
      hdr->p[i].vx = (int16_t)(prng.random8(64)) - 32;
      hdr->p[i].vy = (int16_t)(prng.random8(64)) - 32;
      hdr->p[i].hue = (uint8_t)(i * 16);
    }
  }

  const uint32_t now = strip.now;
  uint8_t bass, mid, high, peak;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  if (!hasAudio) {
    bass = 70 + (sin8_t((uint8_t)(now >> 3)) >> 2);
    mid  = 80 + (cos8_t((uint8_t)(now >> 4)) >> 2);
    high = 50 + (sin8_t((uint8_t)(now >> 2)) >> 3);
  }

  // 余辉衰减（custom1 控制拖尾长度）
  const uint8_t fade = 195 + (SEGMENT.custom1 >> 3); // 195..226
  for (uint32_t i = 0; i < N * 3; i++) {
    trail[i] = scale8(trail[i], fade);
  }

  // 双移动引力奇点位置 (0..255)
  const uint8_t t = (uint8_t)((now * (10 + (SEGMENT.speed >> 3))) >> 8);
  const int16_t wellX = (int16_t)t;
  const int16_t wellY = 128 + (cylSinS8((uint8_t)(t * 2)) >> 1);
  const int16_t gSign = (peak || bass > 195) ? -2 : 1; // 强低音触发瞬间反引力弹射！

  // 1) 更新 16 颗粒子的柱面牛顿引力轨道
  for (uint8_t i = 0; i < kNumP; i++) {
    Particle &p = hdr->p[i];
    int16_t px8 = (p.x >> 4) & 0xFF;
    int16_t py8 = p.y >> 4;

    // 柱面最短水平向量 dx ∈ [-128..+127]
    int16_t dx = wellX - px8;
    if (dx > 128) dx -= 256;
    else if (dx < -128) dx += 256;
    int16_t dy = wellY - py8;

    int32_t d2 = (int32_t)dx * dx + (int32_t)dy * dy + 280;
    int16_t ax = (int16_t)((gSign * (int32_t)dx * (210 + SEGMENT.intensity + bass * 2)) / d2);
    int16_t ay = (int16_t)((gSign * (int32_t)dy * (210 + SEGMENT.intensity + bass * 2)) / d2);

    // 切向轨道加速度 + 限速阻尼（防止粒子坍缩停滞）
    p.vx = (int16_t)(((int32_t)(p.vx + ax + (dy > 0 ? 3 : -3)) * 246) >> 8);
    p.vy = (int16_t)(((int32_t)(p.vy + ay) * 246) >> 8);

    if (p.vx > 96) p.vx = 96; else if (p.vx < -96) p.vx = -96;
    if (p.vy > 96) p.vy = 96; else if (p.vy < -96) p.vy = -96;

    p.x = (int16_t)((p.x + p.vx) & 0x0FFF); // 0..4095 绕柱无缝闭环！
    p.y += p.vy;
    if (p.y < (8 << 4))   { p.y = (8 << 4);   p.vy = -p.vy; }
    if (p.y > (247 << 4)) { p.y = (247 << 4); p.vy = -p.vy; }

    // 映射至当前分辨率像素坐标并写入磷光余辉场
    uint16_t gx = (uint16_t)(((uint32_t)((p.x >> 4) & 0xFF) * cols) >> 8) % cols;
    uint8_t posY = (uint8_t)(p.y >> 4);
    uint16_t gy = (uint16_t)(rows - 1) - (uint16_t)(((uint32_t)posY * (rows - 1)) / 255U);

    uint8_t cIdx = (uint8_t)(p.hue + (t >> 1));
    CRGB pc(cylColor(cIdx, lumiRamp4(0x00F5FF, 0x8A3FFC, 0xFF2E93, 0xFFD166, cIdx)));
    if (high > 110 && d2 < 900) {
      pc = CRGB(color_blend(((uint32_t)pc.r << 16) | ((uint32_t)pc.g << 8) | pc.b, 0xFFFFFF, 128));
    }

    uint32_t idx = ((uint32_t)gy * cols + gx) * 3;
    trail[idx + 0] = qadd8(trail[idx + 0], pc.r);
    trail[idx + 1] = qadd8(trail[idx + 1], pc.g);
    trail[idx + 2] = qadd8(trail[idx + 2], pc.b);
  }

  // 2) 输出余辉场 + 微弱引力奇点核心光晕
  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t posY = cylPosY(y, rows);
    const uint8_t guard = lumiGuard(posY);
    for (uint16_t x = 0; x < cols; x++) {
      uint32_t idx = ((uint32_t)y * cols + x) * 3;
      CRGB px(trail[idx], trail[idx + 1], trail[idx + 2]);
      // 奇点微弱呼吸核
      uint8_t dwx = lumiWrapD(cylAngleX(x, cols), (uint8_t)wellX);
      int16_t dwy = (int16_t)posY - wellY;
      if (dwy < 0) dwy = -dwy;
      if (dwx < 24 && dwy < 24) {
        uint8_t core = (uint8_t)(255 - ((uint16_t)(dwx + dwy) * 255U) / 48U);
        CRGB wc(120, 180, 255);
        wc.nscale8(scale8(scale8(core, core), qadd8(60, mid >> 1)));
        cylAddColor(px, wc);
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_GRAVITY_WELL[] PROGMEM = "Cyl Gravity Well@Orbit Speed,Gravity,Trails;;!;2f;sx=120,ix=180,c1=180";

// =============================================================================
// 爆款趋势与全场景圆柱灯效系列（12 款，FX ID 111..122）
// 分类：
//   · 居家治愈与自然爆款（5 款）：111 萤火虫同步 / 112 樱吹雪·积雪 / 113 深海发光水母 / 114 冰霜结晶 / 115 欧泊珠光·暖阳
//   · 趣味物理与创意视觉（4 款）：116 香槟气泡塔 / 117 流体颜料倾倒 / 118 360°俄罗斯方块 / 119 柱面分叉闪电
//   · 音乐律动与实用双面（3 款）：120 蒲公英音浪 / 121 声控颜料泼溅 / 122 靠墙双面洗墙模式
//
// 特性：
//   - 100% 纯整数/定点数运算（适配 ESP32-C3 无硬件 FPU），高帧率流畅渲染
//   - 100% 行列百分比坐标 + 360° 环向闭环（x % SEG_W），同一份代码通吃 G01 (17×21) / C01 (9×23)
// =============================================================================

static inline uint8_t cylFastHash8(uint16_t v) {
  v ^= v >> 7;
  v = (uint16_t)(v * 2053u + 13849u);
  return (uint8_t)(v ^ (v >> 8));
}

static inline uint8_t cylSub8(uint8_t a, uint8_t b) {
  return (a > b) ? (uint8_t)(a - b) : 0u;
}

static inline CRGB cylBlendRGB(const CRGB &a, const CRGB &b, uint8_t t) {
  uint16_t inv = (uint16_t)(255u - t);
  return CRGB(
    (uint8_t)(((uint16_t)a.r * inv + (uint16_t)b.r * t) >> 8),
    (uint8_t)(((uint16_t)a.g * inv + (uint16_t)b.g * t) >> 8),
    (uint8_t)(((uint16_t)a.b * inv + (uint16_t)b.b * t) >> 8)
  );
}

static inline CRGB cylHsvRGB(uint8_t h, uint8_t s, uint8_t v) {
  uint8_t reg = (uint8_t)(h / 43u);
  uint8_t rem = (uint8_t)((h - reg * 43u) * 6u);
  uint8_t p = (uint8_t)(((uint16_t)v * (255u - s)) >> 8);
  uint8_t q = (uint8_t)(((uint16_t)v * (255u - (((uint16_t)s * rem) >> 8))) >> 8);
  uint8_t t = (uint8_t)(((uint16_t)v * (255u - (((uint16_t)s * (255u - rem)) >> 8))) >> 8);
  switch (reg) {
    case 0:  return CRGB(v, t, p);
    case 1:  return CRGB(q, v, p);
    case 2:  return CRGB(p, v, t);
    case 3:  return CRGB(p, q, v);
    case 4:  return CRGB(t, p, v);
    default: return CRGB(v, p, q);
  }
}

// =============================================================================
// 【居家治愈 · 1】111. 仲夏萤火虫同步闪烁 (Cyl Firefly Sync)
//  Kuramoto 耦合振子萤火虫群：12 只暖金萤火虫在 360° 柱面上柔和漫游，
//  互相靠近时相位耦合、逐渐同步呼吸闪烁
// =============================================================================
void mode_cyl_firefly_sync(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  static const uint8_t kCount = 12;
  struct FireflyState {
    uint16_t x[kCount];   // 0..65535 (0..255.996 wrap angle)
    uint16_t y[kCount];   // 0..65535 (0..255.996 height)
    int16_t  vx[kCount];
    int16_t  vy[kCount];
    uint16_t phi[kCount]; // oscillator phase 0..65535
    uint16_t omg[kCount]; // natural frequency
    uint8_t  init;
  };
  if (!SEGENV.allocateData(sizeof(FireflyState))) { FX_FALLBACK_STATIC; }
  FireflyState *st = reinterpret_cast<FireflyState*>(SEGENV.data);

  if (SEGENV.call == 0 || st->init != 0xA5) {
    for (uint8_t i = 0; i < kCount; i++) {
      st->x[i]   = (uint16_t)(i * 5461u + cylFastHash8(i * 19u) * 16u);
      st->y[i]   = (uint16_t)(5000u + (uint16_t)cylFastHash8(i * 37u + 7u) * 215u);
      st->vx[i]  = (int16_t)((int16_t)cylFastHash8(i * 53u) - 128);
      st->vy[i]  = (int16_t)(((int16_t)cylFastHash8(i * 71u) - 128) >> 1);
      st->phi[i] = (uint16_t)(cylFastHash8(i * 97u) * 257u);
      st->omg[i] = (uint16_t)(380u + (cylFastHash8(i * 113u) & 0x7Fu) * 2u);
    }
    st->init = 0xA5;
  }

  const uint8_t driftSpd = (uint8_t)(2 + (SEGMENT.speed >> 5));
  const uint8_t coupling = SEGMENT.intensity; // 0..255 sync strength
  const uint8_t theme    = SEGMENT.custom1;   // 0..84 forest gold, 85..169 cyan biolum, 170..255 sakura warm
  const uint32_t now     = strip.now;

  // Update positions & Kuramoto phase coupling
  for (uint8_t i = 0; i < kCount; i++) {
    int16_t ax = (cylSinS8((uint8_t)((now >> 6) + i * 41u)) * driftSpd) >> 5;
    int16_t ay = (cylCosS8((uint8_t)((now >> 7) + i * 29u)) * driftSpd) >> 6;
    st->vx[i] = (int16_t)((st->vx[i] * 15) / 16 + ax);
    st->vy[i] = (int16_t)((st->vy[i] * 15) / 16 + ay);
    st->x[i]  = (uint16_t)(st->x[i] + (int32_t)st->vx[i] * 2);
    int32_t ny = (int32_t)st->y[i] + (int32_t)st->vy[i] * 2;
    if (ny < 3500)  { ny = 3500;  st->vy[i] = -st->vy[i]; }
    if (ny > 62000) { ny = 62000; st->vy[i] = -st->vy[i]; }
    st->y[i] = (uint16_t)ny;

    // Kuramoto coupling with nearby fireflies
    int32_t pull = 0;
    const uint8_t xi = (uint8_t)(st->x[i] >> 8);
    const uint8_t yi = (uint8_t)(st->y[i] >> 8);
    for (uint8_t j = 0; j < kCount; j++) {
      if (j == i) continue;
      uint8_t dx = lumiWrapD(xi, (uint8_t)(st->x[j] >> 8));
      uint8_t dy = (uint8_t)abs((int)yi - (int)(st->y[j] >> 8));
      if (dx < 52 && dy < 64) {
        uint8_t dphi = (uint8_t)((uint16_t)(st->phi[j] - st->phi[i]) >> 8);
        pull += cylSinS8(dphi);
      }
    }
    int32_t dStep = (int32_t)st->omg[i] + ((pull * (int32_t)coupling) >> 8);
    if (dStep < 120) dStep = 120;
    if (dStep > 1400) dStep = 1400;
    st->phi[i] = (uint16_t)(st->phi[i] + (uint16_t)dStep);
  }

  CRGB bgBot, bgTop, glowCore, glowHalo;
  if (theme < 85) {
    bgBot = CRGB(4, 18, 12);   bgTop = CRGB(2, 8, 24);
    glowCore = CRGB(255, 240, 120); glowHalo = CRGB(175, 210, 28);
  } else if (theme < 170) {
    bgBot = CRGB(1, 8, 16);    bgTop = CRGB(3, 3, 18);
    glowCore = CRGB(160, 255, 245); glowHalo = CRGB(24, 185, 220);
  } else {
    bgBot = CRGB(12, 4, 10);   bgTop = CRGB(4, 3, 14);
    glowCore = CRGB(255, 220, 185); glowHalo = CRGB(245, 115, 145);
  }

  const uint8_t radAng = cylMinAngW(cols, 38);
  const uint8_t radY   = 38;
  const uint8_t guard  = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    CRGB bg = cylBlendRGB(bgBot, bgTop, yp);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      CRGB px = bg;
      for (uint8_t i = 0; i < kCount; i++) {
        uint8_t ph = (uint8_t)(st->phi[i] >> 8);
        uint8_t s  = sin8_t(ph);
        // Smooth pulse: bright during crest of sine wave
        uint8_t pulse = (s > 80) ? (uint8_t)(60u + (((uint16_t)(s - 80) * 195u) / 175u)) : 45;
        if (pulse < 6) continue;

        uint8_t dx = lumiWrapD(ang, (uint8_t)(st->x[i] >> 8));
        uint8_t dy = (uint8_t)abs((int)yp - (int)(st->y[i] >> 8));
        if (dx >= radAng || dy >= radY) continue;

        uint16_t d2 = ((uint16_t)dx * 255u / radAng);
        uint16_t e2 = ((uint16_t)dy * 255u / radY);
        uint16_t r2 = (d2 * d2 + e2 * e2) >> 8;
        if (r2 >= 255) continue;
        uint8_t falloff = (uint8_t)(255 - r2);
        falloff = scale8(falloff, falloff);
        uint8_t bri = scale8(falloff, pulse);
        CRGB fc = cylBlendRGB(glowHalo, glowCore, falloff);
        fc.nscale8(bri);
        cylAddColor(px, fc);
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_FIREFLY_SYNC[] PROGMEM = "Cyl Firefly Sync@Drift Speed,Sync Strength,Theme;;!;2;sx=90,ix=185,c1=30";


// =============================================================================
// 【居家治愈 · 2】112. 樱吹雪 / 暴风积雪 (Cyl Petal Snow)
//  3 层景深花瓣/雪花在 360° 环绕阵风中螺旋飘落，底部缓慢堆积变厚，
//  积满后阵风卷起重新飘散（c1 切换樱花/冬雪/秋枫）
// =============================================================================
void mode_cyl_petal_snow(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  static const uint8_t kFlakes = 20;
  static const uint8_t kBins   = 16; // circular drift bins around 360°
  struct SnowState {
    uint16_t x[kFlakes];
    uint16_t y[kFlakes];
    uint8_t  layer[kFlakes]; // 0=far, 1=mid, 2=near
    uint8_t  drift[kBins];   // 0..95 accumulated height
    uint8_t  gustTimer;
    uint8_t  init;
  };
  if (!SEGENV.allocateData(sizeof(SnowState))) { FX_FALLBACK_STATIC; }
  SnowState *st = reinterpret_cast<SnowState*>(SEGENV.data);

  if (SEGENV.call == 0 || st->init != 0xB6) {
    for (uint8_t i = 0; i < kFlakes; i++) {
      st->x[i]     = (uint16_t)(cylFastHash8(i * 23u + 1u) * 257u);
      st->y[i]     = (uint16_t)(cylFastHash8(i * 41u + 9u) * 257u);
      st->layer[i] = i % 3;
    }
    for (uint8_t b = 0; b < kBins; b++) st->drift[b] = 18;
    st->gustTimer = 0;
    st->init = 0xB6;
  }

  const uint8_t fallBase = (uint8_t)(160 + (SEGMENT.speed * 3));
  const uint8_t windAmt  = SEGMENT.intensity;
  const uint8_t season   = SEGMENT.custom1; // 0..84 Sakura, 85..169 Snow, 170..255 Autumn
  const uint32_t now     = strip.now;

  // Check if drift is deep -> trigger sweeping gale
  uint16_t avgDrift = 0;
  for (uint8_t b = 0; b < kBins; b++) avgDrift += st->drift[b];
  avgDrift /= kBins;
  if (avgDrift > 72 && st->gustTimer == 0) st->gustTimer = 45;
  if (st->gustTimer > 0) {
    st->gustTimer--;
    for (uint8_t b = 0; b < kBins; b++) {
      if (st->drift[b] > 14) st->drift[b] = (uint8_t)(st->drift[b] - 2);
    }
  }

  // Smooth circular drift height
  uint8_t tmpDrift[kBins];
  for (uint8_t b = 0; b < kBins; b++) {
    uint8_t l = st->drift[(b + kBins - 1) % kBins];
    uint8_t r = st->drift[(b + 1) % kBins];
    tmpDrift[b] = (uint8_t)((st->drift[b] * 2u + l + r) >> 2);
  }
  for (uint8_t b = 0; b < kBins; b++) st->drift[b] = tmpDrift[b];

  const int16_t globalWind = (int16_t)((cylSinS8((uint8_t)(now >> 6)) * (int16_t)windAmt) >> 7)
                           + (st->gustTimer ? 380 : 90);

  for (uint8_t i = 0; i < kFlakes; i++) {
    uint8_t lyr = st->layer[i];
    int16_t vx = (int16_t)((globalWind * (int16_t)(lyr + 2)) >> 1)
               + cylSinS8((uint8_t)((now >> 5) + i * 37u)) * 2;
    int32_t vy = (st->gustTimer > 15)
               ? (int32_t)(180 + lyr * 120) // gale blows flakes upward!
               : -(int32_t)((fallBase * (lyr + 2)) >> 2);

    st->x[i] = (uint16_t)(st->x[i] + vx);
    int32_t ny = (int32_t)st->y[i] + vy;
    uint8_t bin = (uint8_t)((st->x[i] >> 12) & 0x0F);
    uint16_t floorY = (uint16_t)st->drift[bin] * 256u;

    if (ny <= (int32_t)floorY) {
      if (st->drift[bin] < 88 && st->gustTimer == 0) st->drift[bin] = (uint8_t)(st->drift[bin] + 2);
      st->y[i] = (uint16_t)(62000u + (cylFastHash8((uint16_t)(now + i * 17u)) & 0x0Fu) * 200u);
      st->x[i] = (uint16_t)(cylFastHash8((uint16_t)((now >> 2) + i * 53u)) * 257u);
    } else if (ny >= 65535) {
      st->y[i] = 65000;
    } else {
      st->y[i] = (uint16_t)ny;
    }
  }

  CRGB bgBot, bgTop, driftCol, pNear, pFar;
  if (season < 85) {
    // Sakura Cherry Blossom night
    bgBot = CRGB(24, 8, 22);    bgTop = CRGB(10, 6, 26);
    driftCol = CRGB(235, 130, 175);
    pNear = CRGB(255, 200, 225); pFar = CRGB(210, 85, 145);
  } else if (season < 170) {
    // Winter Snowdrift
    bgBot = CRGB(6, 16, 36);    bgTop = CRGB(2, 6, 22);
    driftCol = CRGB(185, 220, 255);
    pNear = CRGB(245, 252, 255); pFar = CRGB(110, 175, 240);
  } else {
    // Autumn Maple Leaves
    bgBot = CRGB(22, 8, 2);     bgTop = CRGB(8, 4, 14);
    driftCol = CRGB(225, 95, 18);
    pNear = CRGB(255, 175, 40); pFar = CRGB(210, 50, 12);
  }

  const uint8_t radAng = cylMinAngW(cols, 24);
  const uint8_t radY   = 22;
  const uint8_t guard  = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    CRGB bg = cylBlendRGB(bgBot, bgTop, yp);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      // Interpolate circular drift height
      uint8_t b0 = (uint8_t)(ang >> 4);
      uint8_t b1 = (uint8_t)((b0 + 1) & 0x0F);
      uint8_t frac = (uint8_t)((ang & 0x0F) << 4);
      uint8_t dH = (uint8_t)(((uint16_t)st->drift[b0] * (255u - frac) + (uint16_t)st->drift[b1] * frac) >> 8);

      CRGB px = bg;
      if (yp <= dH) {
        uint8_t surf = (yp + 12 >= dH) ? 255 : (uint8_t)(165 + (yp * 80u) / (dH + 1u));
        px = driftCol;
        px.nscale8(surf);
      } else if (yp < dH + 16) {
        uint8_t blend = (uint8_t)((dH + 16 - yp) * 12);
        px = cylBlendRGB(bg, driftCol, blend);
      }

      for (uint8_t i = 0; i < kFlakes; i++) {
        uint8_t dx = lumiWrapD(ang, (uint8_t)(st->x[i] >> 8));
        uint8_t dy = (uint8_t)abs((int)yp - (int)(st->y[i] >> 8));
        if (dx >= radAng || dy >= radY) continue;
        uint8_t r = (uint8_t)((dx * 128u / radAng) + (dy * 128u / radY));
        if (r >= 180) continue;
        uint8_t fall = (uint8_t)(180 - r);
        uint8_t lyrBri = (st->layer[i] == 2) ? 255 : ((st->layer[i] == 1) ? 175 : 105);
        CRGB fc = cylBlendRGB(pFar, pNear, st->layer[i] * 127);
        fc.nscale8(scale8(fall, lyrBri));
        cylAddColor(px, fc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_PETAL_SNOW[] PROGMEM = "Cyl Petal Snow@Fall Speed,Wind Gust,Season;;!;2;sx=110,ix=150,c1=30";


// =============================================================================
// 【居家治愈 · 3】113. 深海发光水母 (Cyl Jellyfish)
//  3 只半透明深海发光水母在圆柱水缸内周期性舒张伞盖、拖曳摆动触须绕柱上浮
// =============================================================================
void mode_cyl_jellyfish(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  const uint32_t t    = (strip.now * (uint32_t)(28 + (SEGMENT.speed >> 1))) >> 10;
  const uint8_t pulseAmt = (uint8_t)(90 + (SEGMENT.intensity >> 1));
  const uint8_t palMode  = SEGMENT.custom1;
  const uint8_t guard    = lumiGuard(LUMI_MAXV);

  static const uint8_t kJellies = 3;
  uint8_t jx[kJellies], jy[kJellies], jPulse[kJellies], jHue[kJellies];
  for (uint8_t i = 0; i < kJellies; i++) {
    uint8_t cyc = (uint8_t)((t * (3u + i) / 2u) + i * 85u);
    uint8_t p   = sin8_t(cyc);
    // Upward thrust during contraction crest
    uint8_t swimY = (uint8_t)((t * (2u + (i & 1u)) / 3u) + i * 86u + (p >> 4));
    jx[i]     = (uint8_t)(i * 85u + (t / (3u + i)) + (cylSinS8((uint8_t)((t >> 1) + i * 64u)) >> 3));
    jy[i]     = swimY;
    jPulse[i] = p;
    jHue[i]   = (uint8_t)(palMode + i * 42u);
  }

  const uint8_t bellW = cylMinAngW(cols, 34);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    // Deep ocean vertical gradient with soft caustic shimmer at top
    CRGB bg = cylBlendRGB(CRGB(1, 5, 18), CRGB(4, 24, 48), yp);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      CRGB px = bg;

      // Subtle rising ocean caustics near top
      if (yp > 170) {
        uint8_t caust = sin8_t((uint8_t)(ang * 3u + (t >> 1))) ;
        caust = scale8(scale8(caust, caust), (uint8_t)(yp - 170));
        cylAddColor(px, CRGB(0, caust >> 2, caust >> 1));
      }

      for (uint8_t i = 0; i < kJellies; i++) {
        // Vertical distance with wraparound so jellyfish smoothly re-enter from bottom
        int16_t dy = (int16_t)yp - (int16_t)jy[i];
        if (dy > 128)  dy -= 256;
        if (dy < -128) dy += 256;

        // Bell radius breathes with pulse
        uint8_t curW = (uint8_t)(bellW - scale8(bellW >> 2, scale8(jPulse[i], pulseAmt)));
        uint8_t dx   = lumiWrapD(ang, jx[i]);

        CRGB bellCol, tentCol;
        if (palMode < 85) {
          bellCol = (i == 0) ? CRGB(70, 235, 255) : ((i == 1) ? CRGB(210, 110, 255) : CRGB(90, 255, 200));
          tentCol = (i == 0) ? CRGB(25, 130, 235) : ((i == 1) ? CRGB(145, 45, 220) : CRGB(35, 170, 175));
        } else if (palMode < 170) {
          bellCol = (i == 0) ? CRGB(255, 145, 210) : ((i == 1) ? CRGB(120, 215, 255) : CRGB(255, 195, 130));
          tentCol = (i == 0) ? CRGB(205, 55, 145)  : ((i == 1) ? CRGB(45, 125, 235)  : CRGB(220, 105, 55));
        } else {
          bellCol = cylHsvRGB(jHue[i], 165, 255);
          tentCol = cylHsvRGB((uint8_t)(jHue[i] + 24), 220, 210);
        }

        // 1) Translucent dome bell (dy in -6 .. +28)
        if (dy >= -6 && dy <= 28 && dx <= curW) {
          uint8_t ny = (uint8_t)((dy + 6) * 255u / 34u); // 0=rim, 255=apex
          uint8_t domeW = (uint8_t)(curW - scale8(curW, scale8(ny, ny) >> 1));
          if (domeW < 6) domeW = 6;
          if (dx <= domeW) {
            uint8_t edge = (uint8_t)(255u - (uint16_t)dx * 255u / domeW);
            // Bright bioluminescent rim + soft translucent dome interior
            uint8_t rimGlow = (ny < 64) ? (uint8_t)(255u - ny * 2u) : 130;
            uint8_t bri = scale8(edge, rimGlow);
            CRGB c = cylBlendRGB(tentCol, bellCol, qadd8(edge, 60));
            c.nscale8(bri);
            cylAddColor(px, c);
          }
        }

        // 2) Flowing trailing tentacles (dy in -68 .. -4)
        if (dy < -4 && dy >= -68) {
          uint8_t distDown = (uint8_t)(-dy - 4); // 0..64
          int8_t sway = (int8_t)(cylSinS8((uint8_t)(distDown * 4u - t * 3u + i * 71u)) >> 4);
          uint8_t tAng = (uint8_t)(jx[i] + sway);
          uint8_t tdx  = lumiWrapD(ang, tAng);
          // 3 delicate tentacle strands spaced within bell width
          uint8_t strandW = cylMinAngW(cols, 14);
          uint8_t tentBri = 0;
          if (tdx < strandW) {
            tentBri = (uint8_t)(255u - (uint16_t)tdx * 255u / strandW);
          } else {
            uint8_t sideOff = (uint8_t)(curW >> 1);
            uint8_t dL = lumiWrapD(ang, (uint8_t)(tAng - sideOff));
            uint8_t dR = lumiWrapD(ang, (uint8_t)(tAng + sideOff));
            uint8_t dS = (dL < dR) ? dL : dR;
            if (dS < strandW) tentBri = (uint8_t)(185u - (uint16_t)dS * 185u / strandW);
          }
          if (tentBri > 0) {
            uint8_t fade = (uint8_t)(255u - distDown * 4u);
            uint8_t shimmer = (uint8_t)(165u + (sin8_t((uint8_t)(distDown * 5u - t * 4u)) >> 2));
            CRGB tc = tentCol;
            tc.nscale8(scale8(scale8(tentBri, fade), shimmer));
            cylAddColor(px, tc);
          }
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_JELLYFISH[] PROGMEM = "Cyl Jellyfish@Swim Speed,Bell Pulse,Palette;;!;2;sx=85,ix=160,c1=30";


// =============================================================================
// 【居家治愈 · 4】114. 冰霜结晶与融化 (Cyl Hoarfrost)
//  程序化冰晶枝杈从柱底与柱顶双向蔓延生长，冻满后从边缘回暖融化并滴落融水
// =============================================================================
void mode_cyl_hoarfrost(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  const uint32_t n    = (uint32_t)cols * (uint32_t)rows;
  if (n == 0 || n > 1024) { FX_FALLBACK_STATIC; }

  // State: 4-byte header + frost[n] (0..255) + drops[8]
  const size_t need = 4 + n + 24;
  if (!SEGENV.allocateData(need)) { FX_FALLBACK_STATIC; }
  uint8_t *buf   = reinterpret_cast<uint8_t*>(SEGENV.data);
  uint8_t *frost = buf + 4;
  uint8_t *drops = buf + 4 + n; // 8 drops * 3 bytes (x_ang, y_pos, active)

  uint8_t &phase = buf[0]; // 0=freezing, 1=hold, 2=thawing
  uint8_t &timer = buf[1];
  uint8_t &seed  = buf[2];

  if (SEGENV.call == 0 || buf[3] != 0xC7) {
    memset(frost, 0, n);
    memset(drops, 0, 24);
    for (uint16_t x = 0; x < cols; x++) {
      if ((x % 3) == 0) {
        frost[x] = 220;                      // top cap seeds
        frost[(rows - 1) * cols + x] = 220;  // bottom cap seeds
      }
    }
    phase = 0;
    timer = 0;
    seed  = 17;
    buf[3] = 0xC7;
  }

  const uint8_t growRate = (uint8_t)(1 + (SEGMENT.speed >> 5));
  const uint8_t branchiness = SEGMENT.intensity;
  const uint8_t tone = SEGMENT.custom1;

  if (phase == 0) {
    // Organic dendritic crystal growth with 360° horizontal wrap
    uint32_t frozenCount = 0;
    for (uint8_t step = 0; step < growRate; step++) {
      seed = (uint8_t)(seed + 37);
      for (uint16_t y = 0; y < rows; y++) {
        for (uint16_t x = 0; x < cols; x++) {
          uint32_t idx = (uint32_t)y * cols + x;
          uint8_t v = frost[idx];
          if (v > 0) {
            if (v < 255) frost[idx] = qadd8(v, 10);
            if (v > 180) frozenCount++;
            continue;
          }
          // Count frozen neighbors (wrapped X)
          uint16_t xl = (x == 0) ? (cols - 1) : (x - 1);
          uint16_t xr = (x + 1 == cols) ? 0 : (x + 1);
          uint8_t nb = 0;
          if (frost[(uint32_t)y * cols + xl] > 110) nb++;
          if (frost[(uint32_t)y * cols + xr] > 110) nb++;
          if (y > 0 && frost[(uint32_t)(y - 1) * cols + x] > 110) nb += 2;
          if (y + 1 < rows && frost[(uint32_t)(y + 1) * cols + x] > 110) nb += 2;
          if (nb > 0) {
            uint8_t h = cylFastHash8((uint16_t)(idx * 29u + seed * 13u + strip.now));
            uint8_t thresh = (uint8_t)(242 - (nb * 8) - (branchiness >> 4));
            if (h > thresh) frost[idx] = 48;
          }
        }
      }
    }
    if (frozenCount >= (n * 82u) / 100u) {
      phase = 1;
      timer = 24;
    }
  } else if (phase == 1) {
    if (timer > 0) timer--;
    else phase = 2;
  } else {
    // Warm thaw from center outward + meltwater drops falling
    uint32_t rem = 0;
    for (uint16_t y = 0; y < rows; y++) {
      uint8_t distMid = (uint8_t)abs((int)cylPosY(y, rows) - 128);
      uint8_t melt = (uint8_t)(4 + ((128 - distMid) >> 4) + (growRate >> 1));
      for (uint16_t x = 0; x < cols; x++) {
        uint32_t idx = (uint32_t)y * cols + x;
        if (frost[idx] > 0) {
          frost[idx] = cylSub8(frost[idx], melt);
          if (frost[idx] > 10) rem++;
        }
      }
    }
    // Spawn & fall meltwater drops
    for (uint8_t d = 0; d < 8; d++) {
      uint8_t *dp = drops + d * 3;
      if (dp[2] == 0) {
        if ((cylFastHash8((uint16_t)(strip.now + d * 43u)) & 0x0F) == 0) {
          dp[0] = cylFastHash8((uint16_t)(strip.now + d * 97u));
          dp[1] = (uint8_t)(160 + (cylFastHash8(d * 31u) & 0x3Fu));
          dp[2] = 1;
        }
      } else {
        if (dp[1] <= 9) dp[2] = 0;
        else dp[1] = (uint8_t)(dp[1] - 9);
      }
    }
    if (rem < (n * 6u) / 100u) {
      memset(frost, 0, n);
      memset(drops, 0, 24);
      for (uint16_t x = 0; x < cols; x++) {
        if ((x % 3) == (seed % 3)) {
          frost[x] = 220;
          frost[(rows - 1) * cols + x] = 220;
        }
      }
      phase = 0;
    }
  }

  CRGB bgCol = (phase == 2) ? CRGB(12, 10, 20) : CRGB(2, 6, 18);
  CRGB iceEdge = (tone < 128) ? CRGB(45, 165, 255) : CRGB(130, 120, 255);
  CRGB iceCore = (tone < 128) ? CRGB(230, 248, 255) : CRGB(240, 225, 255);
  const uint8_t dropW = cylMinAngW(cols, 18);
  const uint8_t guard = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      uint8_t v = frost[(uint32_t)y * cols + x];
      CRGB px = bgCol;
      if (v > 0) {
        // Subtle crystalline sparkle
        uint8_t spk = sin8_t((uint8_t)((strip.now >> 4) + x * 31u + y * 53u));
        CRGB fc = (v < 160) ? cylBlendRGB(bgCol, iceEdge, (uint8_t)((v * 255u) / 160u))
                            : cylBlendRGB(iceEdge, iceCore, (uint8_t)(((v - 160u) * 255u) / 95u));
        if (v > 180 && spk > 225) cylAddColor(fc, CRGB(55, 70, 85));
        px = fc;
      }
      if (phase == 2) {
        for (uint8_t d = 0; d < 8; d++) {
          uint8_t *dp = drops + d * 3;
          if (!dp[2]) continue;
          uint8_t dx = lumiWrapD(ang, dp[0]);
          uint8_t dy = (uint8_t)abs((int)yp - (int)dp[1]);
          if (dx < dropW && dy < 20) {
            uint8_t b = (uint8_t)(255u - (dx * 120u / dropW) - dy * 6u);
            cylAddColor(px, CRGB(scale8(120, b), scale8(225, b), b));
          }
        }
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_HOARFROST[] PROGMEM = "Cyl Hoarfrost@Grow Speed,Branching,Ice Tone;;!;2;sx=110,ix=160,c1=40";


// =============================================================================
// 【居家治愈 · 5】115. 欧泊珠光 / 树影暖阳 / 暖炉烛光 (Cyl Opal Sunbeam)
//  对标 Philips Hue 高级氛围灯效：极低颗粒感、丝滑呼吸，c1 切换欧泊珠光 / 树影暖阳 / 壁炉余烬
// =============================================================================
void mode_cyl_opal_sunbeam(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  const uint32_t t    = (strip.now * (uint32_t)(12 + (SEGMENT.speed >> 2))) >> 10;
  const uint8_t depth = (uint8_t)(90 + (SEGMENT.intensity >> 1));
  const uint8_t style = SEGMENT.custom1; // 0..84 Opal, 85..169 Sunbeam, 170..255 Fireplace
  const uint8_t guard = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      CRGB px;

      if (style < 85) {
        // 1) Opal Pearlescent Shimmer (silky warm white + pastel turquoise/lavender sheen)
        uint8_t w1 = sin8_t((uint8_t)(ang + (yp >> 1) + (t >> 1)));
        uint8_t w2 = sin8_t((uint8_t)(ang * 2u - yp + (t * 3u / 4u)));
        uint8_t m  = (uint8_t)((w1 + w2) >> 1);
        CRGB base  = CRGB(245, 226, 204);
        CRGB sheen = cylBlendRGB(CRGB(145, 228, 225), CRGB(220, 175, 245), w1);
        px = cylBlendRGB(base, sheen, scale8(m, depth));
      } else if (style < 170) {
        // 2) Forest Sunbeam (warm golden shafts drifting across soft amber-sage foliage shadow)
        uint8_t sway  = sin8_t((uint8_t)((t >> 1) + (yp >> 2)));
        uint8_t beam1 = sin8_t((uint8_t)(ang * 2u + (yp >> 1) - (t >> 1) + (sway >> 3)));
        uint8_t beam2 = sin8_t((uint8_t)(ang * 3u - (yp >> 2) + (t >> 2)));
        uint8_t sun   = scale8(beam1, (uint8_t)(140 + (beam2 >> 1)));
        sun = scale8(sun, sun);
        CRGB shade = cylBlendRGB(CRGB(28, 22, 10), CRGB(58, 42, 16), yp);
        CRGB gold  = CRGB(255, 212, 118);
        px = cylBlendRGB(shade, gold, qadd8(scale8(sun, depth), 35));
      } else {
        // 3) Cozy Hearth Fireplace (360° warm flickering flame + gentle rising embers)
        uint8_t f1 = sin8_t((uint8_t)(ang * 2u + t * 2u - yp * 2u));
        uint8_t f2 = sin8_t((uint8_t)(ang * 3u - t * 3u - yp * 3u));
        uint8_t heat = (uint8_t)(((uint16_t)(255 - yp) * 210u) >> 8);
        uint8_t flick = (uint8_t)((f1 + f2) >> 2);
        uint8_t v = qadd8(heat, scale8(flick, depth));
        if (yp > 190) v = scale8(v, (uint8_t)(255 - (yp - 190) * 3));
        px = CRGB(lumiRamp5(0x0A0200, 0x911600, 0xEB4E06, 0xFFA51C, 0xFFE891, v));
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_OPAL_SUNBEAM[] PROGMEM = "Cyl Opal Sunbeam@Flow Speed,Softness,Style;;!;2;sx=55,ix=170,c1=30";


// =============================================================================
// 【趣味物理 · 6】116. 香槟气泡塔 (Cyl Champagne)
//  金色香槟从灯顶倾倒，柱内液面晃动上升并伴随升腾微气泡与绵密泡沫顶层，
//  满杯后缓缓排空并留下挂壁流痕
// =============================================================================
void mode_cyl_champagne(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  static const uint8_t kBubbles = 18;
  struct ChampState {
    uint16_t level; // 0..65535 (0..255.99 height)
    uint8_t  mode;  // 0=pouring, 1=fizz_hold, 2=draining
    uint8_t  hold;
    uint8_t  bx[kBubbles];
    uint8_t  by[kBubbles];
    uint8_t  bspd[kBubbles];
    uint8_t  init;
  };
  if (!SEGENV.allocateData(sizeof(ChampState))) { FX_FALLBACK_STATIC; }
  ChampState *st = reinterpret_cast<ChampState*>(SEGENV.data);

  if (SEGENV.call == 0 || st->init != 0xD4) {
    st->level = 16000;
    st->mode  = 0;
    st->hold  = 0;
    for (uint8_t i = 0; i < kBubbles; i++) {
      st->bx[i]   = cylFastHash8(i * 31u + 5u);
      st->by[i]   = (uint8_t)(cylFastHash8(i * 47u) & 0x3Fu);
      st->bspd[i] = (uint8_t)(3 + (i % 5));
    }
    st->init = 0xD4;
  }

  const uint16_t rate  = (uint16_t)(160 + SEGMENT.speed * 3u);
  const uint8_t fizz   = SEGMENT.intensity;
  const uint8_t drink  = SEGMENT.custom1; // 0..84 Champagne Gold, 85..169 Rose Wine, 170..255 Mint Soda
  const uint32_t now   = strip.now;

  if (st->mode == 0) {
    if (st->level + rate >= 56500u) { st->level = 56500u; st->mode = 1; st->hold = 35; }
    else st->level += rate;
  } else if (st->mode == 1) {
    if (st->hold > 0) st->hold--;
    else st->mode = 2;
  } else {
    uint16_t drain = (uint16_t)(rate + (rate >> 1));
    if (st->level <= 4500u + drain) { st->level = 4500u; st->mode = 0; }
    else st->level -= drain;
  }

  const uint8_t lvlY = (uint8_t)(st->level >> 8);
  for (uint8_t i = 0; i < kBubbles; i++) {
    uint16_t ny = (uint16_t)st->by[i] + st->bspd[i];
    if (ny >= lvlY || lvlY < 10) {
      st->by[i] = (uint8_t)(cylFastHash8((uint16_t)(now + i * 19u)) & 0x0Fu);
      st->bx[i] = cylFastHash8((uint16_t)((now >> 1) + i * 73u));
    } else {
      st->by[i] = (uint8_t)ny;
    }
  }

  CRGB liqBot, liqTop, foamCol, streamCol;
  if (drink < 85) {
    liqBot = CRGB(210, 128, 12); liqTop = CRGB(255, 200, 62);
    foamCol = CRGB(255, 248, 224); streamCol = CRGB(255, 225, 110);
  } else if (drink < 170) {
    liqBot = CRGB(195, 32, 82);  liqTop = CRGB(255, 118, 155);
    foamCol = CRGB(255, 225, 238); streamCol = CRGB(255, 145, 180);
  } else {
    liqBot = CRGB(14, 175, 155); liqTop = CRGB(85, 245, 210);
    foamCol = CRGB(228, 255, 248); streamCol = CRGB(135, 255, 225);
  }

  const uint8_t pourAng = (uint8_t)(now >> 5);
  const uint8_t pourW   = cylMinAngW(cols, 20);
  const uint8_t bubW    = cylMinAngW(cols, 16);
  const uint8_t guard   = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      // Sloshing meniscus wave around 360°
      int8_t slosh = (int8_t)(cylSinS8((uint8_t)(ang * 2u + (now >> 4))) >> (st->mode == 0 ? 4 : 5));
      int16_t surfY = (int16_t)lvlY + slosh;
      if (surfY < 0) surfY = 0;
      if (surfY > 250) surfY = 250;

      CRGB px = CRGB(3, 3, 6);
      if ((int16_t)yp < surfY) {
        // Inside liquid body
        uint8_t depthFrac = (surfY > 0) ? (uint8_t)((uint16_t)yp * 255u / (uint16_t)surfY) : 0;
        px = cylBlendRGB(liqBot, liqTop, depthFrac);
        // Foam head right below surface
        uint8_t foamH = (uint8_t)(16 + (fizz >> 4));
        if ((int16_t)yp >= surfY - (int16_t)foamH) {
          uint8_t fFrac = (uint8_t)(((int16_t)yp - (surfY - (int16_t)foamH)) * 255u / foamH);
          px = cylBlendRGB(px, foamCol, fFrac);
        }
        // Rising effervescent bubbles
        for (uint8_t i = 0; i < kBubbles; i++) {
          uint8_t dx = lumiWrapD(ang, st->bx[i]);
          uint8_t dy = (uint8_t)abs((int)yp - (int)st->by[i]);
          if (dx < bubW && dy < 16) {
            uint8_t b = scale8((uint8_t)(255u - dy * 14u), fizz);
            cylAddColor(px, CRGB(b, b, scale8(b, 210)));
          }
        }
      } else {
        // Above liquid: pouring stream (mode 0) or glistening drain streaks (mode 2)
        if (st->mode == 0) {
          uint8_t dx = lumiWrapD(ang, pourAng);
          if (dx < pourW) {
            uint8_t sb = (uint8_t)(255u - (uint16_t)dx * 255u / pourW);
            CRGB sc = streamCol;
            sc.nscale8(sb);
            cylAddColor(px, sc);
          }
        } else if (st->mode == 2) {
          uint8_t streak = sin8_t((uint8_t)(ang * 5u + (yp >> 2)));
          if (streak > 210 && yp < surfY + 75) {
            uint8_t fade = (uint8_t)(255u - (yp - surfY) * 3u);
            CRGB sc = liqTop;
            sc.nscale8(scale8((uint8_t)((streak - 210u) * 5u), fade));
            cylAddColor(px, sc);
          }
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_CHAMPAGNE[] PROGMEM = "Cyl Champagne@Pour Speed,Fizz Bubbles,Drink;;!;2;sx=115,ix=180,c1=30";


// =============================================================================
// 【趣味物理 · 7】117. 流体颜料倾倒 (Cyl Paint Pour)
//  高饱和液态颜料从柱顶倾倒，蜿蜒流淌、分叉并带着圆润水滴头，颜色重叠处实时混合
// =============================================================================
void mode_cyl_paint_pour(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  const uint32_t n    = (uint32_t)cols * (uint32_t)rows;
  if (n == 0 || n > 512) { FX_FALLBACK_STATIC; }

  static const uint8_t kDrips = 10;
  // State: canvas RGB (n*3 bytes) + drips (10 * 5 bytes) + header (4 bytes)
  const size_t need = 4 + n * 3 + kDrips * 5;
  if (!SEGENV.allocateData(need)) { FX_FALLBACK_STATIC; }
  uint8_t *buf    = reinterpret_cast<uint8_t*>(SEGENV.data);
  uint8_t *canvas = buf + 4;
  uint8_t *drips  = canvas + n * 3; // per drip: x_ang, y_pos, hue, speed, wobble

  if (SEGENV.call == 0 || buf[0] != 0xE5) {
    memset(canvas, 0, n * 3);
    for (uint8_t i = 0; i < kDrips; i++) {
      uint8_t *d = drips + i * 5;
      d[0] = (uint8_t)(i * 25u + 11u);
      d[1] = (uint8_t)(160u + (cylFastHash8(i * 29u) & 0x5Fu));
      d[2] = (uint8_t)(i * 38u);
      d[3] = (uint8_t)(2 + (i % 3));
      d[4] = cylFastHash8(i * 61u);
    }
    buf[0] = 0xE5;
    buf[1] = 0;
  }

  const uint8_t spdScale = (uint8_t)(1 + (SEGMENT.speed >> 6));
  const uint8_t gloss    = SEGMENT.intensity;
  const uint8_t palShift = SEGMENT.custom1;
  const uint32_t now     = strip.now;

  // Very gentle vertical drip-fade so wet paint lingers richly
  for (uint32_t i = 0; i < n * 3; i++) {
    if (canvas[i] > 2) canvas[i] = (uint8_t)(canvas[i] - ((canvas[i] > 60) ? 2 : 1));
  }

  // Advance drips downward with organic wandering
  for (uint8_t i = 0; i < kDrips; i++) {
    uint8_t *d = drips + i * 5;
    int8_t wander = (int8_t)(cylSinS8((uint8_t)((now >> 5) + d[4] + d[1] * 2u)) >> 5);
    d[0] = (uint8_t)(d[0] + wander);
    uint8_t step = (uint8_t)(d[3] * spdScale);
    if (d[1] <= step + 4) {
      // Respawn fresh pour at top
      buf[1] = (uint8_t)(buf[1] + 29);
      d[0] = cylFastHash8((uint16_t)(now + buf[1] * 17u));
      d[1] = 252;
      d[2] = (uint8_t)(buf[1] * 13u + palShift);
      d[3] = (uint8_t)(2 + (cylFastHash8(buf[1]) % 3));
      d[4] = cylFastHash8((uint16_t)(buf[1] * 7u));
    } else {
      d[1] = (uint8_t)(d[1] - step);
    }

    // Stamp wet paint onto canvas grid (wrapped X)
    uint16_t cx = (uint16_t)(((uint32_t)d[0] * cols) >> 8) % cols;
    uint16_t cy = (uint16_t)(((uint32_t)(255 - d[1]) * (rows - 1)) / 255u);
    CRGB col = cylHsvRGB((uint8_t)(d[2] + palShift), 225, 245);

    for (int8_t ox = -1; ox <= 1; ox++) {
      uint16_t pxX = cylWrapX((int16_t)cx + ox, cols);
      uint8_t w = (ox == 0) ? 210 : 95;
      uint32_t idx = ((uint32_t)cy * cols + pxX) * 3;
      // Paint blending (mixes colors where drips overlap)
      canvas[idx + 0] = (uint8_t)(((uint16_t)canvas[idx + 0] * (255u - w) + (uint16_t)col.r * w) >> 8);
      canvas[idx + 1] = (uint8_t)(((uint16_t)canvas[idx + 1] * (255u - w) + (uint16_t)col.g * w) >> 8);
      canvas[idx + 2] = (uint8_t)(((uint16_t)canvas[idx + 2] * (255u - w) + (uint16_t)col.b * w) >> 8);
    }
  }

  const uint8_t headW = cylMinAngW(cols, 18);
  const uint8_t guard = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      uint32_t idx = ((uint32_t)y * cols + x) * 3;
      CRGB px(canvas[idx], canvas[idx + 1], canvas[idx + 2]);
      // Glossy wet-paint specular highlight on fat drop heads
      for (uint8_t i = 0; i < kDrips; i++) {
        uint8_t *d = drips + i * 5;
        uint8_t dx = lumiWrapD(ang, d[0]);
        uint8_t dy = (uint8_t)abs((int)yp - (int)d[1]);
        if (dx < headW && dy < 16) {
          uint8_t sp = scale8((uint8_t)(255u - dy * 14u), gloss >> 1);
          cylAddColor(px, CRGB(sp, sp, sp));
        }
      }
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_PAINT_POUR[] PROGMEM = "Cyl Paint Pour@Drip Speed,Wet Gloss,Hue Shift;;!;2;sx=110,ix=170,c1=20";


// =============================================================================
// 【趣味物理 · 8】118. 360° 自动俄罗斯方块 (Cyl Tetris 360)
//  圆柱面首尾闭合构成 360° 环形棋盘，AI 自动选位落块，凑齐整圈环向闪光消行！
// =============================================================================
void mode_cyl_tetris_360(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  const uint32_t n    = (uint32_t)cols * (uint32_t)rows;
  if (n == 0 || n > 1024) { FX_FALLBACK_STATIC; }

  // Board stores 0=empty, 1..7=tetromino color index; header 16 bytes
  const size_t need = 16 + n;
  if (!SEGENV.allocateData(need)) { FX_FALLBACK_STATIC; }
  uint8_t *hdr   = reinterpret_cast<uint8_t*>(SEGENV.data);
  uint8_t *board = hdr + 16;

  // 7 classic tetrominoes as 4 (dx, dy) offsets
  static const int8_t kShapes[7][4][2] = {
    {{0,0},{1,0},{2,0},{3,0}},   // I
    {{0,0},{1,0},{0,1},{1,1}},   // O
    {{0,0},{1,0},{2,0},{1,1}},   // T
    {{0,0},{1,0},{1,1},{2,1}},   // S
    {{1,0},{2,0},{0,1},{1,1}},   // Z
    {{0,0},{0,1},{1,1},{2,1}},   // J
    {{2,0},{0,1},{1,1},{2,1}}    // L
  };
  static const uint32_t kColors[7] = {
    0x00F0FF, // I cyan
    0xFFD800, // O yellow
    0xB830FF, // T purple
    0x20E860, // S green
    0xFF3040, // Z red
    0x2868FF, // J blue
    0xFF8818  // L orange
  };

  auto cellOccupied = [&](int16_t x, int16_t y) -> bool {
    if (y >= (int16_t)rows) return true; // bottom floor
    if (y < 0) return false;
    uint16_t wx = cylWrapX(x, cols);
    return board[(uint32_t)y * cols + wx] != 0;
  };

  auto fits = [&](uint8_t shape, int16_t px, int16_t py) -> bool {
    for (uint8_t k = 0; k < 4; k++) {
      if (cellOccupied(px + kShapes[shape][k][0], py + kShapes[shape][k][1])) return false;
    }
    return true;
  };

  uint8_t &shape     = hdr[0];
  int8_t  &px        = reinterpret_cast<int8_t&>(hdr[1]);
  int8_t  &py        = reinterpret_cast<int8_t&>(hdr[2]);
  int8_t  &targetX   = reinterpret_cast<int8_t&>(hdr[3]);
  uint8_t &tick      = hdr[4];
  uint8_t &clearRow  = hdr[5]; // 255 = none
  uint8_t &clearFlash= hdr[6];
  uint8_t &rng       = hdr[7];

  auto spawnPiece = [&]() {
    rng = (uint8_t)(rng * 5u + 13u + (strip.now & 0x0Fu));
    shape = rng % 7;
    py = 0;
    // AI picks the column with lowest landing height (greedy flat-stacking)
    int16_t bestY = -1;
    uint16_t bestX = 0;
    for (uint16_t cx = 0; cx < cols; cx++) {
      int16_t ty = 0;
      while (ty < (int16_t)rows && fits(shape, (int16_t)cx, ty + 1)) ty++;
      if (ty > bestY) { bestY = ty; bestX = cx; }
    }
    targetX = (int8_t)bestX;
    px = (int8_t)((bestX + cols / 3) % cols);
    if (!fits(shape, px, 0)) {
      // Board full -> celebratory wipe & restart
      memset(board, 0, n);
    }
  };

  if (SEGENV.call == 0 || hdr[8] != 0xF8) {
    memset(board, 0, n);
    // Pre-seed bottom ~35% with a lively partial 360-degree stack so ring-clears happen quickly
    uint16_t seedRows = (rows >= 8) ? (rows / 3) : 2;
    for (uint16_t r = rows - seedRows; r < rows; r++) {
      uint16_t gap1 = cylFastHash8((uint16_t)(r * 37u + 5u)) % cols;
      uint16_t gap2 = (gap1 + cols / 2) % cols;
      for (uint16_t cx = 0; cx < cols; cx++) {
        if (cx == gap1 || (r < rows - 2 && cx == gap2)) continue;
        board[(uint32_t)r * cols + cx] = (uint8_t)(1 + (cylFastHash8((uint16_t)(r * 19u + cx * 7u)) % 7));
      }
    }
    rng = 42;
    tick = 0;
    clearRow = 255;
    clearFlash = 0;
    hdr[8] = 0xF8;
    spawnPiece();
  }

  const uint8_t stepDiv = (uint8_t)(1 + ((255 - SEGMENT.speed) >> 5));
  tick++;

  if (clearFlash > 0) {
    clearFlash--;
    if (clearFlash == 0 && clearRow < rows) {
      // Collapse cleared full 360° ring
      for (int16_t r = clearRow; r > 0; r--) {
        memcpy(board + (uint32_t)r * cols, board + (uint32_t)(r - 1) * cols, cols);
      }
      memset(board, 0, cols);
      clearRow = 255;
    }
  } else if (tick >= stepDiv) {
    tick = 0;
    // Steer horizontally toward AI target column (shortest circular path)
    if (px != targetX) {
      int16_t diff = ((int16_t)targetX - (int16_t)px + (int16_t)cols) % (int16_t)cols;
      int16_t nx = (diff <= (int16_t)(cols / 2)) ? (px + 1) : (px - 1);
      nx = (int16_t)cylWrapX(nx, cols);
      if (fits(shape, nx, py)) px = (int8_t)nx;
    }
    // Drop piece 1 row
    if (fits(shape, px, py + 1)) {
      py++;
    } else {
      // Lock piece onto 360° cylindrical board
      for (uint8_t k = 0; k < 4; k++) {
        int16_t by = py + kShapes[shape][k][1];
        if (by >= 0 && by < (int16_t)rows) {
          uint16_t bx = cylWrapX(px + kShapes[shape][k][0], cols);
          board[(uint32_t)by * cols + bx] = (uint8_t)(shape + 1);
        }
      }
      // Check for full 360° ring clear
      for (int16_t r = (int16_t)rows - 1; r >= 0; r--) {
        bool full = true;
        for (uint16_t cx = 0; cx < cols; cx++) {
          if (board[(uint32_t)r * cols + cx] == 0) { full = false; break; }
        }
        if (full) { clearRow = (uint8_t)r; clearFlash = 8; break; }
      }
      spawnPiece();
    }
  }

  const uint8_t guard = lumiGuard(LUMI_MAXV);
  const uint8_t glow  = SEGMENT.intensity;
  const uint8_t shift = SEGMENT.custom1;

  for (uint16_t y = 0; y < rows; y++) {
    for (uint16_t x = 0; x < cols; x++) {
      CRGB pxCol(2, 3, 9);
      uint8_t cell = board[(uint32_t)y * cols + x];
      if (cell > 0 && cell <= 7) {
        pxCol = CRGB(kColors[cell - 1]);
        if (shift > 16) pxCol = cylHsvRGB((uint8_t)(cell * 36u + shift), 225, 240);
      }
      if (clearFlash > 0 && y == clearRow) {
        pxCol = (clearFlash & 1) ? CRGB(255, 255, 255) : CRGB(120, 240, 255);
      }
      pxCol.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, pxCol);
    }
  }

  // Draw active falling tetromino with bright highlight
  CRGB actCol = (shift > 16) ? cylHsvRGB((uint8_t)((shape + 1) * 36u + shift), 185, 255)
                             : CRGB(kColors[shape]);
  actCol = cylBlendRGB(actCol, CRGB(255, 255, 255), glow >> 2);
  actCol.nscale8(guard);
  for (uint8_t k = 0; k < 4; k++) {
    int16_t by = py + kShapes[shape][k][1];
    if (by >= 0 && by < (int16_t)rows) {
      uint16_t bx = cylWrapX(px + kShapes[shape][k][0], cols);
      SEGMENT.setPixelColorXY(bx, (uint16_t)by, actCol);
    }
  }
}
static const char _data_FX_MODE_CYL_TETRIS_360[] PROGMEM = "Cyl Tetris 360@Drop Speed,Piece Glow,Palette;;!;2;sx=145,ix=140,c1=0";


// =============================================================================
// 【趣味物理 · 9】119. 柱面分叉闪电风暴 (Cyl Storm Lightning)
//  暗夜雷云底色上，真实分叉电弧沿 360° 柱面蜿蜒劈下，带主闪、二次回击与余晖，
//  开启麦克风时重低音鼓点可直接触发劈雷！
// =============================================================================
void mode_cyl_storm_lightning(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  static const uint8_t kSteps = 24;
  struct StormState {
    uint8_t boltX[kSteps];   // main bolt angle 0..255 at each height slice
    uint8_t branchX[kSteps]; // secondary forked branch angle
    uint8_t branchStart;
    uint8_t flash;           // 0..255 bolt intensity
    uint8_t cloudFlash;      // 0..255 ambient cloud flash
    uint8_t cooldown;
    uint8_t restrike;
    uint8_t init;
  };
  if (!SEGENV.allocateData(sizeof(StormState))) { FX_FALLBACK_STATIC; }
  StormState *st = reinterpret_cast<StormState*>(SEGENV.data);

  auto spawnBolt = [&](uint16_t seedVal) {
    uint8_t cx = cylFastHash8(seedVal);
    st->branchStart = (uint8_t)(6 + (cylFastHash8(seedVal + 13u) & 0x07u));
    uint8_t bx = cx;
    for (uint8_t i = 0; i < kSteps; i++) {
      st->boltX[i] = cx;
      int8_t jag = (int8_t)((cylFastHash8((uint16_t)(seedVal + i * 29u)) & 0x1Fu) - 16);
      cx = (uint8_t)(cx + jag);
      if (i == st->branchStart) bx = cx;
      st->branchX[i] = bx;
      if (i >= st->branchStart) {
        int8_t bjag = (int8_t)((cylFastHash8((uint16_t)(seedVal + i * 47u + 9u)) & 0x1Fu) - 10);
        bx = (uint8_t)(bx + bjag);
      }
    }
    st->flash      = 255;
    st->cloudFlash = 210;
    st->restrike   = 1;
  };

  if (SEGENV.call == 0 || st->init != 0x9E) {
    st->flash = 0; st->cloudFlash = 0; st->cooldown = 2; st->restrike = 0;
    spawnBolt(77);
    st->init = 0x9E;
  }

  uint8_t bass = 0, mid = 0, high = 0, peak = 0;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);

  const uint8_t freq    = SEGMENT.speed;
  const uint8_t stormIx = SEGMENT.intensity;
  const uint8_t tone    = SEGMENT.custom1; // 0..84 electric blue, 85..169 violet plasma, 170..255 golden thunder
  const uint32_t now    = strip.now;

  // Decay flash & trigger secondary re-strike
  if (st->flash > 0) {
    st->flash = cylSub8(st->flash, 32);
    if (st->flash < 55 && st->restrike > 0) {
      st->flash = 230;
      st->cloudFlash = 165;
      st->restrike = 0;
    }
  }
  if (st->cloudFlash > 0) st->cloudFlash = cylSub8(st->cloudFlash, 18);

  bool trigger = false;
  if (hasAudio && bass > (uint8_t)(220 - (stormIx >> 1)) && st->cooldown == 0) {
    trigger = true;
  } else if (st->cooldown == 0) {
    uint8_t chance = (uint8_t)(12 + (freq >> 3));
    if (cylFastHash8((uint16_t)(now & 0xFFFFu)) < chance) trigger = true;
  }
  if (st->cooldown > 0) st->cooldown--;

  if (trigger) {
    spawnBolt((uint16_t)(now ^ (now >> 7)));
    st->cooldown = (uint8_t)(14 + ((255 - freq) >> 3));
  }

  CRGB boltTint = (tone < 85) ? CRGB(115, 200, 255) : ((tone < 170) ? CRGB(195, 115, 255) : CRGB(255, 205, 105));
  const uint8_t boltW = cylMinAngW(cols, 18);
  const uint8_t guard = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    const uint8_t slice = (uint8_t)(((uint16_t)(255 - yp) * (kSteps - 1)) / 255u);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      // Brooding midnight storm cloud layer
      uint8_t cld = sin8_t((uint8_t)(ang * 2u + (now >> 6) + (yp >> 1)));
      uint8_t cBri = (uint8_t)(12 + scale8(cld, 28) + scale8(st->cloudFlash, (yp > 140) ? 140 : 65));
      CRGB px(scale8(boltTint.r, cBri >> 1), scale8(boltTint.g, cBri >> 1), qadd8(12, scale8(boltTint.b, cBri)));

      if (st->flash > 8) {
        uint8_t dxMain = lumiWrapD(ang, st->boltX[slice]);
        if (dxMain < boltW) {
          uint8_t core = (uint8_t)(255u - (uint16_t)dxMain * 255u / boltW);
          uint8_t b = scale8(core, st->flash);
          CRGB bc = cylBlendRGB(boltTint, CRGB(255, 255, 255), core);
          bc.nscale8(b);
          cylAddColor(px, bc);
        }
        if (slice >= st->branchStart && slice < kSteps - 3) {
          uint8_t dxBr = lumiWrapD(ang, st->branchX[slice]);
          if (dxBr < boltW) {
            uint8_t b = scale8((uint8_t)(200u - (uint16_t)dxBr * 200u / boltW), st->flash);
            CRGB bc = boltTint;
            bc.nscale8(b);
            cylAddColor(px, bc);
          }
        }
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_STORM_LIGHTNING[] PROGMEM = "Cyl Storm Lightning@Storm Rate,Sensitivity,Bolt Color;;!;2f;sx=125,ix=180,c1=30";


// =============================================================================
// 【律动新花样 · 10】120. 蒲公英音浪 (Cyl Dandelion · Audio)
//  参考 Govee 蒲公英音乐模式：鼓点/人声绽放暖光花蕊，向 360° 柱面吹散轻盈发光绒毛
// =============================================================================
void mode_cyl_dandelion(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  static const uint8_t kSeeds = 16;
  struct DandState {
    uint16_t x[kSeeds];
    uint16_t y[kSeeds];
    int16_t  vx[kSeeds];
    int16_t  vy[kSeeds];
    uint8_t  life[kSeeds];
    uint8_t  hue[kSeeds];
    uint8_t  bloom;
    uint8_t  init;
  };
  if (!SEGENV.allocateData(sizeof(DandState))) { FX_FALLBACK_STATIC; }
  DandState *st = reinterpret_cast<DandState*>(SEGENV.data);

  if (SEGENV.call == 0 || st->init != 0xA9) {
    for (uint8_t i = 0; i < kSeeds; i++) {
      st->x[i]    = (uint16_t)(i * 4096u);
      st->y[i]    = 32768;
      st->vx[i]   = (int16_t)((int16_t)(i * 23u) - 180);
      st->vy[i]   = (int16_t)(120 + (i % 5) * 60);
      st->life[i] = (uint8_t)(80 + i * 10u);
      st->hue[i]  = (uint8_t)(28 + (i & 3) * 14u);
    }
    st->bloom = 140;
    st->init  = 0xA9;
  }

  uint8_t bass = 0, mid = 0, high = 0, peak = 0;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  const uint32_t now = strip.now;
  const uint8_t breezeSpd = (uint8_t)(2 + (SEGMENT.speed >> 5));
  const uint8_t sens      = SEGMENT.intensity;
  const uint8_t theme     = SEGMENT.custom1;

  uint8_t energy = hasAudio ? scale8(qadd8(bass, mid >> 1), sens)
                            : (uint8_t)(95 + (sin8_t((uint8_t)(now >> 4)) >> 1));
  if (energy > st->bloom) st->bloom = energy;
  else st->bloom = cylSub8(st->bloom, 8);

  const uint8_t coreAng = (uint8_t)(now >> 6);
  const uint8_t coreY   = 118;

  // Release seeds on beats or periodic breeze
  for (uint8_t i = 0; i < kSeeds; i++) {
    if (st->life[i] <= 5) {
      if (energy > 115 || (i & 3) == ((now >> 6) & 3)) {
        st->x[i]    = (uint16_t)coreAng * 256u;
        st->y[i]    = (uint16_t)coreY * 256u;
        uint8_t dir = cylFastHash8((uint16_t)(now + i * 37u));
        st->vx[i]   = (int16_t)((cylCosS8(dir) * (int16_t)(3 + breezeSpd)) >> 1);
        st->vy[i]   = (int16_t)(((cylSinS8(dir) + 60) * (int16_t)(3 + breezeSpd)) >> 1);
        st->life[i] = 250;
        st->hue[i]  = (uint8_t)(theme + (dir & 0x2Fu));
      }
    } else {
      st->life[i] = (uint8_t)(st->life[i] - 4);
      st->vx[i]   = (int16_t)((st->vx[i] * 15) / 16 + 14); // gentle spiral breeze
      st->vy[i]   = (int16_t)((st->vy[i] * 15) / 16 + 10); // gentle upward float
      st->x[i]    = (uint16_t)(st->x[i] + st->vx[i]);
      int32_t ny  = (int32_t)st->y[i] + st->vy[i];
      if (ny < 0) ny = 0;
      if (ny > 65535) { ny = 65535; st->life[i] = 0; }
      st->y[i]    = (uint16_t)ny;
    }
  }

  CRGB bgBot = (theme < 128) ? CRGB(8, 12, 24) : CRGB(18, 6, 22);
  CRGB bgTop = CRGB(2, 4, 14);
  CRGB coreCol = (theme < 85) ? CRGB(255, 228, 140) : ((theme < 170) ? CRGB(155, 245, 255) : CRGB(255, 180, 225));
  const uint8_t seedW = cylMinAngW(cols, 20);
  const uint8_t guard = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    CRGB bg = cylBlendRGB(bgBot, bgTop, yp);
    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      CRGB px = bg;

      // Blooming dandelion flower head at center
      uint8_t cdx = lumiWrapD(ang, coreAng);
      uint8_t cdy = (uint8_t)abs((int)yp - (int)coreY);
      uint8_t coreR = (uint8_t)(24 + (st->bloom >> 4));
      if (cdx < coreR && cdy < coreR) {
        uint8_t d = (uint8_t)((cdx * 128u / coreR) + (cdy * 128u / coreR));
        if (d < 160) {
          uint8_t b = scale8((uint8_t)(160 - d), st->bloom);
          CRGB cc = cylBlendRGB(coreCol, CRGB(255, 255, 255), b >> 1);
          cc.nscale8(b);
          cylAddColor(px, cc);
        }
      }

      // Drifting glowing pappus seeds
      for (uint8_t i = 0; i < kSeeds; i++) {
        if (st->life[i] < 10) continue;
        uint8_t dx = lumiWrapD(ang, (uint8_t)(st->x[i] >> 8));
        uint8_t dy = (uint8_t)abs((int)yp - (int)(st->y[i] >> 8));
        if (dx >= seedW || dy >= 20) continue;
        uint8_t b = (uint8_t)(255u - (dx * 120u / seedW) - dy * 6u);
        b = scale8(b, st->life[i]);
        CRGB sc = (theme < 85) ? CRGB(255, 235, 165) : cylHsvRGB(st->hue[i], 145, 255);
        sc.nscale8(b);
        cylAddColor(px, sc);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_DANDELION[] PROGMEM = "Cyl Dandelion@Breeze Speed,Sensitivity,Theme;;!;2f;sx=105,ix=185,c1=30";


// =============================================================================
// 【律动新花样 · 11】121. 声控颜料泼溅 (Cyl Sound Paint · Audio)
//  低/中/高频对应三种高饱和液态颜料，随节拍泼溅到 360° 柱面并受重力向下滴流混合
// =============================================================================
void mode_cyl_sound_paint(void) {
  if (!strip.isMatrix || !SEGMENT.is2D() || !cylComputeHeapOk()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  const uint32_t n    = (uint32_t)cols * (uint32_t)rows;
  if (n == 0 || n > 512) { FX_FALLBACK_STATIC; }

  const size_t need = 4 + n * 3;
  if (!SEGENV.allocateData(need)) { FX_FALLBACK_STATIC; }
  uint8_t *hdr    = reinterpret_cast<uint8_t*>(SEGENV.data);
  uint8_t *canvas = hdr + 4;

  if (SEGENV.call == 0 || hdr[0] != 0x7D) {
    memset(canvas, 0, n * 3);
    hdr[0] = 0x7D;
    hdr[1] = 0;
    hdr[2] = 0;
  }

  uint8_t bass = 0, mid = 0, high = 0, peak = 0;
  bool hasAudio = cylReadAudio3(bass, mid, high, peak);
  const uint32_t now = strip.now;
  const uint8_t dripDiv = (uint8_t)(1 + ((255 - SEGMENT.speed) >> 6));
  const uint8_t sens    = SEGMENT.intensity;
  const uint8_t shift   = SEGMENT.custom1;

  // Gravity advect paint downward every dripDiv frames
  hdr[1]++;
  if (hdr[1] >= dripDiv) {
    hdr[1] = 0;
    for (int16_t y = (int16_t)rows - 1; y > 0; y--) {
      for (uint16_t x = 0; x < cols; x++) {
        uint32_t dst = ((uint32_t)y * cols + x) * 3;
        uint32_t src = ((uint32_t)(y - 1) * cols + x) * 3;
        // Blend downward drip (60% keep, 36% flow from above -> organic wet gravity)
        canvas[dst + 0] = (uint8_t)(((uint16_t)canvas[dst + 0] * 145u + (uint16_t)canvas[src + 0] * 100u) >> 8);
        canvas[dst + 1] = (uint8_t)(((uint16_t)canvas[dst + 1] * 145u + (uint16_t)canvas[src + 1] * 100u) >> 8);
        canvas[dst + 2] = (uint8_t)(((uint16_t)canvas[dst + 2] * 145u + (uint16_t)canvas[src + 2] * 100u) >> 8);
      }
    }
    for (uint16_t x = 0; x < cols; x++) {
      uint32_t top = (uint32_t)x * 3;
      canvas[top + 0] = scale8(canvas[top + 0], 215);
      canvas[top + 1] = scale8(canvas[top + 1], 215);
      canvas[top + 2] = scale8(canvas[top + 2], 215);
    }
  }

  auto splat = [&](uint8_t hue, uint8_t energy, uint8_t bandIdx) {
    if (energy < 70) return;
    hdr[2] = (uint8_t)(hdr[2] + 37 + bandIdx * 19);
    uint16_t cx = cylFastHash8((uint16_t)(now + hdr[2] * 13u)) % cols;
    uint16_t cy = (uint16_t)((cylFastHash8((uint16_t)((now >> 1) + hdr[2] * 29u)) * (rows * 3u / 4u)) >> 8);
    CRGB col = cylHsvRGB((uint8_t)(hue + shift), 235, qadd8(120, energy >> 1));
    for (int8_t dy = -1; dy <= 1; dy++) {
      int16_t py = (int16_t)cy + dy;
      if (py < 0 || py >= (int16_t)rows) continue;
      for (int8_t dx = -1; dx <= 1; dx++) {
        uint16_t pxX = cylWrapX((int16_t)cx + dx, cols);
        uint8_t w = (dx == 0 && dy == 0) ? 235 : 130;
        uint32_t idx = ((uint32_t)py * cols + pxX) * 3;
        canvas[idx + 0] = (uint8_t)(((uint16_t)canvas[idx + 0] * (255u - w) + (uint16_t)col.r * w) >> 8);
        canvas[idx + 1] = (uint8_t)(((uint16_t)canvas[idx + 1] * (255u - w) + (uint16_t)col.g * w) >> 8);
        canvas[idx + 2] = (uint8_t)(((uint16_t)canvas[idx + 2] * (255u - w) + (uint16_t)col.b * w) >> 8);
      }
    }
  };

  if (hasAudio) {
    splat(225, scale8(bass, sens), 0); // Magenta/Red for Bass
    splat(135, scale8(mid,  sens), 1); // Cyan/Teal for Mid
    splat(40,  scale8(high, sens), 2); // Gold/Yellow for Treble
  } else {
    // Rhythmic autonomous splash demo when mic silent
    uint8_t beat = (uint8_t)((now >> 5) & 0x0F);
    if (beat == 0)  splat(225, 200, 0);
    if (beat == 5)  splat(135, 185, 1);
    if (beat == 10) splat(42,  195, 2);
  }

  const uint8_t guard = lumiGuard(LUMI_MAXV);
  for (uint16_t y = 0; y < rows; y++) {
    for (uint16_t x = 0; x < cols; x++) {
      uint32_t idx = ((uint32_t)y * cols + x) * 3;
      CRGB px(canvas[idx], canvas[idx + 1], canvas[idx + 2]);
      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_SOUND_PAINT[] PROGMEM = "Cyl Sound Paint@Drip Flow,Sensitivity,Hue Shift;;!;2f;sx=125,ix=190,c1=0";


// =============================================================================
// 【圆柱实用双面 · 12】122. 靠墙双面洗墙模式 (Cyl Wall Wash 2-in-1)
//  背面 180° 输出高亮度柔和洗墙光晕打亮墙面，正面 180° 朝向用户呈现柔和不刺眼的
//  流光微粒动效；c1 可 0..360° 自由旋转背面朝向，无需物理转动灯体！
// =============================================================================
void mode_cyl_wall_wash(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W;
  const uint16_t rows = SEG_H;
  if (cols == 0 || rows == 0) return;

  const uint32_t t       = (strip.now * (uint32_t)(18 + (SEGMENT.speed >> 2))) >> 10;
  const uint8_t frontBri = (uint8_t)(75 + (SEGMENT.intensity >> 1)); // gentle front brightness
  const uint8_t wallDir  = SEGMENT.custom1;                          // 0..255 rotates wall-facing side 360°
  const uint8_t guard    = lumiGuard(LUMI_MAXV);

  for (uint16_t y = 0; y < rows; y++) {
    const uint8_t yp = cylPosY(y, rows);
    // Warm sunset / aurora smooth wall-wash vertical gradient on back 180°
    uint8_t washWave = sin8_t((uint8_t)((t >> 1) + (yp >> 2)));
    CRGB wallBot = cylBlendRGB(CRGB(255, 115, 38), CRGB(255, 165, 78), washWave);
    CRGB wallTop = cylBlendRGB(CRGB(255, 185, 120), CRGB(255, 225, 175), washWave);
    CRGB wallCol = cylBlendRGB(wallBot, wallTop, yp);

    for (uint16_t x = 0; x < cols; x++) {
      const uint8_t ang = cylAngleX(x, cols);
      // Distance from wall-facing center (0 = directly facing wall, 128 = directly facing user)
      uint8_t dWall = lumiWrapD(ang, wallDir);

      // Front 180°: refined low-glare twilight horizon + slow floating ember motes
      uint8_t fWave = sin8_t((uint8_t)(ang * 2u - t + (yp >> 1)));
      uint8_t mote  = sin8_t((uint8_t)(ang * 4u + yp * 3u - t * 2u));
      CRGB frontCol = cylBlendRGB(CRGB(28, 16, 46), CRGB(12, 34, 62), yp);
      CRGB accent   = cylBlendRGB(CRGB(255, 165, 95), CRGB(115, 215, 255), fWave);
      if (mote > 205) {
        uint8_t mb = (uint8_t)((mote - 205u) * 5u);
        accent.nscale8(mb);
        cylAddColor(frontCol, accent);
      }
      frontCol.nscale8(frontBri);

      // Smooth cosine feather across the 90° side transition zone (dWall in 48..80)
      CRGB px;
      if (dWall <= 48) {
        px = wallCol;
      } else if (dWall >= 80) {
        px = frontCol;
      } else {
        uint8_t blend = (uint8_t)(((uint16_t)(dWall - 48) * 255u) / 32u);
        px = cylBlendRGB(wallCol, frontCol, blend);
      }

      px.nscale8(guard);
      SEGMENT.setPixelColorXY(x, y, px);
    }
  }
}
static const char _data_FX_MODE_CYL_WALL_WASH[] PROGMEM = "Cyl Wall Wash@Glow Flow,Front Dim,Wall Angle;;!;2;sx=75,ix=140,c1=128";

// AI: end




// Black hole
void mode_2DBlackHole(void) {            // By: Stepko https://editor.soulmatelights.com/gallery/1012 , Modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  int x, y;

  SEGMENT.fadeToBlackBy(16 + (SEGMENT.speed>>3)); // create fading trails
  unsigned long t = strip.now/128;                 // timebase
  // outer stars
  for (size_t i = 0; i < 8; i++) {
    x = beatsin8_t(SEGMENT.custom1>>3,   0, cols - 1, 0, ((i % 2) ? 128 : 0) + t * i);
    y = beatsin8_t(SEGMENT.intensity>>3, 0, rows - 1, 0, ((i % 2) ? 192 : 64) + t * i);
    SEGMENT.addPixelColorXY(x, y, SEGMENT.color_from_palette(i*32, false, PALETTE_SOLID_WRAP, SEGMENT.check1?0:255));
  }
  // inner stars
  for (size_t i = 0; i < 4; i++) {
    x = beatsin8_t(SEGMENT.custom2>>3, cols/4, cols - 1 - cols/4, 0, ((i % 2) ? 128 : 0) + t * i);
    y = beatsin8_t(SEGMENT.custom3   , rows/4, rows - 1 - rows/4, 0, ((i % 2) ? 192 : 64) + t * i);
    SEGMENT.addPixelColorXY(x, y, SEGMENT.color_from_palette(255-i*64, false, PALETTE_SOLID_WRAP, SEGMENT.check1?0:255));
  }
  // central white dot
  SEGMENT.setPixelColorXY(cols/2, rows/2, WHITE);
  // blur everything a bit
  if (SEGMENT.check3) SEGMENT.blur(16, cols*rows < 100);
} // mode_2DBlackHole()
static const char _data_FX_MODE_2DBLACKHOLE[] PROGMEM = "Black Hole@Fade rate,Outer Y freq.,Outer X freq.,Inner X freq.,Inner Y freq.,Solid,,Blur;!;!;2;pal=11";


////////////////////////////
//     2D Colored Bursts  //
////////////////////////////
void mode_2DColoredBursts() {              // By: ldirko   https://editor.soulmatelights.com/gallery/819-colored-bursts , modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = min(SEG_W, 256U);  // prevents beatsin8_t parameter rollover when cols or rows > 256
  const int rows = min(SEG_H, 256U);

  if (SEGENV.call == 0) {
    SEGENV.aux0 = 0; // start with red hue
  }

  bool dot = SEGMENT.check3;
  bool grad = SEGMENT.check1;

  unsigned numLines = SEGMENT.intensity/16 + 1;

  SEGENV.aux0++;  // hue
  SEGMENT.fadeToBlackBy(40 - SEGMENT.check2 * 8);
  for (size_t i = 0; i < numLines; i++) {
    unsigned x1 = beatsin8_t(2 + SEGMENT.speed/16, 0, (cols - 1));
    unsigned x2 = beatsin8_t(1 + SEGMENT.speed/16, 0, (rows - 1));
    unsigned y1 = beatsin8_t(5 + SEGMENT.speed/16, 0, (cols - 1), 0, i * 24);
    unsigned y2 = beatsin8_t(3 + SEGMENT.speed/16, 0, (rows - 1), 0, i * 48 + 64);
    uint32_t color = ColorFromPalette(SEGPALETTE, i * 255 / numLines + (SEGENV.aux0&0xFF), 255, LINEARBLEND);

    unsigned xsteps = abs(int(x1) - int(y1)) + 1;
    unsigned ysteps = abs(int(x2) - int(y2)) + 1;
    unsigned steps = xsteps >= ysteps ? xsteps : ysteps;
    //Draw gradient line
    for (size_t j = 1; j <= steps; j++) {
      uint32_t rate = j * 255 / steps;
      int dx = lerp16by8(x1, y1, rate);
      int dy = lerp16by8(x2, y2, rate);
      //SEGMENT.setPixelColorXY(dx, dy, grad ? color_fade(color, (255-rate), true) : color); // use addPixelColorXY for different look
      SEGMENT.addPixelColorXY(dx, dy, color); // use setPixelColorXY for different look
      if (grad) SEGMENT.fadePixelColorXY(dx, dy, rate);
    }

    if (dot) { //add white point at the ends of line
      SEGMENT.setPixelColorXY(int(x1), int(x2), WHITE);
      SEGMENT.setPixelColorXY(int(y1), int(y2), DARKSLATEGRAY);
    }
  }
  SEGMENT.blur(SEGMENT.custom3>>1, SEGMENT.check2);
} // mode_2DColoredBursts()
static const char _data_FX_MODE_2DCOLOREDBURSTS[] PROGMEM = "Colored Bursts@Speed,# of lines,,,Blur,Gradient,Smear,Dots;;!;2;c3=16";


/////////////////////
//      2D DNA     //
/////////////////////
void mode_2Ddna(void) {         // dna originally by by ldirko at https://pastebin.com/pCkkkzcs. Updated by Preyy. WLED conversion by Andrew Tuline.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  SEGMENT.fadeToBlackBy(64);
  for (int i = 0; i < cols; i++) {
    SEGMENT.setPixelColorXY(i, beatsin8_t(SEGMENT.speed/8, 0, rows-1, 0, i*4    ), ColorFromPalette(SEGPALETTE, i*5+strip.now/17, beatsin8_t(5, 55, 255, 0, i*10), LINEARBLEND));
    SEGMENT.setPixelColorXY(i, beatsin8_t(SEGMENT.speed/8, 0, rows-1, 0, i*4+128), ColorFromPalette(SEGPALETTE, i*5+128+strip.now/17, beatsin8_t(5, 55, 255, 0, i*10+128), LINEARBLEND));
  }
  SEGMENT.blur(SEGMENT.intensity / (8 - (SEGMENT.check1 * 2)), SEGMENT.check1);
} // mode_2Ddna()
static const char _data_FX_MODE_2DDNA[] PROGMEM = "DNA@Scroll speed,Blur,,,,Smear;;!;2;ix=0";

/////////////////////////
//     2D DNA Spiral   //
/////////////////////////
void mode_2DDNASpiral() {               // By: ldirko  https://editor.soulmatelights.com/gallery/512-dna-spiral-variation , modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  unsigned speeds = SEGMENT.speed/2 + 7;
  unsigned freq = SEGMENT.intensity/8;

  uint32_t ms = strip.now / 20;
  SEGMENT.fadeToBlackBy(135);

  for (int i = 0; i < rows; i++) {
    int x  = beatsin8_t(speeds, 0, cols - 1, 0, i * freq) + beatsin8_t(speeds - 7, 0, cols - 1, 0, i * freq + 128);
    int x1 = beatsin8_t(speeds, 0, cols - 1, 0, 128 + i * freq) + beatsin8_t(speeds - 7, 0, cols - 1, 0, 128 + 64 + i * freq);
    unsigned hue = (i * 128 / rows) + ms;
    // skip every 4th row every now and then (fade it more)
    if ((i + ms / 8) & 3) {
      // draw a gradient line between x and x1
      x = x / 2; x1 = x1 / 2;
      unsigned steps = abs(x - x1) + 1;
      bool positive = (x1 >= x);                         // direction of drawing
      for (size_t k = 1; k <= steps; k++) {
        unsigned rate = k * 255 / steps;
        //unsigned dx = lerp8by8(x, x1, rate);
        unsigned dx = positive? (x + k-1) : (x - k+1);   // behaves the same as "lerp8by8" but does not create holes
        //SEGMENT.setPixelColorXY(dx, i, ColorFromPalette(SEGPALETTE, hue, 255, LINEARBLEND).nscale8_video(rate));
        SEGMENT.addPixelColorXY(dx, i, ColorFromPalette(SEGPALETTE, hue, 255, LINEARBLEND)); // use setPixelColorXY for different look
        SEGMENT.fadePixelColorXY(dx, i, rate);
      }
      SEGMENT.setPixelColorXY(x, i, DARKSLATEGRAY);
      SEGMENT.setPixelColorXY(x1, i, WHITE);
    }
  }
  SEGMENT.blur(((uint16_t)SEGMENT.custom1 * 3) / (6 + SEGMENT.check1), SEGMENT.check1);
} // mode_2DDNASpiral()
static const char _data_FX_MODE_2DDNASPIRAL[] PROGMEM = "DNA Spiral@Scroll speed,Y frequency,Blur,,,Smear;;!;2;c1=0";


/////////////////////////
//     2D Drift        //
/////////////////////////
void mode_2DDrift() {              // By: Stepko   https://editor.soulmatelights.com/gallery/884-drift , Modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  const int colsCenter = (cols>>1) + (cols%2);
  const int rowsCenter = (rows>>1) + (rows%2);

  SEGMENT.fadeToBlackBy(128);
  const float maxDim = MAX(cols, rows)/2;
  unsigned long t = strip.now / (32 - (SEGMENT.speed>>3));
  unsigned long t_20 = t/20; // softhack007: pre-calculating this gives about 10% speedup
  for (float i = 1.0f; i < maxDim; i += 0.25f) {
    float angle = radians(t * (maxDim - i));
    int mySin = sin_t(angle) * i;
    int myCos = cos_t(angle) * i;
    SEGMENT.setPixelColorXY(colsCenter + mySin, rowsCenter + myCos, ColorFromPalette(SEGPALETTE, (i * 20) + t_20, 255, LINEARBLEND));
    if (SEGMENT.check1) SEGMENT.setPixelColorXY(colsCenter + myCos, rowsCenter + mySin, ColorFromPalette(SEGPALETTE, (i * 20) + t_20, 255, LINEARBLEND));
  }
  SEGMENT.blur(SEGMENT.intensity>>(3 - SEGMENT.check2), SEGMENT.check2);
} // mode_2DDrift()
static const char _data_FX_MODE_2DDRIFT[] PROGMEM = "Drift@Rotation speed,Blur,,,,Twin,Smear;;!;2;ix=0";


//////////////////////////
//     2D Firenoise     //
//////////////////////////
void mode_2Dfirenoise(void) {               // firenoise2d. By Andrew Tuline. Yet another short routine.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  unsigned xscale = SEGMENT.intensity*4;
  unsigned yscale = SEGMENT.speed*8;
  unsigned indexx = 0;

  CRGBPalette16 pal = SEGMENT.check1 ? SEGPALETTE : CRGBPalette16(CRGB::Black,     CRGB::Black,      CRGB::Black,  CRGB::Black,
                                                                  CRGB::Red,       CRGB::Red,        CRGB::Red,    CRGB::DarkOrange,
                                                                  CRGB::DarkOrange,CRGB::DarkOrange, CRGB::Orange, CRGB::Orange,
                                                                  CRGB::Yellow,    CRGB::Orange,     CRGB::Yellow, CRGB::Yellow);
  for (int j=0; j < cols; j++) {
    for (int i=0; i < rows; i++) {
      indexx = perlin8(j*yscale*rows/255, i*xscale+strip.now/4);                                               // We're moving along our Perlin map.
      SEGMENT.setPixelColorXY(j, i, ColorFromPalette(pal, min(i*indexx/11, 225U), i*255/rows, LINEARBLEND));   // With that value, look up the 8 bit colour palette value and assign it to the current LED.    
    } // for i
  } // for j
} // mode_2Dfirenoise()
static const char _data_FX_MODE_2DFIRENOISE[] PROGMEM = "Firenoise@X scale,Y scale,,,,Palette;;!;2;pal=66";


//////////////////////////////
//     2D Frizzles          //
//////////////////////////////
void mode_2DFrizzles(void) {                 // By: Stepko https://editor.soulmatelights.com/gallery/640-color-frizzles , Modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  SEGMENT.fadeToBlackBy(16 + SEGMENT.check1 * 10);
  for (size_t i = 8; i > 0; i--) {
    SEGMENT.addPixelColorXY(beatsin8_t(SEGMENT.speed/8 + i, 0, cols - 1),
                            beatsin8_t(SEGMENT.intensity/8 - i, 0, rows - 1),
                            ColorFromPalette(SEGPALETTE, beatsin8_t(12, 0, 255), 255, LINEARBLEND));
  }
  SEGMENT.blur(SEGMENT.custom1 >> (3 + SEGMENT.check1), SEGMENT.check1);
} // mode_2DFrizzles()
static const char _data_FX_MODE_2DFRIZZLES[] PROGMEM = "Frizzles@X frequency,Y frequency,Blur,,,Smear;;!;2";


///////////////////////////////////////////
//   2D Cellular Automata Game of life   //
///////////////////////////////////////////
typedef struct Cell {
    uint8_t alive : 1, faded : 1, toggleStatus : 1, edgeCell: 1, oscillatorCheck : 1, spaceshipCheck : 1, unused : 2;
} Cell;

void mode_2Dgameoflife(void) { // Written by Ewoud Wijma, inspired by https://natureofcode.com/book/chapter-7-cellular-automata/ 
                                   // and https://github.com/DougHaber/nlife-color , Modified By: Brandon Butler
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up
  const int cols = SEG_W, rows = SEG_H;
  const unsigned maxIndex = cols * rows;

  if (!SEGENV.allocateData(SEGMENT.length() * sizeof(Cell))) FX_FALLBACK_STATIC; // allocation failed

  Cell *cells = reinterpret_cast<Cell*> (SEGENV.data);

  uint16_t& generation = SEGENV.aux0, &gliderLength = SEGENV.aux1; // rename aux variables for clarity
  bool mutate = SEGMENT.check3;
  uint8_t blur = map(SEGMENT.custom1, 0, 255, 255, 4);

  uint32_t bgColor    = SEGCOLOR(1);
  uint32_t birthColor = SEGMENT.color_from_palette(128, false, PALETTE_SOLID_WRAP, 255);

  bool setup = SEGENV.call == 0;
  if (setup) {
    // Calculate glider length LCM(rows,cols)*4 once
    unsigned a = rows, b = cols;
    while (b) { unsigned t = b; b = a % b; a = t; }
    gliderLength = (cols * rows / a) << 2;
  }

  if (abs(long(strip.now) - long(SEGENV.step)) > 2000) SEGENV.step = 0; // Timebase jump fix
  bool paused = SEGENV.step > strip.now;

  // Setup New Game of Life
  if ((!paused && generation == 0) || setup) {
    SEGENV.step = strip.now + 1280; // show initial state for 1.28 seconds
    generation = 1;
    paused = true;
    //Setup Grid
    memset(cells, 0, maxIndex * sizeof(Cell));

    for (unsigned i = 0; i < maxIndex; i++) {
      bool isAlive = !hw_random8(3); // ~33%
      cells[i].alive = isAlive;
      cells[i].faded = !isAlive;
      unsigned x = i % cols, y = i / cols;
      cells[i].edgeCell = (x == 0 || x == cols-1 || y == 0 || y == rows-1);

      SEGMENT.setPixelColor(i, isAlive ? SEGMENT.color_from_palette(hw_random8(), false, PALETTE_SOLID_WRAP, 0) : bgColor);
    }
  }

  if (paused || (strip.now - SEGENV.step < 1000 / map(SEGMENT.speed,0,255,1,42))) {
    // Redraw if paused or between updates to remove blur
    for (unsigned i = maxIndex; i--; ) {
      if (!cells[i].alive) {
        uint32_t cellColor = SEGMENT.getPixelColor(i);
        if (cellColor != bgColor) {
          uint32_t newColor;
          bool needsColor = false;
          if (cells[i].faded) { newColor = bgColor; needsColor = true; }
          else {
            uint32_t blended = color_blend(cellColor, bgColor, 2);
            if (blended == cellColor) { blended = bgColor; cells[i].faded = 1; }
            newColor = blended; needsColor = true;
          }
          if (needsColor) SEGMENT.setPixelColor(i, newColor);
        }
      }
    }
    return;
  }

  // Repeat detection
  bool updateOscillator = generation % 16 == 0;
  bool updateSpaceship  = gliderLength && generation % gliderLength == 0;
  bool repeatingOscillator = true, repeatingSpaceship = true, emptyGrid = true;

  unsigned cIndex = maxIndex-1;
  for (unsigned y = rows; y--; ) for (unsigned x = cols; x--; cIndex--) {
    Cell& cell = cells[cIndex];

    if (cell.alive) emptyGrid = false;
    if (cell.oscillatorCheck != cell.alive) repeatingOscillator = false;
    if (cell.spaceshipCheck  != cell.alive) repeatingSpaceship  = false;
    if (updateOscillator) cell.oscillatorCheck = cell.alive;
    if (updateSpaceship)  cell.spaceshipCheck  = cell.alive;

    unsigned neighbors = 0, aliveParents = 0, parentIdx[3];
    // Count alive neighbors
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) if (i || j) {
      int nX = x + j, nY = y + i;
      if (cell.edgeCell) {
        nX = (nX + cols) % cols;
        nY = (nY + rows) % rows;
      }
      unsigned nIndex = nX + nY * cols;
      Cell& neighbor = cells[nIndex];
      if (neighbor.alive) {
        neighbors++;
        if (!neighbor.toggleStatus && neighbors < 4) { // Alive and not dying
          parentIdx[aliveParents++] = nIndex;
        }
      }
    }

    uint32_t newColor;
    bool needsColor = false;

    if (cell.alive && (neighbors < 2 || neighbors > 3)) { // Loneliness or Overpopulation
      cell.toggleStatus = 1;
      if (blur == 255) cell.faded = 1;
      newColor = cell.faded ? bgColor : color_blend(SEGMENT.getPixelColor(cIndex), bgColor, blur);
      needsColor = true;
    }
    else if (!cell.alive) {
      byte mutationRoll = mutate ? hw_random8(128) : 1; // if 0: 3 neighbor births fail and 2 neighbor births mutate
      if ((neighbors == 3 && mutationRoll) || (mutate && neighbors == 2 && !mutationRoll)) { // Reproduction or Mutation
        cell.toggleStatus = 1;
        cell.faded = 0;

        if (aliveParents) {
          // Set color based on random neighbor
          unsigned parentIndex = parentIdx[hw_random8(aliveParents)];
          birthColor = SEGMENT.getPixelColor(parentIndex);
        }
        newColor = birthColor;
        needsColor = true;
      }
      else if (!cell.faded) {// No change, fade dead cells
          uint32_t cellColor = SEGMENT.getPixelColor(cIndex);
          uint32_t blended = color_blend(cellColor, bgColor, blur);
          if (blended == cellColor) { blended = bgColor; cell.faded = 1; }
          newColor = blended;
          needsColor = true;
      }
    }

    if (needsColor) SEGMENT.setPixelColor(cIndex, newColor);
  }
  // Loop through cells, if toggle, swap alive status
  for (unsigned i = maxIndex; i--; ) {
    cells[i].alive ^= cells[i].toggleStatus;
    cells[i].toggleStatus = 0;
  }

  if (repeatingOscillator || repeatingSpaceship || emptyGrid) {
    generation = 0; // reset on next call
    SEGENV.step += 1024; // pause final generation for ~1 second
  }
  else {
    ++generation;
    SEGENV.step = strip.now;
  }
} // mode_2Dgameoflife()
static const char _data_FX_MODE_2DGAMEOFLIFE[] PROGMEM = "Game Of Life@!,,Blur,,,,,Mutation;!,!;!;2;pal=11,sx=128";


/////////////////////////
//     2D Hiphotic     //
/////////////////////////
void mode_2DHiphotic() {                        //  By: ldirko  https://editor.soulmatelights.com/gallery/810 , Modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  const uint32_t a = strip.now / ((SEGMENT.custom3>>1)+1);

  for (int x = 0; x < cols; x++) {
    for (int y = 0; y < rows; y++) {
      SEGMENT.setPixelColorXY(x, y, SEGMENT.color_from_palette(sin8_t(cos8_t(x * SEGMENT.speed/16 + a / 3) + sin8_t(y * SEGMENT.intensity/16 + a / 4) + a), false, PALETTE_SOLID_WRAP, 0));
    }
  }
} // mode_2DHiphotic()
static const char _data_FX_MODE_2DHIPHOTIC[] PROGMEM = "Hiphotic@X scale,Y scale,,,Speed;!;!;2";


/////////////////////////
//     2D Julia        //
/////////////////////////
// Sliders are:
// intensity = Maximum number of iterations per pixel.
// Custom1 = Location of X centerpoint
// Custom2 = Location of Y centerpoint
// Custom3 = Size of the area (small value = smaller area)
typedef struct Julia {
  float xcen;
  float ycen;
  float xymag;
} julia;

void mode_2DJulia(void) {                           // An animated Julia set by Andrew Tuline.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (!SEGENV.allocateData(sizeof(julia))) FX_FALLBACK_STATIC;
  Julia* julias = reinterpret_cast<Julia*>(SEGENV.data);

  float reAl;
  float imAg;

  if (SEGENV.call == 0) {           // Reset the center if we've just re-started this animation.
    julias->xcen = 0.;
    julias->ycen = 0.;
    julias->xymag = 1.0;

    SEGMENT.custom1 = 128;              // Make sure the location widgets are centered to start.
    SEGMENT.custom2 = 128;
    SEGMENT.custom3 = 16;
    SEGMENT.intensity = 24;
  }

  julias->xcen  = julias->xcen  + (float)(SEGMENT.custom1 - 128)/100000.f;
  julias->ycen  = julias->ycen  + (float)(SEGMENT.custom2 - 128)/100000.f;
  julias->xymag = julias->xymag + (float)((SEGMENT.custom3 - 16)<<3)/100000.f; // reduced resolution slider
  if (julias->xymag < 0.01f) julias->xymag = 0.01f;
  if (julias->xymag > 1.0f) julias->xymag = 1.0f;

  float xmin = julias->xcen - julias->xymag;
  float xmax = julias->xcen + julias->xymag;
  float ymin = julias->ycen - julias->xymag;
  float ymax = julias->ycen + julias->xymag;

  // Whole set should be within -1.2,1.2 to -.8 to 1.
  xmin = constrain(xmin, -1.2f, 1.2f);
  xmax = constrain(xmax, -1.2f, 1.2f);
  ymin = constrain(ymin, -0.8f, 1.0f);
  ymax = constrain(ymax, -0.8f, 1.0f);

  float dx;                       // Delta x is mapped to the matrix size.
  float dy;                       // Delta y is mapped to the matrix size.

  int maxIterations = 15;         // How many iterations per pixel before we give up. Make it 8 bits to match our range of colours.
  float maxCalc = 16.0;           // How big is each calculation allowed to be before we give up.

  maxIterations = SEGMENT.intensity/2;


  // Resize section on the fly for some animaton.
  reAl = -0.94299f;               // PixelBlaze example
  imAg = 0.3162f;

  reAl += (float)sin16_t(strip.now * 34) / 655340.f;
  imAg += (float)sin16_t(strip.now * 26) / 655340.f;

  dx = (xmax - xmin) / (cols);     // Scale the delta x and y values to our matrix size.
  dy = (ymax - ymin) / (rows);

  // Start y
  float y = ymin;
  for (int j = 0; j < rows; j++) {

    // Start x
    float x = xmin;
    for (int i = 0; i < cols; i++) {

      // Now we test, as we iterate z = z^2 + c does z tend towards infinity?
      float a = x;
      float b = y;
      int iter = 0;

      while (iter < maxIterations) {    // Here we determine whether or not we're out of bounds.
        float aa = a * a;
        float bb = b * b;
        float len = aa + bb;
        if (len > maxCalc) {            // |z| = sqrt(a^2+b^2) OR z^2 = a^2+b^2 to save on having to perform a square root.
          break;  // Bail
        }

       // This operation corresponds to z -> z^2+c where z=a+ib c=(x,y). Remember to use 'foil'.
        b = 2*a*b + imAg;
        a = aa - bb + reAl;
        iter++;
      } // while

      // We color each pixel based on how long it takes to get to infinity, or black if it never gets there.
      if (iter == maxIterations) {
        SEGMENT.setPixelColorXY(i, j, 0);
      } else {
        SEGMENT.setPixelColorXY(i, j, SEGMENT.color_from_palette(iter*255/maxIterations, false, PALETTE_SOLID_WRAP, 0));
      }
      x += dx;
    }
    y += dy;
  }
  if(SEGMENT.check1)
    SEGMENT.blur(100, true);
} // mode_2DJulia()
static const char _data_FX_MODE_2DJULIA[] PROGMEM = "Julia@,Max iterations per pixel,X center,Y center,Area size, Blur;!;!;2;ix=24,c1=128,c2=128,c3=16";


//////////////////////////////
//     2D Lissajous         //
//////////////////////////////
void mode_2DLissajous(void) {            // By: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  SEGMENT.fadeToBlackBy(SEGMENT.intensity);
  uint_fast16_t phase = (strip.now * (1 + SEGENV.custom3)) /32;  // allow user to control rotation speed

  //for (int i=0; i < 4*(cols+rows); i ++) {
  for (int i=0; i < 256; i ++) {
    //float xlocn = float(sin8_t(now/4+i*(SEGMENT.speed>>5))) / 255.0f;
    //float ylocn = float(cos8_t(now/4+i*2)) / 255.0f;
    uint_fast8_t xlocn = sin8_t(phase/2 + (i*SEGMENT.speed)/32);
    uint_fast8_t ylocn = cos8_t(phase/2 + i*2);
    xlocn = (cols < 2) ? 1 : (map(2*xlocn, 0,511, 0,2*(cols-1)) +1) /2;    // softhack007: "(2* ..... +1) /2" for proper rounding
    ylocn = (rows < 2) ? 1 : (map(2*ylocn, 0,511, 0,2*(rows-1)) +1) /2;    // "rows > 1" is needed to avoid div/0 in map()
    SEGMENT.setPixelColorXY((uint8_t)xlocn, (uint8_t)ylocn, SEGMENT.color_from_palette(strip.now/100+i, false, PALETTE_SOLID_WRAP, 0));
  }
  SEGMENT.blur(SEGMENT.custom1 >> (1 + SEGMENT.check1 * 3), SEGMENT.check1);
} // mode_2DLissajous()
static const char _data_FX_MODE_2DLISSAJOUS[] PROGMEM = "Lissajous@X frequency,Fade rate,Blur,,Speed,Smear;!;!;2;c1=0";


///////////////////////
//    2D Matrix      //
///////////////////////
void mode_2Dmatrix(void) {                  // Matrix2D. By Jeremy Williams. Adapted by Andrew Tuline & improved by merkisoft and ewowi, and softhack007.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  const auto XY = [&](int x, int y) { return (x%cols) + (y%rows) * cols; };

  unsigned dataSize = (SEGMENT.length()+7) >> 3; //1 bit per LED for trails
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
    SEGENV.step = 0;
  }

  uint8_t fade = map(SEGMENT.custom1, 0, 255, 30, 250);    // equals trail size
  uint8_t speed = (256-SEGMENT.speed) >> map(min(rows, 150), 0, 150, 0, 3);    // slower speeds for small displays

  uint32_t spawnColor;
  uint32_t trailColor;
  if (SEGMENT.check1) {
    spawnColor = SEGCOLOR(0);
    trailColor = SEGCOLOR(1);
  } else {
    spawnColor = RGBW32(gamma8inv(175), gamma8inv(255), gamma8inv(175), 0); // use gamma inversion to restor original pre 16.0 looks
    trailColor = RGBW32(gamma8inv(27),  gamma8inv(130), gamma8inv(39),  0);
  }

  bool emptyScreen = true;
  if (strip.now - SEGENV.step >= speed) {
    SEGENV.step = strip.now;
    // move pixels one row down. Falling codes keep color and add trail pixels; all others pixels are faded
    // TODO: it would be better to paint trails idividually instead of relying on fadeToBlackBy()
    SEGMENT.fadeToBlackBy(fade);
    for (int row = rows-1; row >= 0; row--) {
      for (int col = 0; col < cols; col++) {
        unsigned index = XY(col, row) >> 3;
        unsigned bitNum = XY(col, row) & 0x07;
        if (bitRead(SEGENV.data[index], bitNum)) {
          SEGMENT.setPixelColorXY(col, row, trailColor);  // create trail
          bitClear(SEGENV.data[index], bitNum);
          if (row < rows-1) {
            SEGMENT.setPixelColorXY(col, row+1, spawnColor);
            index = XY(col, row+1) >> 3;
            bitNum = XY(col, row+1) & 0x07;
            bitSet(SEGENV.data[index], bitNum);
            emptyScreen = false;
          }
        }
      }
    }

    // spawn new falling code
    if (hw_random8() <= SEGMENT.intensity || emptyScreen) {
      uint8_t spawnX = hw_random8(cols);
      SEGMENT.setPixelColorXY(spawnX, 0, spawnColor);
      // update hint for next run
      unsigned index = XY(spawnX, 0) >> 3;
      unsigned bitNum = XY(spawnX, 0) & 0x07;
      bitSet(SEGENV.data[index], bitNum);
    }
  }
} // mode_2Dmatrix()
static const char _data_FX_MODE_2DMATRIX[] PROGMEM = "Matrix@!,Spawning rate,Trail,,,Custom color;Spawn,Trail;;2";


/////////////////////////
//     2D Metaballs    //
/////////////////////////
void mode_2Dmetaballs(void) {   // Metaballs by Stefan Petrick. Cannot have one of the dimensions be 2 or less. Adapted by Andrew Tuline.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  float speed = 0.25f * (1+(SEGMENT.speed>>6));

  // get some 2 random moving points
  int x2 = map(perlin8(strip.now * speed, 25355, 685), 0, 255, 0, cols-1);
  int y2 = map(perlin8(strip.now * speed, 355, 11685), 0, 255, 0, rows-1);

  int x3 = map(perlin8(strip.now * speed, 55355, 6685), 0, 255, 0, cols-1);
  int y3 = map(perlin8(strip.now * speed, 25355, 22685), 0, 255, 0, rows-1);

  // and one Lissajou function
  int x1 = beatsin8_t(23 * speed, 0, cols-1);
  int y1 = beatsin8_t(28 * speed, 0, rows-1);
  int baseDist = (max(cols, rows) <= 32) ? 1000 : (max(cols, rows) <= 48) ? 1800: 4800; // use larger distance calibration for big panels

  for (int y = 0; y < rows; y++) {
    for (int x = 0; x < cols; x++) {
      // calculate distances of the 3 points from actual pixel
      // and add them together with weightening
      unsigned dx = abs(x - x1);
      unsigned dy = abs(y - y1);
      unsigned dist = 2 * sqrt32_bw((dx * dx) + (dy * dy));

      dx = abs(x - x2);
      dy = abs(y - y2);
      dist += sqrt32_bw((dx * dx) + (dy * dy));

      dx = abs(x - x3);
      dy = abs(y - y3);
      dist += sqrt32_bw((dx * dx) + (dy * dy));

      // inverse result
      int color = dist ? baseDist / dist : 255;

      // map color between thresholds
      if (color > 0 and color < 60) {
        SEGMENT.setPixelColorXY(x, y, SEGMENT.color_from_palette(map(color * 9, 9, 531, 0, 255), false, PALETTE_SOLID_WRAP, 0));
      } else {
        SEGMENT.setPixelColorXY(x, y, SEGMENT.color_from_palette(0, false, PALETTE_SOLID_WRAP, 0));
      }
      // show the 3 points, too
      SEGMENT.setPixelColorXY(x1, y1, WHITE);
      SEGMENT.setPixelColorXY(x2, y2, WHITE);
      SEGMENT.setPixelColorXY(x3, y3, WHITE);
    }
  }
} // mode_2Dmetaballs()
static const char _data_FX_MODE_2DMETABALLS[] PROGMEM = "Metaballs@!;;!;2";


//////////////////////
//    2D Noise      //
//////////////////////
void mode_2Dnoise(void) {                  // By Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  const unsigned scale  = SEGMENT.intensity+2;

  for (int y = 0; y < rows; y++) {
    for (int x = 0; x < cols; x++) {
      uint8_t pixelHue8 = perlin8(x * scale, y * scale, strip.now / (16 - SEGMENT.speed/16));
      SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, pixelHue8));
    }
  }
} // mode_2Dnoise()
static const char _data_FX_MODE_2DNOISE[] PROGMEM = "Noise2D@!,Scale;;!;2";


//////////////////////////////
//     2D Plasma Ball       //
//////////////////////////////
void mode_2DPlasmaball(void) {                   // By: Stepko https://editor.soulmatelights.com/gallery/659-plasm-ball , Modified by: Andrew Tuline, optimized by: softhack007
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = min(SEG_H, 256U); // effect does not support more than 256 pixel rows
  uint8_t noisebuf[256];

  unsigned noiseInterval=30;
  // scale noise interval down for larger dimensions, so the look stays similar to 28x28
  const unsigned minDim = min(cols,rows);
  if (minDim > 28) {
    noiseInterval = (30 * 28 + 15) / minDim;         // scale interval so that 30 * 28 = noiseInterval * minDim
    noiseInterval = constrain(noiseInterval, 5, 32); // keep the result in a useful range
  }

  SEGMENT.fadeToBlackBy(SEGMENT.custom1>>2);
  uint_fast32_t t = (strip.now * 8) / (256 - SEGMENT.speed);  // optimized to avoid float

  // cache for inner loop noise, so we avoid calculating the same values for each row
  for (int j = 0; j < rows; j++) noisebuf[j] = perlin8(t, j * noiseInterval, t);

  for (int i = 0; i < cols; i++) {
    unsigned colNoise = perlin8(i * noiseInterval, t, t);
    int yShift = map(colNoise, 0, 255, 0, rows-1);        // column-driven wobble moves lines vertically
    for (int j = 0; j < rows; j++) {
      unsigned rowNoise = noisebuf[j];                    // use cached noise - 50% speedup
      int xShift = map(rowNoise, 0, 255, 0, cols-1);      // row-driven wobble moves lines horizontally
      // position relative to the panel center (plus wobble)
      int dx = i + xShift - cols;
      int dy = j + yShift - rows;

      bool isLit = (abs(dx - dy) < 2) ||
                   (abs(dx + dy + 1) < 2) ||
                   (dx == 0) || (dx == -1) ||
                   (dy == 0) || (dy == -1);
      if (isLit) SEGMENT.addPixelColorXY(i, j, ColorFromPalette(SEGPALETTE, beat8(5), colNoise, LINEARBLEND)); // optimization: only add non-black pixels 
    }
  }
  SEGMENT.blur(SEGMENT.custom2>>5);
} // mode_2DPlasmaball()
static const char _data_FX_MODE_2DPLASMABALL[] PROGMEM = "Plasma Ball@Speed,,Fade,Blur;;!;2";


////////////////////////////////
//  2D Polar Lights           //
////////////////////////////////

void mode_2DPolarLights(void) {        // By: Kostyantyn Matviyevskyy  https://editor.soulmatelights.com/gallery/762-polar-lights , Modified by: Andrew Tuline & @dedehai (palette support)
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  const int rows2 = (rows+1) / 2;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
    SEGENV.step = 0;
  }

  // size-based mappings
  float adjustHeight = (rows > 32) ? 12.0f * 32.0f / rows : mapf(max(rows, 8), 8, 32, 28, 12); // scale height inversely for larger matrices
  unsigned adjustHeight256 = adjustHeight * 256.0f;                                            // speedup for in inner loop

  unsigned adjScale = (cols > 64) ? (112 * 64) / cols : map(max(cols, 8), 8, 64, 310, 63);     // reduced scaling on larger matrices
  adjScale          = constrain(adjScale, 31, 310);                                            // keep scale in a meaningful range
  unsigned rowScale = map(SEGMENT.intensity, 0, 255, (rows <= 48) ? 30 : 18, adjScale);        // extended range on larger matrices
  int speedScale    = map(SEGMENT.speed, 0, 255, (cols <= 48) ? 128 : 196, 16);                // slightly slow down on larger matrices

  unsigned pixelCount = SEGENV.step;
  for (int x = 0; x < cols; x++) {
    for (int y = 0; y < rows; y++) {
      pixelCount++;
      uint8_t palindex = qsub8(perlin8((pixelCount%2) + x * rowScale, y * 16 + pixelCount % 16, pixelCount / speedScale), unsigned(abs(rows2 - y) * adjustHeight256) >> 8);
      uint8_t palbrightness = palindex;
      if(SEGMENT.check1) palindex = 255 - palindex; //flip palette
      SEGMENT.setPixelColorXY(x, y, SEGMENT.color_from_palette(palindex, false, false, 255, palbrightness));
    }
  }
  SEGENV.step += min(768, cols*rows); // limit speed to match original effect at 32x24
} // mode_2DPolarLights()
static const char _data_FX_MODE_2DPOLARLIGHTS[] PROGMEM = "Polar Lights@!,Scale,,,,Flip Palette;;!;2;pal=71";


/////////////////////////
//     2D Pulser       //
/////////////////////////
void mode_2DPulser(void) {                       // By: ldirko   https://editor.soulmatelights.com/gallery/878-pulse-test , modifed by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  SEGMENT.fadeToBlackBy(8 - (SEGMENT.intensity>>5));
  uint32_t a = strip.now / (18 - SEGMENT.speed / 16);
  int x = (a / 14) % cols;
  int y = map((sin8_t(a * 5) + sin8_t(a * 4) + sin8_t(a * 2)), 0, 765, rows-1, 0);
  SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, map(y, 0, rows-1, 0, 255), 255, LINEARBLEND));

  SEGMENT.blur(SEGMENT.intensity>>4);
} // mode_2DPulser()
static const char _data_FX_MODE_2DPULSER[] PROGMEM = "Pulser@!,Blur;;!;2";


/////////////////////////
//     2D Sindots      //
/////////////////////////
void mode_2DSindots(void) {                             // By: ldirko   https://editor.soulmatelights.com/gallery/597-sin-dots , modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  SEGMENT.fadeToBlackBy((SEGMENT.custom1>>3) + (SEGMENT.check1 * 24));

  byte t1 = strip.now / (257 - SEGMENT.speed); // 20;
  byte t2 = sin8_t(t1) / 4 * 2;
  for (int i = 0; i < 13; i++) {
    int x = sin8_t(t1 + i * SEGMENT.intensity/8)*(cols-1)/255;  // max index now 255x15/255=15!
    int y = sin8_t(t2 + i * SEGMENT.intensity/8)*(rows-1)/255;  // max index now 255x15/255=15!
    SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, i * 255 / 13, 255, LINEARBLEND));
  }
  SEGMENT.blur(SEGMENT.custom2 >> (3 + SEGMENT.check1), SEGMENT.check1);
} // mode_2DSindots()
static const char _data_FX_MODE_2DSINDOTS[] PROGMEM = "Sindots@!,Dot distance,Fade rate,Blur,,Smear;;!;2;";


//////////////////////////////
//     2D Squared Swirl     //
//////////////////////////////
// custom3 affects the blur amount.
void mode_2Dsquaredswirl(void) {            // By: Mark Kriegsman. https://gist.github.com/kriegsman/368b316c55221134b160
                                                          // Modifed by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  const uint8_t kBorderWidth = 2;

  SEGMENT.fadeToBlackBy(1 + SEGMENT.intensity / 5);
  SEGMENT.blur(SEGMENT.custom3>>1);

  // Use two out-of-sync sine waves
  int i = beatsin8_t(19, kBorderWidth, cols-kBorderWidth);
  int j = beatsin8_t(22, kBorderWidth, cols-kBorderWidth);
  int k = beatsin8_t(17, kBorderWidth, cols-kBorderWidth);
  int m = beatsin8_t(18, kBorderWidth, rows-kBorderWidth);
  int n = beatsin8_t(15, kBorderWidth, rows-kBorderWidth);
  int p = beatsin8_t(20, kBorderWidth, rows-kBorderWidth);

  SEGMENT.addPixelColorXY(i, m, ColorFromPalette(SEGPALETTE, strip.now/29, 255, LINEARBLEND));
  SEGMENT.addPixelColorXY(j, n, ColorFromPalette(SEGPALETTE, strip.now/41, 255, LINEARBLEND));
  SEGMENT.addPixelColorXY(k, p, ColorFromPalette(SEGPALETTE, strip.now/73, 255, LINEARBLEND));
} // mode_2Dsquaredswirl()
static const char _data_FX_MODE_2DSQUAREDSWIRL[] PROGMEM = "Squared Swirl@,Fade,,,Blur;;!;2";


//////////////////////////////
//     2D Sun Radiation     //
//////////////////////////////
void mode_2DSunradiation(void) {                   // By: ldirko https://editor.soulmatelights.com/gallery/599-sun-radiation  , modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (!SEGENV.allocateData(sizeof(int8_t)*(cols+2)*(rows+2))) FX_FALLBACK_STATIC; //allocation failed
  int8_t *bump = reinterpret_cast<int8_t*>(SEGENV.data);

  const int minSize = min(cols, rows);
  const int magnify = (minSize <= 32) ? 8 : (minSize < 64) ? 46 : 56; // original effect used 8
  int downscale = (minSize > 42) ? (minSize > 63) ? 2 : 3 : 4;        // more detailed bumpmap for larger fixtures  - original effect used 4

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  unsigned long t = strip.now / 4;
  unsigned index = 0;
  uint8_t someVal = SEGMENT.speed/4;             // Was 25.
  for (int j = 0; j < (rows + 2); j++) {
    for (int i = 0; i < (cols + 2); i++) {
      int8_t col = ((int16_t)perlin8(i * someVal, j * someVal, t) - 127) / downscale;
      bump[index++] = col;
    }
  }

  int yindex = cols + 3;
  int vly = -(rows / 2 + 1);
  for (int y = 0; y < rows; y++) {
    ++vly;
    int vlx = -(cols / 2 + 1);
    for (int x = 0; x < cols; x++) {
      ++vlx;
      int nx = int(bump[x + yindex + 1]) - int(bump[x + yindex - 1]);
      int ny = int(bump[x + yindex + (cols + 2)]) - int(bump[x + yindex - (cols + 2)]);
      unsigned difx = min(abs(vlx * 7 - nx), 255);  // abs8 does not work for numbers >127
      unsigned dify = min(abs(vly * 7 - ny), 255);
      int temp = difx * difx + dify * dify;
      int col = 255 - temp / magnify; // size adjusts to matrix dimensions
      if (col < 0) col = 0;
      SEGMENT.setPixelColorXY(x, y, HeatColor(col / (3.0f-(float)(SEGMENT.intensity)/128.f)));
    }
    yindex += (cols + 2);
  }
} // mode_2DSunradiation()
static const char _data_FX_MODE_2DSUNRADIATION[] PROGMEM = "Sun Radiation@Variance,Brightness;;;2";


/////////////////////////
//     2D Tartan       //
/////////////////////////
void mode_2Dtartan(void) {          // By: Elliott Kember  https://editor.soulmatelights.com/gallery/3-tartan , Modified by: Andrew Tuline
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  uint8_t hue, bri;
  size_t intensity;
  int offsetX = beatsin16_t(3, -360, 360);
  int offsetY = beatsin16_t(2, -360, 360);
  int sharpness = SEGMENT.custom3 / 8; // 0-3

  for (int x = 0; x < cols; x++) {
    for (int y = 0; y < rows; y++) {
      hue = x * beatsin16_t(10, 1, 10) + offsetY;
      intensity = bri = sin8_t(x * SEGMENT.speed/2 + offsetX);
      for (int i=0; i<sharpness; i++) intensity *= bri;
      intensity >>= 8*sharpness;
      SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, hue, intensity, LINEARBLEND));
      hue = y * 3 + offsetX;
      intensity = bri = sin8_t(y * SEGMENT.intensity/2 + offsetY);
      for (int i=0; i<sharpness; i++) intensity *= bri;
      intensity >>= 8*sharpness;
      SEGMENT.addPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, hue, intensity, LINEARBLEND));
    }
  }
} // mode_2DTartan()
static const char _data_FX_MODE_2DTARTAN[] PROGMEM = "Tartan@X scale,Y scale,,,Sharpness;;!;2";


/////////////////////////
//     2D spaceships   //
/////////////////////////
void mode_2Dspaceships(void) {    //// Space ships by stepko (c)05.02.21 [https://editor.soulmatelights.com/gallery/639-space-ships], adapted by Blaz Kristan (AKA blazoncek)
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  uint32_t tb = strip.now >> 12;  // every ~4s
  if (tb > SEGENV.step) {
    int dir = ++SEGENV.aux0;
    dir  += (int)hw_random8(3)-1;
    if      (dir > 7) SEGENV.aux0 = 0;
    else if (dir < 0) SEGENV.aux0 = 7;
    else              SEGENV.aux0 = dir;
    SEGENV.step = tb + hw_random8(4);
  }

  SEGMENT.fadeToBlackBy(map(SEGMENT.speed, 0, 255, 248, 16));
  SEGMENT.move(SEGENV.aux0, 1);

  for (size_t i = 0; i < 8; i++) {
    int x = beatsin8_t(12 + i, 2, cols - 3);
    int y = beatsin8_t(15 + i, 2, rows - 3);
    uint32_t color = ColorFromPalette(SEGPALETTE, beatsin8_t(12 + i, 0, 255), 255);
    SEGMENT.addPixelColorXY(x, y, color);
    if (cols > 24 || rows > 24) {
      SEGMENT.addPixelColorXY(x+1, y, color);
      SEGMENT.addPixelColorXY(x-1, y, color);
      SEGMENT.addPixelColorXY(x, y+1, color);
      SEGMENT.addPixelColorXY(x, y-1, color);
    }
  }
  SEGMENT.blur(SEGMENT.intensity >> 3, SEGMENT.check1);
}
static const char _data_FX_MODE_2DSPACESHIPS[] PROGMEM = "Spaceships@!,Blur,,,,Smear;;!;2";


/////////////////////////
//     2D Crazy Bees   //
/////////////////////////
//// Crazy bees by stepko (c)12.02.21 [https://editor.soulmatelights.com/gallery/651-crazy-bees], adapted by Blaz Kristan (AKA blazoncek), improved by @dedehai
#define MAX_BEES 8
void mode_2Dcrazybees(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  byte n = MIN(MAX_BEES, (rows * cols) / 256 + 1);

  typedef struct Bee {
    uint16_t posX, posY, aimX, aimY;
    int16_t deltaX, deltaY, signX, signY, error;
    uint8_t hue;
    void aimed(uint16_t w, uint16_t h) {
      //prng.setSeed(millis());
      aimX   = prng.random16(0, w);
      aimY   = prng.random16(0, h);
      hue    = prng.random8();
      deltaX = abs(aimX - posX);
      deltaY = abs(aimY - posY);
      signX  = posX < aimX ? 1 : -1;
      signY  = posY < aimY ? 1 : -1;
      error  = deltaX - deltaY;
    };
  } bee_t;

  if (!SEGENV.allocateData(sizeof(bee_t)*MAX_BEES)) FX_FALLBACK_STATIC; //allocation failed
  bee_t *bee = reinterpret_cast<bee_t*>(SEGENV.data);

  if (SEGENV.call == 0) {
    prng.setSeed(strip.now);
    SEGENV.step = unsigned(strip.now - 1024);  // triggers immediate redraw without waiting
    for (size_t i = 0; i < n; i++) {
      bee[i].posX = prng.random16(0, cols);
      bee[i].posY = prng.random16(0, rows);
      bee[i].aimed(cols, rows);
    }
  }

  unsigned waitTime = (FRAMETIME * 16 / ((SEGMENT.speed>>4)+1));  // use time difference to prevent freeze when time jumps
  if (unsigned(strip.now - SEGENV.step) >= waitTime) {            // also catches strip.now < SEGENV.step (timebase jump or rollover)
    SEGENV.step = strip.now;
    SEGMENT.fadeToBlackBy(32 + ((SEGMENT.check1*SEGMENT.intensity) / 25));
    SEGMENT.blur(SEGMENT.intensity / (2 + SEGMENT.check1 * 9), SEGMENT.check1);
    for (size_t i = 0; i < n; i++) {
      uint32_t flowerCcolor = SEGMENT.color_from_palette(bee[i].hue, false, true, 255);
      SEGMENT.addPixelColorXY(bee[i].aimX + 1, bee[i].aimY, flowerCcolor);
      SEGMENT.addPixelColorXY(bee[i].aimX, bee[i].aimY + 1, flowerCcolor);
      SEGMENT.addPixelColorXY(bee[i].aimX - 1, bee[i].aimY, flowerCcolor);
      SEGMENT.addPixelColorXY(bee[i].aimX, bee[i].aimY - 1, flowerCcolor);
      if (bee[i].posX != bee[i].aimX || bee[i].posY != bee[i].aimY) {
        SEGMENT.setPixelColorXY(bee[i].posX, bee[i].posY, CRGB(CHSV(bee[i].hue, 60, 255)));
        int error2 = bee[i].error * 2;
        if (error2 > -bee[i].deltaY) {
          bee[i].error -= bee[i].deltaY;
          bee[i].posX += bee[i].signX;
        }
        if (error2 < bee[i].deltaX) {
          bee[i].error += bee[i].deltaX;
          bee[i].posY += bee[i].signY;
        }
      } else {
        bee[i].aimed(cols, rows);
      }
    }
  }
}
static const char _data_FX_MODE_2DCRAZYBEES[] PROGMEM = "Crazy Bees@!,Blur,,,,Smear;;!;2;pal=11,ix=0";
#undef MAX_BEES

#ifdef WLED_PS_DONT_REPLACE_2D_FX
/////////////////////////
//     2D Ghost Rider  //
/////////////////////////
//// Ghost Rider by stepko (c)2021 [https://editor.soulmatelights.com/gallery/716-ghost-rider], adapted by Blaz Kristan (AKA blazoncek)
#define LIGHTERS_AM 64  // max lighters (adequate for 32x32 matrix)
void mode_2Dghostrider(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  typedef struct Lighter {
    int16_t  gPosX;
    int16_t  gPosY;
    uint16_t gAngle;
    int8_t   angleSpeed;
    uint16_t lightersPosX[LIGHTERS_AM];
    uint16_t lightersPosY[LIGHTERS_AM];
    uint16_t Angle[LIGHTERS_AM];
    uint16_t time[LIGHTERS_AM];
    bool     reg[LIGHTERS_AM];
    int8_t   Vspeed;
  } lighter_t;

  if (!SEGENV.allocateData(sizeof(lighter_t))) FX_FALLBACK_STATIC; //allocation failed
  lighter_t *lighter = reinterpret_cast<lighter_t*>(SEGENV.data);

  const size_t maxLighters = min(cols + rows, LIGHTERS_AM);

  if (SEGENV.aux0 != cols || SEGENV.aux1 != rows) {
    SEGENV.aux0 = cols;
    SEGENV.aux1 = rows;
    SEGENV.step = unsigned(strip.now - 1024);  // triggers immediate redraw without waiting
    lighter->angleSpeed = hw_random8(0,20) - 10;
    lighter->gAngle = hw_random16();
    lighter->Vspeed = 5;
    lighter->gPosX = (cols/2) * 10;
    lighter->gPosY = (rows/2) * 10;
    for (size_t i = 0; i < maxLighters; i++) {
      lighter->lightersPosX[i] = lighter->gPosX;
      lighter->lightersPosY[i] = lighter->gPosY + i;
      lighter->time[i] = i * 2;
      lighter->reg[i] = false;
    }
  }

  unsigned waitTime = max(2, 1024 / (cols+rows));        // use time difference to prevent freeze when time jumps
  if (unsigned(strip.now - SEGENV.step) >= waitTime) {   // also catches strip.now < SEGENV.step (timebase jump or rollover)
    SEGENV.step = strip.now;

    SEGMENT.fadeToBlackBy((SEGMENT.speed>>2)+64);

    CRGB color = CRGB::White;
    SEGMENT.wu_pixel(lighter->gPosX * 256 / 10, lighter->gPosY * 256 / 10, color);

    lighter->gPosX += lighter->Vspeed * sin_t(radians(lighter->gAngle));
    lighter->gPosY += lighter->Vspeed * cos_t(radians(lighter->gAngle));
    lighter->gAngle += lighter->angleSpeed;
    if (lighter->gPosX < 0)               lighter->gPosX = (cols - 1) * 10;
    if (lighter->gPosX > (cols - 1) * 10) lighter->gPosX = 0;
    if (lighter->gPosY < 0)               lighter->gPosY = (rows - 1) * 10;
    if (lighter->gPosY > (rows - 1) * 10) lighter->gPosY = 0;
    for (size_t i = 0; i < maxLighters; i++) {
      lighter->time[i] += hw_random8(5, 20);
      if (lighter->time[i] >= 255 ||
        (lighter->lightersPosX[i] <= 0) ||
          (lighter->lightersPosX[i] >= (cols - 1) * 10) ||
          (lighter->lightersPosY[i] <= 0) ||
          (lighter->lightersPosY[i] >= (rows - 1) * 10)) {
        lighter->reg[i] = true;
      }
      if (lighter->reg[i]) {
        lighter->lightersPosY[i] = lighter->gPosY;
        lighter->lightersPosX[i] = lighter->gPosX;
        lighter->Angle[i] = lighter->gAngle + ((int)hw_random8(20) - 10);
        lighter->time[i] = 0;
        lighter->reg[i] = false;
      } else {
        lighter->lightersPosX[i] += -7 * sin_t(radians(lighter->Angle[i]));
        lighter->lightersPosY[i] += -7 * cos_t(radians(lighter->Angle[i]));
      }
      SEGMENT.wu_pixel(lighter->lightersPosX[i] * 256 / 10, lighter->lightersPosY[i] * 256 / 10, ColorFromPalette(SEGPALETTE, (256 - lighter->time[i])));
    }
    SEGMENT.blur(SEGMENT.intensity>>3);
  }
}
static const char _data_FX_MODE_2DGHOSTRIDER[] PROGMEM = "Ghost Rider@Fade rate,Blur;;!;2";
#undef LIGHTERS_AM

////////////////////////////
//     2D Floating Blobs  //
////////////////////////////
//// Floating Blobs by stepko (c)2021 [https://editor.soulmatelights.com/gallery/573-blobs], adapted by Blaz Kristan (AKA blazoncek)
#define MAX_BLOBS 8
void mode_2Dfloatingblobs(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  typedef struct Blob {
    float x[MAX_BLOBS], y[MAX_BLOBS];
    float sX[MAX_BLOBS], sY[MAX_BLOBS]; // speed
    float r[MAX_BLOBS];
    bool grow[MAX_BLOBS];
    byte color[MAX_BLOBS];
  } blob_t;

  size_t Amount = (SEGMENT.intensity>>5) + 1; // NOTE: be sure to update MAX_BLOBS if you change this

  if (!SEGENV.allocateData(sizeof(blob_t))) FX_FALLBACK_STATIC; //allocation failed
  blob_t *blob = reinterpret_cast<blob_t*>(SEGENV.data);

  if (SEGENV.aux0 != cols || SEGENV.aux1 != rows) {
    SEGENV.aux0 = cols; // re-initialise if virtual size changes
    SEGENV.aux1 = rows;
    //SEGMENT.fill(BLACK);
    for (size_t i = 0; i < MAX_BLOBS; i++) {
      blob->r[i]  = hw_random8(1, cols>8 ? (cols/4) : 2);
      blob->sX[i] = (float) hw_random8(3, cols) / (float)(256 - SEGMENT.speed); // speed x
      blob->sY[i] = (float) hw_random8(3, rows) / (float)(256 - SEGMENT.speed); // speed y
      blob->x[i]  = hw_random8(0, cols-1);
      blob->y[i]  = hw_random8(0, rows-1);
      blob->color[i] = hw_random8();
      blob->grow[i]  = (blob->r[i] < 1.f);
      if (blob->sX[i] == 0) blob->sX[i] = 1;
      if (blob->sY[i] == 0) blob->sY[i] = 1;
    }
  }

  SEGMENT.fadeToBlackBy((SEGMENT.custom2>>3)+1);

  // Bounce balls around
  for (size_t i = 0; i < Amount; i++) {
    if (SEGENV.step < strip.now) blob->color[i] += 4; // slowly change color
    // change radius if needed
    if (blob->grow[i]) {
      // enlarge radius until it is >= 4
      blob->r[i] += (fabsf(blob->sX[i]) > fabsf(blob->sY[i]) ? fabsf(blob->sX[i]) : fabsf(blob->sY[i])) * 0.05f;
      if (blob->r[i] >= MIN(cols/4.f,2.f)) {
        blob->grow[i] = false;
      }
    } else {
      // reduce radius until it is < 1
      blob->r[i] -= (fabsf(blob->sX[i]) > fabsf(blob->sY[i]) ? fabsf(blob->sX[i]) : fabsf(blob->sY[i])) * 0.05f;
      if (blob->r[i] < 1.f) {
        blob->grow[i] = true;
      }
    }
    uint32_t c = SEGMENT.color_from_palette(blob->color[i], false, false, 0);
    if (blob->r[i] > 1.f) SEGMENT.fillCircle(roundf(blob->x[i]), roundf(blob->y[i]), roundf(blob->r[i]), c);
    else                  SEGMENT.setPixelColorXY((int)roundf(blob->x[i]), (int)roundf(blob->y[i]), c);
    // move x
    if (blob->x[i] + blob->r[i] >= cols - 1) blob->x[i] += (blob->sX[i] * ((cols - 1 - blob->x[i]) / blob->r[i] + 0.005f));
    else if (blob->x[i] - blob->r[i] <= 0)   blob->x[i] += (blob->sX[i] * (blob->x[i] / blob->r[i] + 0.005f));
    else                                     blob->x[i] += blob->sX[i];
    // move y
    if (blob->y[i] + blob->r[i] >= rows - 1) blob->y[i] += (blob->sY[i] * ((rows - 1 - blob->y[i]) / blob->r[i] + 0.005f));
    else if (blob->y[i] - blob->r[i] <= 0)   blob->y[i] += (blob->sY[i] * (blob->y[i] / blob->r[i] + 0.005f));
    else                                     blob->y[i] += blob->sY[i];
    // bounce x
    if (blob->x[i] < 0.01f) {
      blob->sX[i] = (float)hw_random8(3, cols) / (256 - SEGMENT.speed);
      blob->x[i]  = 0.01f;
    } else if (blob->x[i] > (float)cols - 1.01f) {
      blob->sX[i] = (float)hw_random8(3, cols) / (256 - SEGMENT.speed);
      blob->sX[i] = -blob->sX[i];
      blob->x[i]  = (float)cols - 1.01f;
    }
    // bounce y
    if (blob->y[i] < 0.01f) {
      blob->sY[i] = (float)hw_random8(3, rows) / (256 - SEGMENT.speed);
      blob->y[i]  = 0.01f;
    } else if (blob->y[i] > (float)rows - 1.01f) {
      blob->sY[i] = (float)hw_random8(3, rows) / (256 - SEGMENT.speed);
      blob->sY[i] = -blob->sY[i];
      blob->y[i]  = (float)rows - 1.01f;
    }
  }
  SEGMENT.blur(SEGMENT.custom1>>2);

  if (SEGENV.step < strip.now) SEGENV.step = strip.now + 2000; // change colors every 2 seconds
}
static const char _data_FX_MODE_2DBLOBS[] PROGMEM = "Blobs@!,# blobs,Blur,Trail;!;!;2;c1=8";
#undef MAX_BLOBS
#endif // WLED_PS_DONT_REPLACE_2D_FX

////////////////////////////
//     2D Scrolling text  //
////////////////////////////
void mode_2Dscrollingtext(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up
  FontManager fontManager(&SEGMENT);
  const int cols = SEG_W;
  const int rows = SEG_H;

  // generate time/date if there are any # tokens or no segment name set
  char text[WLED_MAX_SEGNAME_LEN+1] = {'\0'};
  size_t result_pos = 0;
  char sec[5];
  int  AmPmHour = hour(localTime);
  bool isitAM = true;
  if (useAMPM) {
    if (AmPmHour > 11) { AmPmHour -= 12; isitAM = false; }
    if (AmPmHour == 0) { AmPmHour  = 12; }
    sprintf_P(sec, PSTR(" %2s"), (isitAM ? "AM" : "PM"));
  } else {
    sprintf_P(sec, PSTR(":%02d"), second(localTime));
  }

  // prepare text string from segment name
  size_t len = 0;
  if (SEGMENT.name) len = strlen(SEGMENT.name); // note: SEGMENT.name is limited to WLED_MAX_SEGNAME_LEN
  if (len == 0) {
    // fallback if empty segment name: display date and time "#MON #DD #YYYY #TIME"
    sprintf_P(text, PSTR("%s %d, %d %d:%02d%s"), monthShortStr(month(localTime)), day(localTime), year(localTime), AmPmHour, minute(localTime), sec);
    fontManager.cacheNumbers(true); // cache all numbers when using clock to avoid frequent re-caching
  } else {
    size_t i = 0;
    while (i < len) {
      if (SEGMENT.name[i] == '#') {
        char token[7]; // copy up to 6 chars + null terminator
        bool zero = false; // a 0 suffix means display leading zeros
        size_t j = 0;
        while (j < 6 && i + j < len) {
          token[j] = std::toupper(SEGMENT.name[i + j]);
          if(token[j] == '0')
            zero = true; // 0 suffix found. Note: there is an edge case where a '0' could be part of a trailing text and not the token, handling it is not worth the effort
          j++;
        }
        token[j] = '\0';
        int advance = 5; // number of chars to advance in 'text' after processing the token

        // Process token
        char temp[32];
        if      (!strncmp_P(token,PSTR("#DATE"),5))  sprintf_P(temp, zero?PSTR("%02d.%02d.%04d"):PSTR("%d.%d.%d"),   day(localTime),   month(localTime),  year(localTime));
        else if (!strncmp_P(token,PSTR("#DDMM"),5))  sprintf_P(temp, zero?PSTR("%02d.%02d")     :PSTR("%d.%d"),      day(localTime),   month(localTime));
        else if (!strncmp_P(token,PSTR("#MMDD"),5))  sprintf_P(temp, zero?PSTR("%02d/%02d")     :PSTR("%d/%d"),      month(localTime), day(localTime));
        else if (!strncmp_P(token,PSTR("#TIME"),5))  sprintf_P(temp, zero?PSTR("%02d:%02d%s")   :PSTR("%2d:%02d%s"), AmPmHour,         minute(localTime), sec);
        else if (!strncmp_P(token,PSTR("#HHMM"),5))  sprintf_P(temp, zero?PSTR("%02d:%02d")     :PSTR("%d:%02d"),    AmPmHour,         minute(localTime));
        else if (!strncmp_P(token,PSTR("#YYYY"),5))  sprintf_P(temp,          PSTR("%04d")                 ,         year(localTime));
        else if (!strncmp_P(token,PSTR("#MONL"),5))  sprintf  (temp,          ("%s")                       ,         monthStr(month(localTime)));
        else if (!strncmp_P(token,PSTR("#DDDD"),5))  sprintf  (temp,          ("%s")                       ,         dayStr(weekday(localTime)));
        else if (!strncmp_P(token,PSTR("#YY"),3))  { sprintf  (temp,          ("%02d")                     ,         year(localTime)%100); advance = 3; }
        else if (!strncmp_P(token,PSTR("#HH"),3))  { sprintf  (temp, zero?    ("%02d")          :    ("%d"),         AmPmHour); advance = 3; }
        else if (!strncmp_P(token,PSTR("#MM"),3))  { sprintf  (temp, zero?    ("%02d")          :    ("%d"),         minute(localTime)); advance = 3; }
        else if (!strncmp_P(token,PSTR("#SS"),3))  { sprintf  (temp, zero?    ("%02d")          :    ("%d"),         second(localTime)); advance = 3; }
        else if (!strncmp_P(token,PSTR("#MON"),4)) { sprintf  (temp,          ("%s")                       ,         monthShortStr(month(localTime))); advance = 4; }
        else if (!strncmp_P(token,PSTR("#MO"),3))  { sprintf  (temp, zero?    ("%02d")          :    ("%d"),         month(localTime)); advance = 3; }
        else if (!strncmp_P(token,PSTR("#DAY"),4)) { sprintf  (temp,          ("%s")                       ,         dayShortStr(weekday(localTime))); advance = 4; }
        else if (!strncmp_P(token,PSTR("#DD"),3))  { sprintf  (temp, zero?    ("%02d")          :    ("%d"),         day(localTime)); advance = 3; }
        else { temp[0] = '#'; temp[1] = '\0'; zero = false; advance = 1; } // Unknown token, just copy the #

        if(zero) advance++; // skip the '0' suffix
        size_t temp_len = strlen(temp);
        if (result_pos + temp_len < WLED_MAX_SEGNAME_LEN) {
          strcpy(text + result_pos, temp);
          result_pos += temp_len;
        }
        fontManager.cacheNumbers(true); // cache all numbers when using clocks to avoid frequent re-caching
        i += advance;
      }
      else {
        if (result_pos < WLED_MAX_SEGNAME_LEN) {
          text[result_pos++] = SEGMENT.name[i++]; // no token, just copy char
        } else
          break; // buffer full
      }
    }
  }

  // Font selection
  bool useCustomFont = SEGMENT.check2;
  uint8_t fontNum = map(SEGMENT.custom2, 0, 255, 0, 4);

  // letters orientation: -2/+2 = upside down, -1 = 90° clockwise, 0 = normal, 1 = 90° counterclockwise
  const int8_t rotate = map(SEGMENT.custom3, 0, 31, -2, 2);
  const bool isRotated = (rotate == 1 || rotate == -1); // +/- 90° rotated, swap width and height for calculations

  // Load the font
  if (!fontManager.loadFont(fontNum, text, useCustomFont)) return; // note: FontManageraccess can lead to crashes if font loading fails due to low heap

  // Get font dimensions
  uint8_t fontHeight = fontManager.getFontHeight();
  uint8_t fontWidth = fontManager.getFontWidth(); // for fonts with variable width, this is the max letter width
  uint8_t letterSpacing = isRotated ? 1 : fontManager.getFontSpacing(); // when rotated use spacing of 1, otherwise use font defined spacing

  // 字幕加粗：只在最大字号（font 4 = 5x12）启用。
  // 灯罩是 100mm 黑透亚克力 + 0.2mm 乳白扩散膜 + 20mm 空气混光腔，1px 的细笔画会被晕开读不清，
  // 所以每个点亮像素沿字身横向再补一颗，笔画宽 2、字高占满 12 行，并把对比度交给纯黑底 + 高亮单色。
  const bool boldText = !isRotated && (fontNum == 4);
  const uint8_t boldExtra = boldText ? 1 : 0;

  // Calculate total text width
  int totalTextWidth = 0;
  int idx = 0;
  const int numberOfChars = utf8_strlen(text);

  for (int c = 0; c < numberOfChars; c++) {
    uint8_t charLen;
    uint32_t unicode = utf8_decode(&text[idx], &charLen);
    idx += charLen;

    if (isRotated) {
      totalTextWidth += fontHeight + letterSpacing; // use height when rotated, spacing of 1
    } else {
      totalTextWidth += fontManager.getGlyphWidth(unicode) + letterSpacing + boldExtra;
    }
  }
  totalTextWidth -= letterSpacing; // remove spacing after last character
  const uint32_t scrollInterval = map(SEGMENT.speed, 0, 255, 250, 50);
  const bool scrollStepDue = strip.now - SEGENV.step >= scrollInterval;

  // y-offset calculation
  int yoffset = map(SEGMENT.intensity, 0, 255, -rows / 2, rows / 2);

  if (totalTextWidth <= cols) {
    // if text fits matrix width, scroll vertically
    int speed = map(SEGMENT.speed, 0, 255, 5000, 1000);
    int frac = strip.now % speed + 1;
    if (SEGMENT.intensity == 255) {
      yoffset = (2 * frac * rows)/speed - rows;
    } else if (SEGMENT.intensity == 0) {
      yoffset = rows - (2 * frac * rows)/speed;
    }
  }

  // scroll step (AUX0 is current scrolling offset)
  if (scrollStepDue) {
    if (totalTextWidth > cols) {
      if (SEGMENT.check3) { // reverse direction
        if (SEGENV.aux0 == 0) SEGENV.aux0 = totalTextWidth + cols - 1;
        else --SEGENV.aux0;
      } else {
        ++SEGENV.aux0 %= totalTextWidth + cols;
      }
    } else {
      SEGENV.aux0 = (cols + totalTextWidth) / 2; // text fits, position it at the center
    }
    ++SEGENV.aux1 &= 0xFF; // color shift
    SEGENV.step = strip.now;
  }

  SEGMENT.fade_out(255 - (SEGMENT.custom1>>4));  // trail
  uint32_t col1 = SEGMENT.color_from_palette(SEGENV.aux1, false, PALETTE_SOLID_WRAP, 0);
  uint32_t col2 = BLACK;

  // if gradient is selected and palette is default (0) drawCharacter() uses gradient from SEGCOLOR(0) to SEGCOLOR(2)
  // otherwise col2 == BLACK means use currently selected palette for gradient
  // if gradient is not selected set both colors the same
  if (SEGMENT.check1) { // use gradient
    if (SEGMENT.palette == 0) { // use colors for gradient
      col1 = SEGCOLOR(0);
      col2 = SEGCOLOR(2);
    }
  } else col2 = col1; // force characters to use single color (from palette)

  // Draw characters
  idx = 0;
  int currentXOffset = 0; // offset of current glyph from text start

  for (int c = 0; c < numberOfChars; c++) {
    uint8_t charLen;
    uint32_t unicode = utf8_decode(&text[idx], &charLen);
    idx += charLen;
    int unrotatedWidth = fontManager.getGlyphWidth(unicode);
    int glyphWidth  = isRotated ? fontHeight     : unrotatedWidth + boldExtra;  // use font height for width if 90° rotated
    int glyphHeight = isRotated ? unrotatedWidth : fontHeight;      // use (variable) glyph-width for height if 90° rotated
    int drawX = int(cols) - int(SEGENV.aux0) + currentXOffset;      // aux0 is (scrolling) offset, no offset position is right side boarder (cols)
    if (drawX >= cols) break; // skip if character is off-screen on the right
    int advance = glyphWidth + letterSpacing;

    if (drawX + advance < 0) {
      currentXOffset += advance;
      continue; // Skip if off-screen on the left
    }

    int16_t drawY = yoffset + (rows - glyphHeight) / 2; // center glyph vertically

    fontManager.drawCharacter(unicode, drawX, drawY, col1, col2, rotate, boldText);
    currentXOffset += advance;
  }
}
static const char _data_FX_MODE_2DSCROLLTEXT[] PROGMEM = "Scrolling Text@!,Y Offset,Trail,Font size,Rotate,Gradient,Custom Font,Reverse;!,!,Gradient;!;2;ix=128,c1=0,rev=0,mi=0,rY=0,mY=0";


////////////////////////////
//     2D Drift Rose      //
////////////////////////////
//// Drift Rose by stepko (c)2021 [https://editor.soulmatelights.com/gallery/1369-drift-rose-pattern], adapted by Blaz Kristan (AKA blazoncek) improved by @dedehai
void mode_2Ddriftrose(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  const float CX = (cols-cols%2)/2.f - .5f;
  const float CY = (rows-rows%2)/2.f - .5f;
  const float L = min(cols, rows) / 2.f;

  SEGMENT.fadeToBlackBy(32+(SEGMENT.speed>>3));
  for (size_t i = 1; i < 37; i++) {
    float angle = radians(i * 10);
    uint32_t x = (CX + (sin_t(angle) * (beatsin8_t(i, 0, L*2)-L))) * 255.f;
    uint32_t y = (CY + (cos_t(angle) * (beatsin8_t(i, 0, L*2)-L))) * 255.f;
    if(SEGMENT.palette == 0) SEGMENT.wu_pixel(x, y, CHSV(i * 10, 255, 255));
    else SEGMENT.wu_pixel(x, y, ColorFromPalette(SEGPALETTE, i * 10));
  }
  SEGMENT.blur(SEGMENT.intensity >> 4, SEGMENT.check1);
}
static const char _data_FX_MODE_2DDRIFTROSE[] PROGMEM = "Drift Rose@Fade,Blur,,,,Smear;;!;2;pal=11";

/////////////////////////////
//  2D PLASMA ROTOZOOMER   //
/////////////////////////////
// Plasma Rotozoomer by ldirko (c)2020 [https://editor.soulmatelights.com/gallery/457-plasma-rotozoomer], adapted for WLED by Blaz Kristan (AKA blazoncek)
void mode_2Dplasmarotozoom() {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  unsigned dataSize = SEGMENT.length() + sizeof(float);
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  float *a = reinterpret_cast<float*>(SEGENV.data);
  byte *plasma = reinterpret_cast<byte*>(SEGENV.data+sizeof(float));

  unsigned ms = strip.now/15;  

  // plasma
  for (int j = 0; j < rows; j++) {
    int index = j*cols;
    for (int i = 0; i < cols; i++) {
      if (SEGMENT.check1) plasma[index+i] = (i * 4 ^ j * 4) + ms / 6;
      else                plasma[index+i] = inoise8(i * 40, j * 40, ms);
    }
  }

  // rotozoom
  float f       = (sin_t(*a/2)+((128-SEGMENT.intensity)/128.0f)+1.1f)/1.5f;  // scale factor
  float kosinus = cos_t(*a) * f;
  float sinus   = sin_t(*a) * f;
  for (int i = 0; i < cols; i++) {
    float u1 = i * kosinus;
    float v1 = i * sinus;
    for (int j = 0; j < rows; j++) {
        size_t u = abs(int(u1 - j * sinus)) % cols;
        size_t v = abs(int(v1 + j * kosinus)) % rows;
        SEGMENT.setPixelColorXY(i, j, SEGMENT.color_from_palette(plasma[v*cols+u], false, PALETTE_SOLID_WRAP, 255));
    }
  }
  *a -= 0.03f + float(SEGENV.speed-128)*0.0002f;  // rotation speed
  if(*a < -6283.18530718f) *a += 6283.18530718f; // 1000*2*PI, protect sin/cos from very large input float values (will give wrong results)
}
static const char _data_FX_MODE_2DPLASMAROTOZOOM[] PROGMEM = "Rotozoomer@!,Scale,,,,Alt;;!;2;pal=54";

#endif // WLED_DISABLE_2D


///////////////////////////////////////////////////////////////////////////////
/********************     audio enhanced routines     ************************/
///////////////////////////////////////////////////////////////////////////////


#ifndef WLED_DISABLE_2D
/////////////////////////
//    * 2D Swirl       //
/////////////////////////
// By: Mark Kriegsman https://gist.github.com/kriegsman/5adca44e14ad025e6d3b , modified by Andrew Tuline
void mode_2DSwirl(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  const uint8_t borderWidth = 2;

  SEGMENT.blur(SEGMENT.custom1);

  int  i = beatsin8_t( 27*SEGMENT.speed/255, borderWidth, cols - borderWidth);
  int  j = beatsin8_t( 41*SEGMENT.speed/255, borderWidth, rows - borderWidth);
  int ni = (cols - 1) - i;
  int nj = (cols - 1) - j;

  um_data_t *um_data = getAudioData();
  float volumeSmth  = *(float*)   um_data->u_data[0]; //ewowi: use instead of sampleAvg???
  int   volumeRaw   = *(int16_t*) um_data->u_data[1];

  SEGMENT.addPixelColorXY( i, j, ColorFromPalette(SEGPALETTE, (strip.now / 11 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 11, 200, 255);
  SEGMENT.addPixelColorXY( j, i, ColorFromPalette(SEGPALETTE, (strip.now / 13 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 13, 200, 255);
  SEGMENT.addPixelColorXY(ni,nj, ColorFromPalette(SEGPALETTE, (strip.now / 17 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 17, 200, 255);
  SEGMENT.addPixelColorXY(nj,ni, ColorFromPalette(SEGPALETTE, (strip.now / 29 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 29, 200, 255);
  SEGMENT.addPixelColorXY( i,nj, ColorFromPalette(SEGPALETTE, (strip.now / 37 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 37, 200, 255);
  SEGMENT.addPixelColorXY(ni, j, ColorFromPalette(SEGPALETTE, (strip.now / 41 + volumeSmth*4), volumeRaw * SEGMENT.intensity / 64, LINEARBLEND)); //CHSV( ms / 41, 200, 255);
} // mode_2DSwirl()
static const char _data_FX_MODE_2DSWIRL[] PROGMEM = "Swirl@!,Sensitivity,Blur;,Bg Swirl;!;2v;ix=64,si=0"; // Beatsin // TODO: color 1 unused?


/////////////////////////
//    * 2D Waverly     //
/////////////////////////
// By: Stepko, https://editor.soulmatelights.com/gallery/652-wave , modified by Andrew Tuline
void mode_2DWaverly(void) {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  um_data_t *um_data = getAudioData();
  float   volumeSmth  = *(float*)   um_data->u_data[0];

  SEGMENT.fadeToBlackBy(SEGMENT.speed);

  long t = strip.now / 2;
  for (int i = 0; i < cols; i++) {
    unsigned thisVal = (1 + SEGMENT.intensity/64) * perlin8(i * 45 , t , t)/2;
    // use audio if available
    if (um_data) {
      thisVal /= 32; // reduce intensity of perlin8()
      thisVal *= volumeSmth;
    }
    int thisMax = map(thisVal, 0, 512, 0, rows);

    for (int j = 0; j < thisMax; j++) {
      SEGMENT.addPixelColorXY(i, j, ColorFromPalette(SEGPALETTE, map(j, 0, thisMax, 250, 0), 255, LINEARBLEND));
      SEGMENT.addPixelColorXY((cols - 1) - i, (rows - 1) - j, ColorFromPalette(SEGPALETTE, map(j, 0, thisMax, 250, 0), 255, LINEARBLEND));
    }
  }
  if (SEGMENT.check3) SEGMENT.blur(16, cols*rows < 100);
} // mode_2DWaverly()
static const char _data_FX_MODE_2DWAVERLY[] PROGMEM = "Waverly@Amplification,Sensitivity,,,,,Blur;;!;2v;ix=64,si=0"; // Beatsin

#endif // WLED_DISABLE_2D

// Gravity struct requited for GRAV* effects
typedef struct Gravity {
  int    topLED;
  int    gravityCounter;
} gravity;

///////////////////////
//   * GRAVCENTER    //
///////////////////////
// Gravcenter effects By Andrew Tuline.
// Gravcenter base function for Gravcenter (0), Gravcentric (1), Gravimeter (2), Gravfreq (3) (merged by @dedehai)

void mode_gravcenter_base(unsigned mode) {
  if (SEGLEN == 1) FX_FALLBACK_STATIC;

  const unsigned dataSize = sizeof(gravity);
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  Gravity* gravcen = reinterpret_cast<Gravity*>(SEGENV.data);

  um_data_t *um_data = getAudioData();
  float   volumeSmth  = *(float*)  um_data->u_data[0];

  if(mode == 1) SEGMENT.fade_out(253);  // //Gravcentric
  else if(mode == 2) SEGMENT.fade_out(249);  // Gravimeter
  else if(mode == 3) SEGMENT.fade_out(250);  // Gravfreq
  else SEGMENT.fade_out(251);  // Gravcenter

  float mySampleAvg;
  int tempsamp;
  float segmentSampleAvg = volumeSmth * (float)SEGMENT.intensity / 255.0f;

  if(mode == 2) { //Gravimeter
    segmentSampleAvg *= 0.25; // divide by 4, to compensate for later "sensitivity" upscaling
    mySampleAvg = mapf(segmentSampleAvg*2.0, 0, 64, 0, (SEGLEN-1)); // map to pixels availeable in current segment
    tempsamp = constrain(mySampleAvg,0,SEGLEN-1);       // Keep the sample from overflowing.
  }
  else { // Gravcenter or Gravcentric or Gravfreq
    segmentSampleAvg *= 0.125f; // divide by 8, to compensate for later "sensitivity" upscaling
    mySampleAvg = mapf(segmentSampleAvg*2.0, 0.0f, 32.0f, 0.0f, (float)SEGLEN/2.0f); // map to pixels availeable in current segment
    tempsamp = constrain(mySampleAvg, 0, SEGLEN/2);     // Keep the sample from overflowing.
  }

  uint8_t gravity = 8 - SEGMENT.speed/32;
  int offset = 1;
  if(mode == 2) offset = 0;  // Gravimeter
  if (tempsamp >= gravcen->topLED + offset) gravcen->topLED = tempsamp-offset;
  else if (gravcen->gravityCounter % gravity == 0) gravcen->topLED--;

  if(mode == 1) {  //Gravcentric
    for (int i=0; i<tempsamp; i++) {
      uint8_t index = segmentSampleAvg*24+strip.now/200;
      SEGMENT.setPixelColor(i+SEGLEN/2, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
      SEGMENT.setPixelColor(SEGLEN/2-1-i, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
    }
    if (gravcen->topLED >= 0) {
      SEGMENT.setPixelColor(gravcen->topLED+SEGLEN/2, CRGB::Gray);
      SEGMENT.setPixelColor(SEGLEN/2-1-gravcen->topLED, CRGB::Gray);
    }
  }
  else if(mode == 2) { //Gravimeter
    for (int i=0; i<tempsamp; i++) {
      uint8_t index = perlin8(i*segmentSampleAvg+strip.now, 5000+i*segmentSampleAvg);
      int16_t blend = int16_t(segmentSampleAvg * 8.0f);
      int16_t overflow = 0;
      if (blend > 255) { overflow = blend - 255; blend = 255; }
      CRGBW color = color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0), uint8_t(blend));
      if (overflow > 0) {
        CRGBW addColor = fast_color_scale(color, overflow);
        color.r += addColor.r; color.g += addColor.g; color.b += addColor.b; color.w += addColor.w; // note: we want colors to overflow so cant use color_add()
      }
      SEGMENT.setPixelColor(i, color);
    }
    if (gravcen->topLED > 0) {
      SEGMENT.setPixelColor(gravcen->topLED, SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0));
    }
  }
  else if(mode == 3) { //Gravfreq
    for (int i=0; i<tempsamp; i++) {
      float   FFT_MajorPeak = *(float*)um_data->u_data[4]; // used in mode 3: Gravfreq
      if (FFT_MajorPeak < 1) FFT_MajorPeak = 1;
      uint8_t index = (log10f(FFT_MajorPeak) - (MAX_FREQ_LOG10 - 1.78f)) * 255;
      SEGMENT.setPixelColor(i+SEGLEN/2, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
      SEGMENT.setPixelColor(SEGLEN/2-i-1, SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0));
    }
    if (gravcen->topLED >= 0) {
      SEGMENT.setPixelColor(gravcen->topLED+SEGLEN/2, CRGB::Gray);
      SEGMENT.setPixelColor(SEGLEN/2-1-gravcen->topLED, CRGB::Gray);
    }
  }
  else { //Gravcenter
    for (int i=0; i<tempsamp; i++) {
      uint8_t index = perlin8(i*segmentSampleAvg+strip.now, 5000+i*segmentSampleAvg);
      SEGMENT.setPixelColor(i+SEGLEN/2, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0), uint8_t(segmentSampleAvg*8)));
      SEGMENT.setPixelColor(SEGLEN/2-i-1, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(index, false, PALETTE_SOLID_WRAP, 0), uint8_t(segmentSampleAvg*8)));
    }
    if (gravcen->topLED >= 0) {
      SEGMENT.setPixelColor(gravcen->topLED+SEGLEN/2, SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0));
      SEGMENT.setPixelColor(SEGLEN/2-1-gravcen->topLED, SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0));
    }
  } 
  gravcen->gravityCounter = (gravcen->gravityCounter + 1) % gravity;
}

void mode_gravcenter(void) {                // Gravcenter. By Andrew Tuline.
  mode_gravcenter_base(0);
}
static const char _data_FX_MODE_GRAVCENTER[] PROGMEM = "Gravcenter@Rate of fall,Sensitivity;!,!;!;1v;ix=128,m12=2,si=0"; // Circle, Beatsin

///////////////////////
//   * GRAVCENTRIC   //
///////////////////////
void mode_gravcentric(void) {               // Gravcentric. By Andrew Tuline.
  mode_gravcenter_base(1);
}
static const char _data_FX_MODE_GRAVCENTRIC[] PROGMEM = "Gravcentric@Rate of fall,Sensitivity;!,!;!;1v;ix=128,m12=3,si=0"; // Corner, Beatsin


///////////////////////
//   * GRAVIMETER    //
///////////////////////
void mode_gravimeter(void) {                // Gravmeter. By Andrew Tuline.
 mode_gravcenter_base(2);
}
static const char _data_FX_MODE_GRAVIMETER[] PROGMEM = "Gravimeter@Rate of fall,Sensitivity;!,!;!;1v;ix=128,m12=2,si=0"; // Circle, Beatsin


///////////////////////
//    ** Gravfreq    //
///////////////////////
void mode_gravfreq(void) {                  // Gravfreq. By Andrew Tuline.
  mode_gravcenter_base(3);
}
static const char _data_FX_MODE_GRAVFREQ[] PROGMEM = "Gravfreq@Rate of fall,Sensitivity;!,!;!;1f;ix=128,m12=0,si=0"; // Pixels, Beatsin


//////////////////////
//   * JUGGLES      //
//////////////////////
void mode_juggles(void) {                   // Juggles. By Andrew Tuline.
  um_data_t *um_data = getAudioData();
  float   volumeSmth   = *(float*)  um_data->u_data[0];

  SEGMENT.fade_out(224); // 6.25%
  uint8_t my_sampleAgc = fmax(fmin(volumeSmth, 255.0), 0);

  for (size_t i=0; i<SEGMENT.intensity/32+1U; i++) {
    // if SEGLEN equals 1, we will always set color to the first and only pixel, but the effect is still good looking
    SEGMENT.setPixelColor(beatsin16_t(SEGMENT.speed/4+i*2,0,SEGLEN-1), color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(strip.now/4+i*2, false, PALETTE_SOLID_WRAP, 0), my_sampleAgc));
  }
} // mode_juggles()
static const char _data_FX_MODE_JUGGLES[] PROGMEM = "Juggles@!,# of balls;!,!;!;01v;m12=0,si=0"; // Pixels, Beatsin


//////////////////////
//   * MATRIPIX     //
//////////////////////
void mode_matripix(void) {                  // Matripix. By Andrew Tuline.
  // effect can work on single pixels, we just lose the shifting effect
  unsigned dataSize = sizeof(uint32_t) * SEGLEN;
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  uint32_t* pixels = reinterpret_cast<uint32_t*>(SEGENV.data);

  um_data_t *um_data = getAudioData();
  int volumeRaw    = *(int16_t*)um_data->u_data[1];

  if (SEGENV.call == 0) {
    for (unsigned i = 0; i < SEGLEN; i++) pixels[i] = BLACK;   // may not be needed as resetIfRequired() clears buffer
  }

  uint8_t secondHand = micros()/(256-SEGMENT.speed)/500 % 16;
  if(SEGENV.aux0 != secondHand) {
    SEGENV.aux0 = secondHand;

    int pixBri = volumeRaw * SEGMENT.intensity / 64;
    unsigned k = SEGLEN-1;
    // loop will not execute if SEGLEN equals 1
    for (unsigned i = 0; i < k; i++) {
      pixels[i] = pixels[i+1]; // shift left
      SEGMENT.setPixelColor(i, pixels[i]);
    }
    pixels[k] = color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0), pixBri);
    SEGMENT.setPixelColor(k, pixels[k]);
  }
} // mode_matripix()
static const char _data_FX_MODE_MATRIPIX[] PROGMEM = "Matripix@!,Brightness;!,!;!;1v;ix=64,m12=2,si=1"; //,rev=1,mi=1,rY=1,mY=1 Circle, WeWillRockYou, reverseX


//////////////////////
//   * MIDNOISE     //
//////////////////////


//////////////////////
//   * NOISEFIRE    //
//////////////////////
// I am the god of hellfire. . . Volume (only) reactive fire routine. Oh, look how short this is.
void mode_noisefire(void) {                 // Noisefire. By Andrew Tuline.
  CRGBPalette16 myPal = CRGBPalette16(CHSV(0,255,20),    CHSV(0,255,30),    CHSV(0,255,40), CHSV(0, 255, 44),  // Fire palette definition. Lower value = darker.
                                      CHSV(0, 255, 64), CRGB::Red,        CRGB::Red,     CRGB::Red,
                                      CRGB::DarkOrange, CRGB::DarkOrange, CRGB::Orange,  CRGB::Orange,
                                      CRGB::Yellow,     CRGB::Orange,     CRGB::Yellow,  CRGB::Yellow);

  um_data_t *um_data = getAudioData();
  float   volumeSmth   = *(float*)  um_data->u_data[0];

  if (SEGENV.call == 0) SEGMENT.fill(BLACK);

  for (unsigned i = 0; i < SEGLEN; i++) {
    unsigned index = perlin8(i*SEGMENT.speed/64,strip.now*SEGMENT.speed/64*SEGLEN/255);  // X location is constant, but we move along the Y at the rate of millis(). By Andrew Tuline.
    index = (255 - i*256/SEGLEN) * index/(256-SEGMENT.intensity);                       // Now we need to scale index so that it gets blacker as we get close to one of the ends.
                                                                                        // This is a simple y=mx+b equation that's been scaled. index/128 is another scaling.

    SEGMENT.setPixelColor(i, ColorFromPalette(myPal, index, volumeSmth*2, LINEARBLEND)); // Use my own palette.
  }
} // mode_noisefire()
static const char _data_FX_MODE_NOISEFIRE[] PROGMEM = "Noisefire@!,!;;;01v;m12=2,si=0"; // Circle, Beatsin


//////////////////////
//   * PIXELWAVE    //
//////////////////////
void mode_pixelwave(void) {                 // Pixelwave. By Andrew Tuline.
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  // even with 1D effect we have to take logic for 2D segments for allocation as fill_solid() fills whole segment

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  um_data_t *um_data = getAudioData();
  int volumeRaw    = *(int16_t*)um_data->u_data[1];

  uint8_t secondHand = micros()/(256-SEGMENT.speed)/500+1 % 16;
  if (SEGENV.aux0 != secondHand) {
    SEGENV.aux0 = secondHand;

    uint8_t pixBri = volumeRaw * SEGMENT.intensity / 64;

    SEGMENT.setPixelColor(SEGLEN/2, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0), pixBri));
    for (unsigned i = SEGLEN - 1; i > SEGLEN/2; i--) SEGMENT.setPixelColor(i, SEGMENT.getPixelColor(i-1)); //move to the left
    for (unsigned i = 0; i < SEGLEN/2; i++)          SEGMENT.setPixelColor(i, SEGMENT.getPixelColor(i+1)); // move to the right
  }
} // mode_pixelwave()
static const char _data_FX_MODE_PIXELWAVE[] PROGMEM = "Pixelwave@!,Sensitivity;!,!;!;1v;ix=64,m12=2,si=0"; // Circle, Beatsin


//////////////////////
//   * PLASMOID     //
//////////////////////
typedef struct Plasphase {
  int16_t    thisphase;
  int16_t    thatphase;
} plasphase;

void mode_plasmoid(void) {                  // Plasmoid. By Andrew Tuline.
  // even with 1D effect we have to take logic for 2D segments for allocation as fill_solid() fills whole segment
  if (!SEGENV.allocateData(sizeof(plasphase))) FX_FALLBACK_STATIC; //allocation failed
  Plasphase* plasmoip = reinterpret_cast<Plasphase*>(SEGENV.data);

  um_data_t *um_data = getAudioData();
  float   volumeSmth   = *(float*)  um_data->u_data[0];

  SEGMENT.fadeToBlackBy(32);

  plasmoip->thisphase += beatsin8_t(6,-4,4);                          // You can change direction and speed individually.
  plasmoip->thatphase += beatsin8_t(7,-4,4);                          // Two phase values to make a complex pattern. By Andrew Tuline.

  for (unsigned i = 0; i < SEGLEN; i++) {                          // For each of the LED's in the strand, set a brightness based on a wave as follows.
    // updated, similar to "plasma" effect - softhack007
    uint8_t thisbright = cubicwave8(((i*(1 + (3*SEGMENT.speed/32)))+plasmoip->thisphase) & 0xFF)/2;
    thisbright += cos8_t(((i*(97 +(5*SEGMENT.speed/32)))+plasmoip->thatphase) & 0xFF)/2; // Let's munge the brightness a bit and animate it all with the phases.

    uint8_t colorIndex=thisbright;
    if (volumeSmth * SEGMENT.intensity / 64 < thisbright) {thisbright = 0;}

    SEGMENT.addPixelColor(i, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(colorIndex, false, PALETTE_SOLID_WRAP, 0), thisbright));
  }
} // mode_plasmoid()
static const char _data_FX_MODE_PLASMOID[] PROGMEM = "Plasmoid@Phase,# of pixels;!,!;!;01v;sx=128,ix=128,m12=0,si=0"; // Pixels, Beatsin


//////////////////////
//   * PUDDLES      //
//////////////////////
// Puddles/Puddlepeak By Andrew Tuline. Merged by @dedehai
void mode_puddles_base(bool peakdetect) {
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  unsigned size = 0;
  uint8_t fadeVal = map(SEGMENT.speed, 0, 255, 224, 254);
  unsigned pos = hw_random16(SEGLEN);                          // Set a random starting position.
  SEGMENT.fade_out(fadeVal);

  um_data_t *um_data = getAudioData();
  int volumeRaw    = *(int16_t*)um_data->u_data[1];
  uint8_t samplePeak = *(uint8_t*)um_data->u_data[3];
  uint8_t *maxVol    =  (uint8_t*)um_data->u_data[6];
  uint8_t *binNum    =  (uint8_t*)um_data->u_data[7];
  float   volumeSmth   = *(float*)  um_data->u_data[0];

  if(peakdetect) {                                          // puddles peak
    *binNum = SEGMENT.custom1;                              // Select a bin.
    *maxVol = SEGMENT.custom2 / 2;                          // Our volume comparator.
    if (samplePeak == 1) {
      size = volumeSmth * SEGMENT.intensity /256 /4 + 1;    // Determine size of the flash based on the volume.
      if (pos+size>= SEGLEN) size = SEGLEN - pos;
    }
  }
  else {                                                    // puddles  
    if (volumeRaw > 1) {
      size = volumeRaw * SEGMENT.intensity /256 /8 + 1;     // Determine size of the flash based on the volume.
      if (pos+size >= SEGLEN) size = SEGLEN - pos;
    } 
  }
  
  for (unsigned i=0; i<size; i++) {                          // Flash the LED's.
    SEGMENT.setPixelColor(pos+i, SEGMENT.color_from_palette(strip.now, false, PALETTE_SOLID_WRAP, 0));
  }
}

void mode_puddlepeak(void) {                // Puddlepeak. By Andrew Tuline.
  mode_puddles_base(true);
} 
static const char _data_FX_MODE_PUDDLEPEAK[] PROGMEM = "Puddlepeak@Fade rate,Puddle size,Select bin,Volume (min);!,!;!;1v;c2=0,m12=0,si=0"; // Pixels, Beatsin

void mode_puddles(void) {                   // Puddles. By Andrew Tuline.
  mode_puddles_base(false);
} 
static const char _data_FX_MODE_PUDDLES[] PROGMEM = "Puddles@Fade rate,Puddle size;!,!;!;1v;m12=0,si=0"; // Pixels, Beatsin


//////////////////////
//     * PIXELS     //
//////////////////////

//////////////////////
//    ** Blurz      //
//////////////////////
void mode_blurz(void) {                    // Blurz. By Andrew Tuline.
  if (SEGLEN <= 1) FX_FALLBACK_STATIC;
  // even with 1D effect we have to take logic for 2D segments for allocation as fill_solid() fills whole segment

  um_data_t *um_data = getAudioData();
  uint8_t *fftResult = (uint8_t*)um_data->u_data[2];

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
    SEGENV.aux0 = 0;
  }

  int fadeoutDelay = (256 - SEGMENT.speed) / 32;
  if ((fadeoutDelay <= 1 ) || ((SEGENV.call % fadeoutDelay) == 0)) SEGMENT.fade_out(SEGMENT.speed);

  SEGENV.step += FRAMETIME;
  if (SEGENV.step > SPEED_FORMULA_L) {
    unsigned segLoc = hw_random16(SEGLEN);
    SEGMENT.setPixelColor(segLoc, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(2*fftResult[SEGENV.aux0%16]*240/max(1, (int)SEGLEN-1), false, PALETTE_SOLID_WRAP, 0), uint8_t(2*fftResult[SEGENV.aux0%16])));
    ++(SEGENV.aux0) %= 16; // make sure it doesn't cross 16

    SEGENV.step = 1;
    SEGMENT.blur(SEGMENT.intensity); // note: blur > 210 results in a alternating pattern, this could be fixed by mapping but some may like it (very old bug)
  }
} // mode_blurz()
static const char _data_FX_MODE_BLURZ[] PROGMEM = "Blurz@Fade rate,Blur;!,Color mix;!;1f;m12=0,si=0"; // Pixels, Beatsin


///////////////////////
//   ** Freqmatrix   //
///////////////////////
void mode_freqmatrix(void) {                // Freqmatrix. By Andreas Pleschung.
  // No need to prevent from executing on single led strips, we simply change pixel 0 each time and avoid the shift
  um_data_t *um_data = getAudioData();
  float FFT_MajorPeak = *(float*)um_data->u_data[4];
  float volumeSmth    = *(float*)um_data->u_data[0];

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  uint8_t secondHand = micros()/(256-SEGMENT.speed)/500 % 16;
  if(SEGENV.aux0 != secondHand) {
    SEGENV.aux0 = secondHand;

    uint8_t sensitivity = map(SEGMENT.custom3, 0, 31, 1, 10); // reduced resolution slider
    int pixVal = (volumeSmth * SEGMENT.intensity * sensitivity) / 256.0f;
    if (pixVal > 255) pixVal = 255;

    float intensity = map(pixVal, 0, 255, 0, 100) / 100.0f;  // make a brightness from the last avg

    CRGB color = CRGB::Black;

    if (FFT_MajorPeak > MAX_FREQUENCY) FFT_MajorPeak = 1;
    // MajorPeak holds the freq. value which is most abundant in the last sample.
    // With our sampling rate of 10240Hz we have a usable freq range from roughly 80Hz to 10240/2 Hz
    // we will treat everything with less than 65Hz as 0

    if (FFT_MajorPeak < 80) {
      color = CRGB::Black;
    } else {
      int upperLimit = 80 + 42 * SEGMENT.custom2;
      int lowerLimit = 80 + 3 * SEGMENT.custom1;
      uint8_t i =  lowerLimit!=upperLimit ? map(FFT_MajorPeak, lowerLimit, upperLimit, 0, 255) : FFT_MajorPeak;  // may under/overflow - so we enforce uint8_t
      unsigned b = 255 * intensity;
      if (b > 255) b = 255;
      color = CHSV(i, 240, gamma8inv(b)); // use gamma inversion on brightness to restore pre 16.0 looks
    }

    // shift the pixels one pixel up
    SEGMENT.setPixelColor(0, color);
    // if SEGLEN equals 1 this loop won't execute
    for (int i = SEGLEN - 1; i > 0; i--) SEGMENT.setPixelColor(i, SEGMENT.getPixelColor(i-1)); //move to the left
  }
} // mode_freqmatrix()
static const char _data_FX_MODE_FREQMATRIX[] PROGMEM = "Freqmatrix@Speed,Sound effect,Low bin,High bin,Sensitivity;;;01f;m12=3,si=0"; // Corner, Beatsin


//////////////////////
//   ** Freqpixels  //
//////////////////////
// 频谱像素：FFT 16 个 bin 划分为 4 个频段（低 -> 高，3/4/4/5），每个频段对应一种颜色。
// 频段能量越大，该颜色点亮的灯珠数量越多；灯珠位置随机散开，不做同类聚合。
// 颜色来源（WLED 每段仅 3 个颜色槽，因此第 4 色使用 21bit RGB777 打包在 c1/c2/c3）：
//   band0 = col[0], band1 = col[1], band2 = col[2]
//   band3 = v = c1 | (c2 << 8) | ((c3 & 0x1F) << 16)，r = (v >> 14) & 0x7F，g/b 依次 7bit
// 布局自适应：1D 灯带直接按灯珠索引，2D 矩阵按逻辑坐标映射，不写死行列数。
// fftResult 已由音频层统一做 AGC + 快攻慢释平滑，此处不再重复平滑。
struct FreqpixelData {
  uint16_t n;             // 随机排列长度
  uint16_t order[1];      // 0..n-1 的固定随机排列（变长）
};
void mode_freqpixels(void) {
  const bool is2D = strip.isMatrix && SEGMENT.is2D() && SEG_W > 1 && SEG_H > 1;
  const uint16_t n = is2D ? SEG_W * SEG_H : SEGLEN;
  SEGMENT.fill(BLACK);
  if (n < 2) return;
  if (!SEGENV.allocateData(sizeof(FreqpixelData) + n * sizeof(uint16_t))) FX_FALLBACK_STATIC;
  FreqpixelData *d = (FreqpixelData*)SEGENV.data;
  um_data_t *um_data = getAudioData();
  if (!um_data) return;
  uint8_t *fft = (uint8_t*)um_data->u_data[2];
  if (!fft) return;
  float vol = *(float*)um_data->u_data[0];

  static const uint8_t bandStart[4] = {  0,  3,  7, 11 };
  static const uint8_t bandEnd[4]   = {  2,  6, 10, 15 };
  uint8_t energy[4];
  bool silent = vol < 6.0f;
  for (uint8_t b = 0; b < 4; b++) {
    uint8_t e = fft[bandStart[b]];
    for (uint8_t i = bandStart[b] + 1; i <= bandEnd[b]; i++) if (fft[i] > e) e = fft[i];
    energy[b] = e;
    if (e >= 10) silent = false;
  }
  if (silent) return;                         // 静音全灭

  // 位置固定：仅在效果启动或尺寸变化时洗牌一次，之后位置不再变化，
  // 只让每个频段点亮的灯珠数量随音频起伏。
  if (SEGENV.call == 0 || d->n != n) {
    d->n = n;
    for (uint16_t i = 0; i < n; i++) d->order[i] = i;
    for (uint16_t i = n - 1; i > 0; i--) {
      uint16_t j = prng.random16() % (i + 1);
      uint16_t t = d->order[i]; d->order[i] = d->order[j]; d->order[j] = t;
    }
  }

  // 第 4 色：RGB777 从 c1/c2/c3 解包（c3 只有 5bit，因此低位在前）
  uint32_t v = (uint32_t)SEGMENT.custom1 | ((uint32_t)SEGMENT.custom2 << 8) | ((uint32_t)(SEGMENT.custom3 & 0x1F) << 16);
  uint8_t r7 = (v >> 14) & 0x7F, g7 = (v >> 7) & 0x7F, b7 = v & 0x7F;
  CRGB colors[4] = {
    SEGCOLOR(0), SEGCOLOR(1), SEGCOLOR(2),
    CRGB((r7 << 1) | (r7 >> 6), (g7 << 1) | (g7 >> 6), (b7 << 1) | (b7 >> 6))
  };

  // 每个频段最多占 1/4 灯珠，数量与能量线性相关；互不抢占，避免低频盖掉高频
  uint16_t idx = 0;
  for (uint8_t b = 0; b < 4; b++) {
    uint16_t e = energy[b] > 10 ? energy[b] - 10 : 0;
    uint16_t count = (uint32_t)n * e / (4 * 245);
    for (uint16_t k = 0; k < count && idx < n; k++) {
      uint16_t p = d->order[idx++];
      if (is2D) SEGMENT.setPixelColorXY(p % SEG_W, p / SEG_W, colors[b]);
      else      SEGMENT.setPixelColor(p, colors[b]);
    }
  }
}
static const char _data_FX_MODE_FREQPIXELS[] PROGMEM = "Freqpixels@;!,!,!;;"; // 4-band random pixels, colors from col[0..2] + c1/c2/c3


//////////////////////
//   ** Freqwave    //
//////////////////////
// Assign a color to the central (starting pixels) based on the predominant frequencies and the volume. The color is being determined by mapping the MajorPeak from the FFT
// and then mapping this to the HSV color circle. Currently we are sampling at 10240 Hz, so the highest frequency we can look at is 5120Hz.
//
// SEGMENT.custom1: the lower cut off point for the FFT. (many, most time the lowest values have very little information since they are FFT conversion artifacts. Suggested value is close to but above 0
// SEGMENT.custom2: The high cut off point. This depends on your sound profile. Most music looks good when this slider is between 50% and 100%.
// SEGMENT.custom3: "preamp" for the audio signal for audio10.
//
// I suggest that for this effect you turn the brightness to 95%-100% but again it depends on your soundprofile you find yourself in.
// Instead of using colorpalettes, This effect works on the HSV color circle with red being the lowest frequency
//
// As a compromise between speed and accuracy we are currently sampling with 10240Hz, from which we can then determine with a 512bin FFT our max frequency is 5120Hz.
// Depending on the music stream you have you might find it useful to change the frequency mapping.


//////////////////////
//   ** Noisemove   //
//////////////////////
void mode_noisemove(void) {                 // Noisemove.    By: Andrew Tuline
  um_data_t *um_data = getAudioData();
  uint8_t *fftResult = (uint8_t*)um_data->u_data[2];

  int fadeoutDelay = (256 - SEGMENT.speed) / 96;
  if ((fadeoutDelay <= 1 ) || ((SEGENV.call % fadeoutDelay) == 0)) SEGMENT.fadeToBlackBy(4+ SEGMENT.speed/4);

  uint8_t numBins = map(SEGMENT.intensity,0,255,0,16);    // Map slider to fftResult bins.
  for (int i=0; i<numBins; i++) {                         // How many active bins are we using.
    unsigned locn = perlin16(strip.now*SEGMENT.speed+i*50000, strip.now*SEGMENT.speed);   // Get a new pixel location from moving noise.
    // if SEGLEN equals 1 locn will be always 0, hence we set the first pixel only
    locn = map(locn, 7500, 58000, 0, SEGLEN-1);           // Map that to the length of the strand, and ensure we don't go over.
    SEGMENT.setPixelColor(locn, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(i*64, false, PALETTE_SOLID_WRAP, 0), uint8_t(fftResult[i % 16]*4)));
  }
} // mode_noisemove()
static const char _data_FX_MODE_NOISEMOVE[] PROGMEM = "Noisemove@Move speed,Fade rate;!,!;!;01f;m12=0,si=0"; // Pixels, Beatsin


//////////////////////
//   ** Rocktaves   //
//////////////////////
void mode_rocktaves(void) {                 // Rocktaves. Same note from each octave is same colour.    By: Andrew Tuline
  um_data_t *um_data = getAudioData();
  float   FFT_MajorPeak = *(float*)  um_data->u_data[4];
  float   my_magnitude  = *(float*)   um_data->u_data[5] / 16.0f;

  SEGMENT.fadeToBlackBy(16);                              // Just in case something doesn't get faded.

  float frTemp = FFT_MajorPeak;
  uint8_t octCount = 0;                                   // Octave counter.
  uint8_t volTemp = 0;

  volTemp = 32.0f + my_magnitude * 1.5f;                  // brightness = volume (overflows are handled in next lines)
  if (my_magnitude < 48) volTemp = 0;                     // We need to squelch out the background noise.
  if (my_magnitude > 144) volTemp = 255;                  // everything above this is full brightness

  while ( frTemp > 249 ) {
    octCount++;                                           // This should go up to 5.
    frTemp = frTemp/2;
  }

  frTemp -= 132.0f;                                       // This should give us a base musical note of C3
  frTemp  = fabsf(frTemp * 2.1f);                         // Fudge factors to compress octave range starting at 0 and going to 255;

  unsigned i = map(beatsin8_t(8+octCount*4, 0, 255, 0, octCount*8), 0, 255, 0, SEGLEN-1);
  i = constrain(i, 0U, SEGLEN-1U);
  SEGMENT.addPixelColor(i, color_blend(SEGCOLOR(1), SEGMENT.color_from_palette((uint8_t)frTemp, false, PALETTE_SOLID_WRAP, 0), volTemp));
} // mode_rocktaves()
static const char _data_FX_MODE_ROCKTAVES[] PROGMEM = "Rocktaves@;!,!;!;01f;m12=1,si=0"; // Bar, Beatsin


///////////////////////
//   ** Waterfall    //
///////////////////////
// Combines peak detection with FFT_MajorPeak and FFT_Magnitude.
void mode_waterfall(void) {                   // Waterfall. By: Andrew Tuline
  // effect can work on single pixels, we just lose the shifting effect
  unsigned dataSize = sizeof(uint32_t) * SEGLEN;
  if (!SEGENV.allocateData(dataSize)) FX_FALLBACK_STATIC; //allocation failed
  uint32_t* pixels = reinterpret_cast<uint32_t*>(SEGENV.data);

  um_data_t *um_data    = getAudioData();
  uint8_t samplePeak    = *(uint8_t*)um_data->u_data[3];
  float   FFT_MajorPeak = *(float*)  um_data->u_data[4];
  uint8_t *maxVol       =  (uint8_t*)um_data->u_data[6];
  uint8_t *binNum       =  (uint8_t*)um_data->u_data[7];
  float   my_magnitude  = *(float*)   um_data->u_data[5] / 8.0f;

  if (FFT_MajorPeak < 1) FFT_MajorPeak = 1;                                         // log10(0) is "forbidden" (throws exception)

  if (SEGENV.call == 0) {
    for (unsigned i = 0; i < SEGLEN; i++) pixels[i] = BLACK;   // may not be needed as resetIfRequired() clears buffer
    SEGENV.aux0 = 255;
    SEGMENT.custom1 = *binNum;
    SEGMENT.custom2 = *maxVol * 2;
  }

  *binNum = SEGMENT.custom1;                              // Select a bin.
  *maxVol = SEGMENT.custom2 / 2;                          // Our volume comparator.

  uint8_t secondHand = micros() / (256-SEGMENT.speed)/500 + 1 % 16;
  if (SEGENV.aux0 != secondHand) {                        // Triggered millis timing.
    SEGENV.aux0 = secondHand;

    //uint8_t pixCol = (log10f((float)FFT_MajorPeak) - 2.26f) * 177;  // 10Khz sampling - log10 frequency range is from 2.26 (182hz) to 3.7 (5012hz). Let's scale accordingly.
    uint8_t pixCol = (log10f(FFT_MajorPeak) - 2.26f) * 150;           // 22Khz sampling - log10 frequency range is from 2.26 (182hz) to 3.967 (9260hz). Let's scale accordingly.
    if (FFT_MajorPeak < 182.0f) pixCol = 0;                           // handle underflow

    unsigned k = SEGLEN-1;
    if (samplePeak) {
      pixels[k] = (uint32_t)CRGB(CHSV(92,92,gamma8inv(92))); // use gamma inversion on brightness to restore pre 16.0 looks
    } else {
      pixels[k] = color_blend(SEGCOLOR(1), SEGMENT.color_from_palette(pixCol+SEGMENT.intensity, false, PALETTE_SOLID_WRAP, 0), (uint8_t)my_magnitude);
    }
    SEGMENT.setPixelColor(k, pixels[k]);
    // loop will not execute if SEGLEN equals 1
    for (unsigned i = 0; i < k; i++) {
      pixels[i] = pixels[i+1]; // shift left
      SEGMENT.setPixelColor(i, pixels[i]);
    }
  }
} // mode_waterfall()
static const char _data_FX_MODE_WATERFALL[] PROGMEM = "Waterfall@!,Adjust color,Select bin,Volume (min);!,!;!;01f;c2=0,m12=2,si=0"; // Circles, Beatsin


#ifndef WLED_DISABLE_2D


/////////////////////////
//  ** 2D Funky plank  //
/////////////////////////
void mode_2DFunkyPlank(void) {              // Written by ??? Adapted by Will Tatam.
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  int NUMB_BANDS = map(SEGMENT.custom1, 0, 255, 1, 16);
  int barWidth = (cols / NUMB_BANDS);
  int bandInc = 1;
  if (barWidth == 0) {
    // Matrix narrower than fft bands
    barWidth = 1;
    bandInc = (NUMB_BANDS / cols);
  }

  um_data_t *um_data = getAudioData();
  uint8_t *fftResult = (uint8_t*)um_data->u_data[2];

  if (SEGENV.call == 0) {
    SEGMENT.fill(BLACK);
  }

  uint8_t secondHand = micros()/(256-SEGMENT.speed)/500+1 % 64;
  if (SEGENV.aux0 != secondHand) {                        // Triggered millis timing.
    SEGENV.aux0 = secondHand;

    // display values of
    int b = 0;
    for (int band = 0; band < NUMB_BANDS; band += bandInc, b++) {
      int hue = fftResult[band % 16];
      int v = map(fftResult[band % 16], 0, 255, 10, 255);
      for (int w = 0; w < barWidth; w++) {
         int xpos = (barWidth * b) + w;
         SEGMENT.setPixelColorXY(xpos, 0, CHSV(hue, 255, gamma8inv(v))); // use gamma inversion on brightness to restore original pre 16.0 looks
      }
    }

    // Update the display:
    for (int i = (rows - 1); i > 0; i--) {
      for (int j = (cols - 1); j >= 0; j--) {
        SEGMENT.setPixelColorXY(j, i, SEGMENT.getPixelColorXY(j, i-1));
      }
    }
  }
} // mode_2DFunkyPlank
static const char _data_FX_MODE_2DFUNKYPLANK[] PROGMEM = "Funky Plank@Scroll speed,,# of bands;;;2f;si=0"; // Beatsin


/////////////////////////
//     2D Akemi        //
/////////////////////////
static uint8_t akemi[] PROGMEM = {
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,2,2,2,2,2,2,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,2,2,3,3,3,3,3,3,2,2,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,2,3,3,0,0,0,0,0,0,3,3,2,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,2,3,0,0,0,6,5,5,4,0,0,0,3,2,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,2,3,0,0,6,6,5,5,5,5,4,4,0,0,3,2,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,2,3,0,6,5,5,5,5,5,5,5,5,4,0,3,2,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,2,3,0,6,5,5,5,5,5,5,5,5,5,5,4,0,3,2,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,3,2,0,6,5,5,5,5,5,5,5,5,5,5,4,0,2,3,0,0,0,0,0,0,0,
  0,0,0,0,0,0,3,2,3,6,5,5,7,7,5,5,5,5,7,7,5,5,4,3,2,3,0,0,0,0,0,0,
  0,0,0,0,0,2,3,1,3,6,5,1,7,7,7,5,5,1,7,7,7,5,4,3,1,3,2,0,0,0,0,0,
  0,0,0,0,0,8,3,1,3,6,5,1,7,7,7,5,5,1,7,7,7,5,4,3,1,3,8,0,0,0,0,0,
  0,0,0,0,0,8,3,1,3,6,5,5,1,1,5,5,5,5,1,1,5,5,4,3,1,3,8,0,0,0,0,0,
  0,0,0,0,0,2,3,1,3,6,5,5,5,5,5,5,5,5,5,5,5,5,4,3,1,3,2,0,0,0,0,0,
  0,0,0,0,0,0,3,2,3,6,5,5,5,5,5,5,5,5,5,5,5,5,4,3,2,3,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,6,5,5,5,5,5,7,7,5,5,5,5,5,4,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,6,5,5,5,5,5,5,5,5,5,5,5,5,4,0,0,0,0,0,0,0,0,0,
  1,0,0,0,0,0,0,0,0,6,5,5,5,5,5,5,5,5,5,5,5,5,4,0,0,0,0,0,0,0,0,2,
  0,2,2,2,0,0,0,0,0,6,5,5,5,5,5,5,5,5,5,5,5,5,4,0,0,0,0,0,2,2,2,0,
  0,0,0,3,2,0,0,0,6,5,4,4,4,4,4,4,4,4,4,4,4,4,4,4,0,0,0,2,2,0,0,0,
  0,0,0,3,2,0,0,0,6,5,5,5,5,5,5,5,5,5,5,5,5,5,5,4,0,0,0,2,3,0,0,0,
  0,0,0,0,3,2,0,0,0,0,3,3,0,3,3,0,0,3,3,0,3,3,0,0,0,0,2,2,0,0,0,0,
  0,0,0,0,3,2,0,0,0,0,3,2,0,3,2,0,0,3,2,0,3,2,0,0,0,0,2,3,0,0,0,0,
  0,0,0,0,0,3,2,0,0,3,2,0,0,3,2,0,0,3,2,0,0,3,2,0,0,2,3,0,0,0,0,0,
  0,0,0,0,0,3,2,2,2,2,0,0,0,3,2,0,0,3,2,0,0,0,3,2,2,2,3,0,0,0,0,0,
  0,0,0,0,0,0,3,3,3,0,0,0,0,3,2,0,0,3,2,0,0,0,0,3,3,3,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,3,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};


// Distortion waves - ldirko
// https://editor.soulmatelights.com/gallery/1089-distorsion-waves
// adapted for WLED by @blazoncek, improvements by @dedehai
void mode_2Ddistortionwaves() {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  uint8_t speed = SEGMENT.speed/32;
  uint8_t scale = SEGMENT.intensity/32;
  if(SEGMENT.check2) scale += 192 / (cols+rows); // zoom out some more. note: not changing scale slider for backwards compatibility

  unsigned a  = strip.now/32;
  unsigned a2 = a/2;
  unsigned a3 = a/3;
  unsigned colsScaled = cols * scale;
  unsigned rowsScaled = rows * scale;

  unsigned cx =  beatsin16_t(10-speed,0,colsScaled);
  unsigned cy =  beatsin16_t(12-speed,0,rowsScaled);
  unsigned cx1 = beatsin16_t(13-speed,0,colsScaled);
  unsigned cy1 = beatsin16_t(15-speed,0,rowsScaled);
  unsigned cx2 = beatsin16_t(17-speed,0,colsScaled);
  unsigned cy2 = beatsin16_t(14-speed,0,rowsScaled);

  byte rdistort, gdistort, bdistort;

  unsigned xoffs = 0;
  for (int x = 0; x < cols; x++) {
    xoffs += scale;
    unsigned yoffs = 0;

    for (int y = 0; y < rows; y++) {
       yoffs += scale;

      if(SEGMENT.check3) {
        // alternate mode from original code
        rdistort = cos8_t (((x+y)*8+a2)&255)>>1;
        gdistort = cos8_t (((x+y)*8+a3+32)&255)>>1;
        bdistort = cos8_t (((x+y)*8+a+64)&255)>>1;
      } else {
        rdistort = cos8_t((cos8_t(((x<<3)+a )&255)+cos8_t(((y<<3)-a2)&255)+a3   )&255)>>1;
        gdistort = cos8_t((cos8_t(((x<<3)-a2)&255)+cos8_t(((y<<3)+a3)&255)+a+32 )&255)>>1;
        bdistort = cos8_t((cos8_t(((x<<3)+a3)&255)+cos8_t(((y<<3)-a) &255)+a2+64)&255)>>1;
      }

      byte valueR = rdistort + ((a- ( ((xoffs - cx)  * (xoffs - cx)  + (yoffs - cy)  * (yoffs - cy))>>7  ))<<1);
      byte valueG = gdistort + ((a2-( ((xoffs - cx1) * (xoffs - cx1) + (yoffs - cy1) * (yoffs - cy1))>>7 ))<<1);
      byte valueB = bdistort + ((a3-( ((xoffs - cx2) * (xoffs - cx2) + (yoffs - cy2) * (yoffs - cy2))>>7 ))<<1);

      valueR = cos8_t(valueR);
      valueG = cos8_t(valueG);
      valueB = cos8_t(valueB);

      if(SEGMENT.palette == 0) {
        // use RGB values (original color mode)
        SEGMENT.setPixelColorXY(x, y, RGBW32(valueR, valueG, valueB, 0));
      } else {
        // use palette
        uint8_t brightness = (valueR + valueG + valueB) / 3;
        if(SEGMENT.check1) { // map brightness to palette index
          SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, brightness, 255, LINEARBLEND_NOWRAP));
        } else {
          // color mapping: calculate hue from pixel color, map it to palette index
          CHSV hsvclr = rgb2hsv(CRGB(valueR>>2, valueG>>2, valueB>>2)); // scale colors down to not saturate for better hue extraction
          SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, hsvclr.h, brightness));
        }
      }
    }
  }

  // palette mode and not filling: smear-blur to cover up palette wrapping artefacts
  if(!SEGMENT.check1 && SEGMENT.palette)
    SEGMENT.blur(200, true);
}
static const char _data_FX_MODE_2DDISTORTIONWAVES[] PROGMEM = "Distortion Waves@!,Scale,,,,Fill,Zoom,Alt;;!;2;pal=0";


//Soap
//@Stepko
//Idea from https://www.youtube.com/watch?v=DiHBgITrZck&ab_channel=StefanPetrick
// adapted for WLED by @blazoncek, optimization by @dedehai
static void soapPixels(bool isRow, uint8_t *noise3d, CRGB *pixels) {
  const int  cols = SEG_W;
  const int  rows = SEG_H;
  const auto XY   = [&](int x, int y) { return x + y * cols; };
  const auto abs  = [](int x) { return x<0 ? -x : x; };
  const int  tRC  = isRow ? rows : cols; // transpose if isRow
  const int  tCR  = isRow ? cols : rows; // transpose if isRow
  const int  amplitude = max(1, (tCR - 8) >> 3) * (1 + (SEGMENT.custom1 >> 5));
  const int  shift = 0; //(128 - SEGMENT.custom2)*2;

  CRGB ledsbuff[tCR];

  for (int i = 0; i < tRC; i++) {
    int amount   = ((int)noise3d[isRow ? i*cols : i] - 128) * amplitude + shift; // use first row/column: XY(0,i)/XY(i,0)
    int delta    = abs(amount) >> 8;
    int fraction = abs(amount) & 255;
    for (int j = 0; j < tCR; j++) {
      int zD, zF;
      if (amount < 0) {
        zD = j - delta;
        zF = zD - 1;
      } else {
        zD = j + delta;
        zF = zD + 1;
      }
      int yA = abs(zD)%tCR;
      int yB = abs(zF)%tCR;
      int xA = i;
      int xB = i;
      if (isRow) {
        std::swap(xA,yA);
        std::swap(xB,yB);
      }
      const int indxA = XY(xA,yA);
      const int indxB = XY(xB,yB);
      CRGB PixelA;
      CRGB PixelB;
      if ((zD >= 0) && (zD < tCR)) PixelA = pixels[indxA];
      else                         PixelA = ColorFromPalette(SEGPALETTE, ~noise3d[indxA]*3);
      if ((zF >= 0) && (zF < tCR)) PixelB = pixels[indxB];
      else                         PixelB = ColorFromPalette(SEGPALETTE, ~noise3d[indxB]*3);
      ledsbuff[j] = (PixelA.nscale8(ease8InOutCubic(255 - fraction))) + (PixelB.nscale8(ease8InOutCubic(fraction)));
    }
    for (int j = 0; j < tCR; j++) {
      CRGB c = ledsbuff[j];
      if (isRow) std::swap(j,i);
      SEGMENT.setPixelColorXY(i, j, pixels[XY(i,j)] = c);
      if (isRow) std::swap(j,i);
    }
  }
}

void mode_2Dsoap() {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  const auto XY = [&](int x, int y) { return x + y * cols; };

  const size_t segSize = SEGMENT.width() * SEGMENT.height(); // prevent reallocation if mirrored or grouped
  const size_t dataSize = segSize * (sizeof(uint8_t) + sizeof(CRGB)); // pixels and noise
  if (!SEGENV.allocateData(dataSize + sizeof(uint32_t)*3)) FX_FALLBACK_STATIC; //allocation failed

  uint8_t  *noise3d    = reinterpret_cast<uint8_t*>(SEGENV.data);
  CRGB     *pixels     = reinterpret_cast<CRGB*>(SEGENV.data + segSize * sizeof(uint8_t));
  uint32_t *noisecoord = reinterpret_cast<uint32_t*>(SEGENV.data + dataSize); // x, y, z coordinates
  const uint32_t scale32_x = 160000U/cols;
  const uint32_t scale32_y = 160000U/rows;
  const uint32_t mov = MIN(cols,rows)*(SEGMENT.speed+2)/2;
  const uint8_t  smoothness = MIN(250,SEGMENT.intensity); // limit as >250 produces very little changes

  if (SEGENV.call == 0) for (int i = 0; i < 3; i++) noisecoord[i] = hw_random(); // init
  else                  for (int i = 0; i < 3; i++) noisecoord[i] += mov;

  for (int i = 0; i < cols; i++) {
    int32_t ioffset = scale32_x * (i - cols / 2);
    for (int j = 0; j < rows; j++) {
      int32_t joffset = scale32_y * (j - rows / 2);
      uint8_t data = perlin16(noisecoord[0] + ioffset, noisecoord[1] + joffset, noisecoord[2]) >> 8;
      noise3d[XY(i,j)] = scale8(noise3d[XY(i,j)], smoothness) + scale8(data, 255 - smoothness);
    }
  }
  // init also if dimensions changed
  if (SEGENV.call == 0 || SEGMENT.aux0 != cols || SEGMENT.aux1 != rows) {
    SEGMENT.aux0 = cols;
    SEGMENT.aux1 = rows;
    for (int i = 0; i < cols; i++) {
      for (int j = 0; j < rows; j++) {
        SEGMENT.setPixelColorXY(i, j, ColorFromPalette(SEGPALETTE,~noise3d[XY(i,j)]*3));
      }
    }
  }

  soapPixels(true,  noise3d, pixels); // rows
  soapPixels(false, noise3d, pixels); // cols
}
static const char _data_FX_MODE_2DSOAP[] PROGMEM = "Soap@!,Smoothness,Density;;!;2;pal=11";


//Idea from https://www.youtube.com/watch?v=HsA-6KIbgto&ab_channel=GreatScott%21
//Octopus (https://editor.soulmatelights.com/gallery/671-octopus)
//Stepko and Sutaburosu
// adapted for WLED by @blazoncek
void mode_2Doctopus() {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;
  const auto XY = [&](int x, int y) { return (x%cols) + (y%rows) * cols; };
  const uint8_t mapp = 180 / MAX(cols,rows);

  typedef struct {
    uint8_t angle;
    uint8_t radius;
  } map_t;

  const size_t dataSize = SEGMENT.width() * SEGMENT.height() * sizeof(map_t); // prevent reallocation if mirrored or grouped
  if (!SEGENV.allocateData(dataSize + 2)) FX_FALLBACK_STATIC; //allocation failed

  map_t *rMap = reinterpret_cast<map_t*>(SEGENV.data);
  uint8_t *offsX = reinterpret_cast<uint8_t*>(SEGENV.data + dataSize);
  uint8_t *offsY = reinterpret_cast<uint8_t*>(SEGENV.data + dataSize + 1);

  // re-init if SEGMENT dimensions or offset changed
  if (SEGENV.call == 0 || SEGENV.aux0 != cols || SEGENV.aux1 != rows || SEGMENT.custom1 != *offsX || SEGMENT.custom2 != *offsY) {
    SEGENV.step = 0; // t
    SEGENV.aux0 = cols;
    SEGENV.aux1 = rows;
    *offsX = SEGMENT.custom1;
    *offsY = SEGMENT.custom2;
    const int C_X = (cols / 2) + ((SEGMENT.custom1 - 128)*cols)/255;
    const int C_Y = (rows / 2) + ((SEGMENT.custom2 - 128)*rows)/255;
    for (int x = 0; x < cols; x++) {
      for (int y = 0; y < rows; y++) {
        int dx = (x - C_X);
        int dy = (y - C_Y);
        rMap[XY(x, y)].angle  = int(40.7436f * atan2_t(dy, dx));  // avoid 128*atan2()/PI
        rMap[XY(x, y)].radius = sqrtf(dx * dx + dy * dy) * mapp; //thanks Sutaburosu
      }
    }
  }

  SEGENV.step += SEGMENT.speed / 32 + 1;  // 1-4 range
  for (int x = 0; x < cols; x++) {
    for (int y = 0; y < rows; y++) {
      byte angle = rMap[XY(x,y)].angle;
      byte radius = rMap[XY(x,y)].radius;
      //CRGB c = CHSV(SEGENV.step / 2 - radius, 255, sin8_t(sin8_t((angle * 4 - radius) / 4 + SEGENV.step) + radius - SEGENV.step * 2 + angle * (SEGMENT.custom3/3+1)));
      unsigned intensity = sin8_t(sin8_t((angle * 4 - radius) / 4 + SEGENV.step/2) + radius - SEGENV.step + angle * (SEGMENT.custom3/4+1));
      //intensity = map((intensity*intensity) & 0xFFFF, 0, 65535, 0, 255); // add a bit of non-linearity for cleaner display -> no longer needed with proper gamma correction
      SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, SEGENV.step / 2 - radius, intensity));
    }
  }
}
static const char _data_FX_MODE_2DOCTOPUS[] PROGMEM = "Octopus@!,,Offset X,Offset Y,Legs,fasttan;;!;2;";


//Waving Cell
//@Stepko (https://editor.soulmatelights.com/gallery/1704-wavingcells)
// adapted for WLED by @blazoncek, improvements by @dedehai
void mode_2Dwavingcell() {
  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC; // not a 2D set-up

  const int cols = SEG_W;
  const int rows = SEG_H;

  uint32_t t = (strip.now*(SEGMENT.speed + 1))>>3;
  uint32_t aX = SEGMENT.custom1/16 + 9;
  uint32_t aY = SEGMENT.custom2/16 + 1;
  uint32_t aZ = SEGMENT.custom3 + 1;
   for (int x = 0; x < cols; x++) {
    for (int y = 0; y < rows; y++) {
      uint32_t wave = sin8_t((x * aX) + sin8_t((((y<<8) + t) * aY)>>8)) + cos8_t(y * aZ); // bit shifts to increase temporal resolution
      uint8_t colorIndex = wave + (t>>(8-(SEGMENT.check2*3)));
      SEGMENT.setPixelColorXY(x, y, ColorFromPalette(SEGPALETTE, colorIndex));
    }
  }
  SEGMENT.blur(SEGMENT.intensity);
}
static const char _data_FX_MODE_2DWAVINGCELL[] PROGMEM = "Waving Cell@!,Blur,Amplitude 1,Amplitude 2,Amplitude 3,,Flow;;!;2;ix=0";

#ifndef WLED_DISABLE_PARTICLESYSTEM2D

/*
  Particle System Vortex
  Particles sprayed from center with a rotating spray
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
#define NUMBEROFSOURCES 8
#undef NUMBEROFSOURCES

/*
  Particle Fireworks
  Rockets shoot up and explode in a random color, sometimes in a defined pattern
  by DedeHai (Damian Schneider)
*/
#define NUMBEROFSOURCES 8

void mode_particlefireworks(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint32_t numRockets;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, NUMBEROFSOURCES))
      FX_FALLBACK_STATIC; // allocation failed

    PartSys->setKillOutOfBounds(true); // out of bounds particles dont return (except on top, taken care of by gravity setting)
    PartSys->setWallHardness(120); // ground bounce is fixed
    numRockets = min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES);
    for (uint32_t j = 0; j < numRockets; j++) {
      PartSys->sources[j].source.ttl = 500 * j; // first rocket starts immediately, others follow soon
      PartSys->sources[j].source.vy = -1; // at negative speed, no particles are emitted and if rocket dies, it will be relaunched
    }
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  numRockets = map(SEGMENT.speed, 0 , 255, 4, min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES));

  PartSys->setWrapX(SEGMENT.check1);
  PartSys->setBounceY(SEGMENT.check2);
  PartSys->setGravity(map(SEGMENT.custom3, 0, 31, SEGMENT.check2 ? 1 : 0, 10)); // if bounded, set gravity to minimum of 1 or they will bounce at top
  PartSys->setMotionBlur(map(SEGMENT.custom2, 0, 255, 0, 245)); // anable motion blur

  // update the rockets, set the speed state
  for (uint32_t j = 0; j < numRockets; j++) {
      PartSys->applyGravity(PartSys->sources[j].source);
      PartSys->particleMoveUpdate(PartSys->sources[j].source, PartSys->sources[j].sourceFlags);
      if (PartSys->sources[j].source.ttl == 0) {
        if (PartSys->sources[j].source.vy > 0) { // rocket has died and is moving up. stop it so it will explode (is handled in the code below)
          PartSys->sources[j].source.vy = 0;
        }
        else if (PartSys->sources[j].source.vy < 0) { // rocket is exploded and time is up (ttl=0 and negative speed), relaunch it
          PartSys->sources[j].source.y = PS_P_RADIUS; // start from bottom
          PartSys->sources[j].source.x = (PartSys->maxX >> 2) + hw_random(PartSys->maxX >> 1); // centered half
          PartSys->sources[j].source.vy = (SEGMENT.custom3) + hw_random16(SEGMENT.custom1 >> 3) + 5; // rocket speed TODO: need to adjust for segment height
          PartSys->sources[j].source.vx = hw_random16(7) - 3; // not perfectly straight up
          PartSys->sources[j].source.sat = 30; // low saturation -> exhaust is off-white
          PartSys->sources[j].source.ttl = hw_random16(SEGMENT.custom1) + (SEGMENT.custom1 >> 1); // set fuse time
          PartSys->sources[j].maxLife = 40; // exhaust particle life
          PartSys->sources[j].minLife = 10;
          PartSys->sources[j].vx = 0;  // emitting speed
          PartSys->sources[j].vy = -5;  // emitting speed
          PartSys->sources[j].var = 4; // speed variation around vx,vy (+/- var)
        }
     }
  }
  // check each rocket's state and emit particles according to its state: moving up = emit exhaust, at top = explode; falling down = standby time
  uint32_t emitparticles, frequency, baseangle, hueincrement; // number of particles to emit for each rocket's state
  // variables for circular explosions
  [[maybe_unused]] int32_t speed, currentspeed, speedvariation, percircle;
  int32_t counter = 0;
  [[maybe_unused]] uint16_t angle;
  [[maybe_unused]] unsigned angleincrement;
  bool circularexplosion = false;

  // emit particles for each rocket
  for (uint32_t j = 0; j < numRockets; j++) {
    // determine rocket state by its speed:
    if (PartSys->sources[j].source.vy > 0) { // moving up, emit exhaust
      emitparticles = 1;
    }
    else if (PartSys->sources[j].source.vy < 0) { // falling down, standby time
      emitparticles = 0;
    }
    else { // speed is zero, explode!
      PartSys->sources[j].source.hue = hw_random16(); // random color
      PartSys->sources[j].source.sat = hw_random16(55) + 200;
      PartSys->sources[j].maxLife = 200;
      PartSys->sources[j].minLife = 100;
      PartSys->sources[j].source.ttl = hw_random16((2000 - ((uint32_t)SEGMENT.speed << 2))) + 550 - (SEGMENT.speed << 1); // standby time til next launch
      PartSys->sources[j].var = ((SEGMENT.intensity >> 4) + 5); // speed variation around vx,vy (+/- var)
      PartSys->sources[j].source.vy = -1; // set speed negative so it will emit no more particles after this explosion until relaunch
      #ifdef ESP8266
      emitparticles = hw_random16(SEGMENT.intensity >> 3) + (SEGMENT.intensity >> 3) + 5; // defines the size of the explosion
      #else
      emitparticles = hw_random16(SEGMENT.intensity >> 2) + (SEGMENT.intensity >> 2) + 5; // defines the size of the explosion
      #endif

      if (hw_random() & 1) { // 50% chance for circular explosion
        circularexplosion = true;
        speed = 2 + hw_random16(3) + ((SEGMENT.intensity >> 6));
        currentspeed = speed;
        angleincrement = 2730 + hw_random16(5461); // minimum 15° + random(30°)
        angle = hw_random16(); // random start angle
        baseangle = angle; // save base angle for modulation
        percircle = 0xFFFF / angleincrement + 1; // number of particles to make complete circles
        hueincrement = hw_random16() & 127; // &127 is equivalent to %128
        int circles = 1 + hw_random16(3) + ((SEGMENT.intensity >> 6));
        frequency = hw_random16() & 127; // modulation frequency (= "waves per circle"), x.4 fixed point
        emitparticles = percircle * circles;
        PartSys->sources[j].var = angle & 1; // 0 or 1 variation, angle is random
      }
    }
    uint32_t i;
    for (i = 0; i < emitparticles; i++) {
      if (circularexplosion) {
        int32_t sineMod = 0xEFFF + sin16_t((uint16_t)(((angle * frequency) >> 4) + baseangle)); // shifted to positive values
        currentspeed = (speed/2 + ((sineMod * speed) >> 16)) >> 1; // sine modulation on speed based on emit angle
        PartSys->angleEmit(PartSys->sources[j], angle, currentspeed); // note: compiler warnings can be ignored, variables are set just above
        counter++;
        if (counter > percircle) { // full circle completed, increase speed
          counter = 0;
          speed += 3 + ((SEGMENT.intensity >> 6)); // increase speed to form a second wave
          PartSys->sources[j].source.hue += hueincrement; // new color for next circle
          PartSys->sources[j].source.sat = 100 + hw_random16(156);
        }
        angle += angleincrement; // set angle for next particle
      }
      else { // random explosion or exhaust
        PartSys->sprayEmit(PartSys->sources[j]);
        if ((j % 3) == 0) {
          PartSys->sources[j].source.hue = hw_random16(); // random color for each particle (this is also true for exhaust, but that is white anyways)
        }
      }
    }
    if (i == 0) // no particles emitted, this rocket is falling
      PartSys->sources[j].source.y = 1000; // reset position so gravity wont pull it to the ground and bounce it (vy MUST stay negative until relaunch)
    circularexplosion = false; // reset for next rocket
  }
  if (SEGMENT.check3) { // fast speed, move particles twice
    for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
      PartSys->particleMoveUpdate(PartSys->particles[i], PartSys->particleFlags[i], nullptr, nullptr);
    }
  }
  PartSys->update(); // update and render
}
#undef NUMBEROFSOURCES
static const char _data_FX_MODE_PARTICLEFIREWORKS[] PROGMEM = "PS Fireworks@Launches,Explosion Size,Fuse,Blur,Gravity,Cylinder,Ground,Fast;;!;2;pal=11,ix=50,c1=40,c2=0,c3=12";

/*
  Particle Volcano
  Particles are sprayed from below, spray moves back and forth if option is set
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
#define NUMBEROFSOURCES 1
void mode_particlevolcano(void) {
  ParticleSystem2D *PartSys = nullptr;
  PSsettings2D volcanosettings;
  volcanosettings.asByte = 0b00000100; // PS settings for volcano movement: bounceX is enabled
  uint8_t numSprays; // note: so far only one tested but more is possible
  uint32_t i = 0;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, NUMBEROFSOURCES)) // init, no additional data needed
      FX_FALLBACK_STATIC; // allocation failed or not 2D

    PartSys->setBounceY(true);
    PartSys->setGravity(); // enable with default gforce
    PartSys->setKillOutOfBounds(true); // out of bounds particles dont return (except on top, taken care of by gravity setting)
    PartSys->setMotionBlur(230); // anable motion blur

    numSprays = min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES); // number of sprays
    for (i = 0; i < numSprays; i++) {
      PartSys->sources[i].source.hue = hw_random16();
      PartSys->sources[i].source.x = PartSys->maxX / (numSprays + 1) * (i + 1); // distribute evenly
      PartSys->sources[i].maxLife = 300; // lifetime in frames
      PartSys->sources[i].minLife = 250;
      PartSys->sources[i].sourceFlags.collide = true; // seeded particles will collide (if enabled)
      PartSys->sources[i].sourceFlags.perpetual = true; // source never dies
    }
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  numSprays = min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES); // number of volcanoes

  // change source emitting color from time to time, emit one particle per spray
  if (SEGMENT.call % (11 - (SEGMENT.intensity / 25)) == 0) { // every nth frame, cycle color and emit particles (and update the sources)
    for (i = 0; i < numSprays; i++) {
      PartSys->sources[i].source.y = PS_P_RADIUS + 5; // reset to just above the lower edge that is allowed for bouncing particles, if zero, particles already 'bounce' at start and loose speed.
      PartSys->sources[i].source.vy = 0; //reset speed (so no extra particlesettin is required to keep the source 'afloat')
      PartSys->sources[i].source.hue++; // = hw_random16(); //change hue of spray source (note: random does not look good)
      PartSys->sources[i].source.vx = PartSys->sources[i].source.vx > 0 ? (SEGMENT.custom1 >> 2) : -(SEGMENT.custom1 >> 2); // set moving speed but keep the direction given by PS
      PartSys->sources[i].vy = SEGMENT.speed >> 2; // emitting speed (upwards)
      PartSys->sources[i].vx = 0;
      PartSys->sources[i].var = SEGMENT.custom3 >> 1; // emiting variation = nozzle size (custom 3 goes from 0-31)
      PartSys->sprayEmit(PartSys->sources[i]);
      PartSys->setWallHardness(255); // full hardness for source bounce
      PartSys->particleMoveUpdate(PartSys->sources[i].source, PartSys->sources[i].sourceFlags, &volcanosettings); //move the source
    }
  }

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setColorByAge(SEGMENT.check1);
  PartSys->setBounceX(SEGMENT.check2);
  PartSys->setWallHardness(SEGMENT.custom2);

  if (SEGMENT.check3) // collisions enabled
    PartSys->enableParticleCollisions(true, SEGMENT.custom2); // enable collisions and set particle collision hardness
  else
    PartSys->enableParticleCollisions(false);

  PartSys->update(); // update and render
}
#undef NUMBEROFSOURCES
static const char _data_FX_MODE_PARTICLEVOLCANO[] PROGMEM = "PS Volcano@Speed,Intensity,Move,Bounce,Spread,AgeColor,Walls,Collide;;!;2;pal=35,sx=100,ix=190,c1=0,c2=160,c3=6,o1=1";

/*
  Particle Fire
  realistic fire effect using particles. heat based and using perlin-noise for wind
  by DedeHai (Damian Schneider)
*/
void mode_particlefire(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint32_t i; // index variable
  uint32_t numFlames; // number of flames: depends on fire width. for a fire width of 16 pixels, about 25-30 flames give good results

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, SEGMENT.vWidth(), 4)) //maximum number of source (PS may limit based on segment size); need 4 additional bytes for time keeping (uint32_t lastcall)
      FX_FALLBACK_STATIC; // allocation failed or not 2D
    SEGENV.aux0 = hw_random16(); // aux0 is wind position (index) in the perlin noise
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setWrapX(SEGMENT.check2);
  PartSys->setMotionBlur(SEGMENT.check1 * 170); // anable/disable motion blur
  PartSys->setSmearBlur(!SEGMENT.check1 * 60);  // enable smear blur if motion blur is not enabled

  uint32_t firespeed = max((uint8_t)100, SEGMENT.speed); //limit speed to 100 minimum, reduce frame rate to make it slower (slower speeds than 100 do not look nice)
  if (SEGMENT.speed < 100) { //slow, limit FPS
    uint32_t *lastcall = reinterpret_cast<uint32_t *>(PartSys->PSdataEnd);
    uint32_t period = strip.now - *lastcall;
    if (period < (uint32_t)map(SEGMENT.speed, 0, 99, 50, 10)) { // limit to 90FPS - 20FPS
      SEGMENT.call--; //skipping a frame, decrement the counter (on call0, this is never executed as lastcall is 0, so its fine to not check if >0)
      return; //do not update this frame
    }
    *lastcall = strip.now;
  }

  uint32_t spread = (PartSys->maxX >> 5) * (SEGMENT.custom3 + 1); //fire around segment center (in subpixel points)
  numFlames = min((uint32_t)PartSys->numSources, (4 + ((spread / PS_P_RADIUS) << 1))); // number of flames used depends on spread with, good value is (fire width in pixel) * 2
  uint32_t percycle = (numFlames * 2) / 3; // maximum number of particles emitted per cycle (TODO: for ESP826 maybe use flames/2)

  // update the flame sprays:
  for (i = 0; i < numFlames; i++) {
    if (SEGMENT.call & 1 && PartSys->sources[i].source.ttl > 0) { // every second frame
      PartSys->sources[i].source.ttl--;
    } else { // flame source is dead: initialize new flame: set properties of source
      PartSys->sources[i].source.x = (PartSys->maxX >> 1) - (spread >> 1) + hw_random(spread); // change flame position: distribute randomly on chosen width
      PartSys->sources[i].source.y = -(PS_P_RADIUS << 2); // set the source below the frame
      PartSys->sources[i].source.ttl = 20 + hw_random16((SEGMENT.custom1 * SEGMENT.custom1) >> 8) / (1 + (firespeed >> 5)); //'hotness' of fire, faster flames reduce the effect or flame height will scale too much with speed
      PartSys->sources[i].maxLife = hw_random16(SEGMENT.vHeight() >> 1) + 16; // defines flame height together with the vy speed, vy speed*maxlife/PS_P_RADIUS is the average flame height
      PartSys->sources[i].minLife = PartSys->sources[i].maxLife >> 1;
      PartSys->sources[i].vx = hw_random16(5) - 2; // emitting speed (sideways)
      PartSys->sources[i].vy = (SEGMENT.vHeight() >> 1) + (firespeed >> 4) + (SEGMENT.custom1 >> 4); // emitting speed (upwards)
      PartSys->sources[i].var = 2 + hw_random16(2 + (firespeed >> 4)); // speed variation around vx,vy (+/- var)
    }
  }

  if (SEGMENT.call % 3 == 0) { // update noise position and add wind
    SEGENV.aux0++; // position in the perlin noise matrix for wind generation
    if (SEGMENT.call % 10 == 0)
      SEGENV.aux1++; // move in noise y direction so noise does not repeat as often
    // add wind force to all particles
    int8_t windspeed = ((int16_t)(perlin8(SEGENV.aux0, SEGENV.aux1) - 127) * SEGMENT.custom2) >> 7;
    PartSys->applyForce(windspeed, 0);
  }
  SEGENV.step++;

  if (SEGMENT.check3) { //add turbulance (parameters and algorithm found by experimentation)
    if (SEGMENT.call % map(firespeed, 0, 255, 4, 15) == 0) {
      for (i = 0; i < PartSys->usedParticles; i++) {
        if (PartSys->particles[i].y < PartSys->maxY / 4) { // do not apply turbulance everywhere -> bottom quarter seems a good balance
          int32_t curl = ((int32_t)perlin8(PartSys->particles[i].x, PartSys->particles[i].y, SEGENV.step << 4) - 127);
          PartSys->particles[i].vx += (curl * (firespeed + 10)) >> 9;
        }
      }
    }
  }

  // emit faster sparks at first flame position, amount and speed mostly dependends on intensity
  if(hw_random8() < 10 + (SEGMENT.intensity >> 2)) {
    for (i = 0; i < PartSys->usedParticles; i++) {
      if (PartSys->particles[i].ttl == 0) { // find a dead particle
        PartSys->particles[i].ttl = hw_random16(SEGMENT.vHeight()) + 30;
        PartSys->particles[i].x = PartSys->sources[0].source.x;
        PartSys->particles[i].y = PartSys->sources[0].source.y;
        PartSys->particles[i].vx = PartSys->sources[0].source.vx;
        PartSys->particles[i].vy = (SEGMENT.vHeight() >> 1) + (firespeed >> 4) + ((30 + (SEGMENT.intensity >> 1) + SEGMENT.custom1) >> 4); // emitting speed (upwards)
        break; // emit only one particle
      }
    }
  }

  uint8_t j = hw_random16(); // start with a random flame (so each flame gets the chance to emit a particle if available particles is smaller than number of flames)
  for (i = 0; i < percycle; i++) {
    j = (j + 1) % numFlames;
    PartSys->flameEmit(PartSys->sources[j]);
  }

  PartSys->updateFire(SEGMENT.intensity); // update and render the fire
}
static const char _data_FX_MODE_PARTICLEFIRE[] PROGMEM = "PS Fire@Speed,Intensity,Flame Height,Wind,Spread,Smooth,Cylinder,Turbulence;;!;2;pal=35,sx=110,c1=110,c2=50,c3=31,o1=1";

/*
  PS Ballpit: particles falling down, user can enable these three options: X-wraparound, side bounce, ground bounce
  sliders control falling speed, intensity (number of particles spawned), inter-particle collision hardness (0 means no particle collisions) and render saturation
  this is quite versatile, can be made to look like rain or snow or confetti etc.
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/

/*
  Particle Waterfall
  Uses palette for particle color, spray source at top emitting particles, many config options
  by DedeHai (Damian Schneider)
*/
void mode_particlewaterfall(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint8_t numSprays;
  uint32_t i = 0;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, 12)) // init, request 12 sources, no additional data needed
      FX_FALLBACK_STATIC; // allocation failed or not 2D

    PartSys->setGravity();  // enable with default gforce
    PartSys->setKillOutOfBounds(true); // out of bounds particles dont return (except on top, taken care of by gravity setting)
    PartSys->setMotionBlur(190); // anable motion blur
    PartSys->setSmearBlur(30); // enable 2D blurring (smearing)
    for (i = 0; i < PartSys->numSources; i++) {
      PartSys->sources[i].source.hue = i*90;
      PartSys->sources[i].sourceFlags.collide = true; // seeded particles will collide
    #ifdef ESP8266
      PartSys->sources[i].maxLife = 250; // lifetime in frames (ESP8266 has less particles, make them short lived to keep the water flowing)
      PartSys->sources[i].minLife = 100;
    #else
      PartSys->sources[i].maxLife = 400; // lifetime in frames
      PartSys->sources[i].minLife = 150;
    #endif
    }
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setWrapX(SEGMENT.check1);   // cylinder
  PartSys->setBounceX(SEGMENT.check2); // walls
  PartSys->setBounceY(SEGMENT.check3); // ground
  PartSys->setWallHardness(SEGMENT.custom2);
  numSprays = min((int32_t)PartSys->numSources, max(PartSys->maxXpixel / 6, (int32_t)2)); // number of sprays depends on segment width
  if (SEGMENT.custom2 > 0) // collisions enabled
    PartSys->enableParticleCollisions(true, SEGMENT.custom2); // enable collisions and set particle collision hardness
  else {
    PartSys->enableParticleCollisions(false);
    PartSys->setWallHardness(120); // set hardness (for ground bounce) to fixed value if not using collisions
  }

  for (i = 0; i < numSprays; i++) {
      PartSys->sources[i].source.hue += 1 + hw_random16(SEGMENT.custom1>>1); // change hue of spray source
  }

  if (SEGMENT.call % (12 - (SEGMENT.intensity >> 5)) == 0 && SEGMENT.intensity > 0) { // every nth frame, emit particles, do not emit if intensity is zero
    for (i = 0; i < numSprays; i++) {
      PartSys->sources[i].vy = -SEGMENT.speed >> 3; // emitting speed, down
      //PartSys->sources[i].source.x = map(SEGMENT.custom3, 0, 31, 0, (PartSys->maxXpixel - numSprays * 2) * PS_P_RADIUS) + i * PS_P_RADIUS * 2; // emitter position
      PartSys->sources[i].source.x = map(SEGMENT.custom3, 0, 31, 0, (PartSys->maxXpixel - numSprays) * PS_P_RADIUS) + i * PS_P_RADIUS * 2; // emitter position
      PartSys->sources[i].source.y = PartSys->maxY + (PS_P_RADIUS * ((i<<2) + 4)); // source y position, few pixels above the top to increase spreading before entering the matrix
      PartSys->sources[i].var = (SEGMENT.custom1 >> 3); // emiting variation 0-32
      PartSys->sprayEmit(PartSys->sources[i]);
    }
  }

  if (SEGMENT.call % 20 == 0)
    PartSys->applyFriction(1); // add just a tiny amount of friction to help smooth things

  PartSys->update();   // update and render
}
static const char _data_FX_MODE_PARTICLEWATERFALL[] PROGMEM = "PS Waterfall@Speed,Intensity,Variation,Collide,Position,Cylinder,Walls,Ground;;!;2;pal=9,sx=15,ix=200,c1=32,c2=160,o3=1";

/*
  Particle Box, applies gravity to particles in either a random direction or random but only downwards (sloshing)
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particlebox(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint32_t i;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, 1, 0, true)) // init
      FX_FALLBACK_STATIC; // allocation failed or not 2D
    PartSys->setBounceX(true);
    PartSys->setBounceY(true);
    SEGENV.aux0 = hw_random16(); // position in perlin noise
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setWallHardness(min(SEGMENT.custom2, (uint8_t)200)); // wall hardness is 200 or more
  PartSys->enableParticleCollisions(true, max(2, (int)SEGMENT.custom2)); // enable collisions and set particle collision hardness
  int maxParticleSize = min(((SEGMENT.vWidth() * SEGMENT.vHeight()) >> 2), 255U); // max particle size based on matrix size
  unsigned currentParticleSize = map(SEGMENT.custom3, 0, 31, 0, maxParticleSize);
  PartSys->setUsedParticles(map(SEGMENT.intensity, 0, 255, 2, 153) / (1 + (currentParticleSize >> 4))); // 1% - 60%, reduce if using larger size
  if (SEGMENT.custom3 < 31)
    PartSys->setParticleSize(currentParticleSize); // set global size if not max (resets perParticleSize)
  else
    PartSys->perParticleSize = true; // per particle size, uses advPartProps.size (randomized below)

  // add in new particles if amount has changed
  for (i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->particles[i].ttl < 260) { // initialize dead particles
      PartSys->particles[i].ttl = 260; // full brigthness
      PartSys->particles[i].x = hw_random16(PartSys->maxX);
      PartSys->particles[i].y = hw_random16(PartSys->maxY);
      PartSys->particles[i].hue = hw_random8(); // make it colorful
      PartSys->particleFlags[i].perpetual = true; // never die
      PartSys->particleFlags[i].collide = true; // all particles colllide
      PartSys->advPartProps[i].size = hw_random8(maxParticleSize); // random size, used only if size is set to max (SEGMENT.custom3=31)
      break; // only spawn one particle per frame for less chaotic transitions
    }
  }

  if (SEGMENT.call % (((255 - SEGMENT.speed) >> 6) + 1) == 0 && SEGMENT.speed > 0) { // how often the force is applied depends on speed setting
    int32_t xgravity;
    int32_t ygravity;
    int32_t increment = (SEGMENT.speed >> 6) + 1;

    if (SEGMENT.check2) { // washing machine
      int speed = tristate_square8(strip.now >> 7, 90, 15) / ((400 - SEGMENT.speed) >> 3);
      SEGENV.aux0 += speed;
      if (speed == 0) SEGENV.aux0 = 190; //down (= 270°)
    }
    else
      SEGENV.aux0 -= increment;

    if (SEGMENT.check1) { // random, use perlin noise
      xgravity = ((int16_t)perlin8(SEGENV.aux0) - 127);
      ygravity = ((int16_t)perlin8(SEGENV.aux0 + 10000) - 127);
      // scale the gravity force
      xgravity = (xgravity * SEGMENT.custom1) / 128;
      ygravity = (ygravity * SEGMENT.custom1) / 128;
    }
    else { // go in a circle
      xgravity = ((int32_t)(SEGMENT.custom1) * cos16_t(SEGENV.aux0 << 8)) / 0xFFFF;
      ygravity = ((int32_t)(SEGMENT.custom1) * sin16_t(SEGENV.aux0 << 8)) / 0xFFFF;
    }
    if (SEGMENT.check3) { // sloshing, y force is always downwards
      if (ygravity > 0)
        ygravity = -ygravity;
    }

    PartSys->applyForce(xgravity, ygravity);
  }

  if ((SEGMENT.call & 0x0F) == 0) // every 16th frame
    PartSys->applyFriction(1);

  PartSys->update();   // update and render
}
static const char _data_FX_MODE_PARTICLEBOX[] PROGMEM = "PS Box@!,Particles,Tilt,Hardness,Size,Random,Washing Machine,Sloshing;;!;2;pal=53,ix=50,c3=1,o1=1";

/*
  Fuzzy Noise: Perlin noise 'gravity' mapping as in particles on 'noise hills' viewed from above
  calculates slope gradient at the particle positions and applies 'downhill' force, resulting in a fuzzy perlin noise display
  by DedeHai (Damian Schneider)
*/
void mode_particleperlin(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint32_t i;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, 1, 0, true)) // init with 1 source and advanced properties
      FX_FALLBACK_STATIC; // allocation failed or not 2D

    PartSys->setKillOutOfBounds(true); // should never happen, but lets make sure there are no stray particles
    PartSys->setMotionBlur(230); // anable motion blur
    PartSys->setBounceY(true);
    SEGENV.aux0 = rand();
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setWrapX(SEGMENT.check1);
  PartSys->setBounceX(!SEGMENT.check1);
  PartSys->setWallHardness(SEGMENT.custom1); // wall hardness
  PartSys->enableParticleCollisions(SEGMENT.check3, SEGMENT.custom1); // enable collisions and set particle collision hardness
  PartSys->setUsedParticles(map(SEGMENT.intensity, 0, 255, 25, 128)); // min is 10%, max is 50%
  PartSys->setSmearBlur(SEGMENT.check2 * 15); // enable 2D blurring (smearing)

  // apply 'gravity' from a 2D perlin noise map
  SEGENV.aux0 += 1 + (SEGMENT.speed >> 5); // noise z-position
  // update position in noise
  for (i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->particles[i].ttl == 0) { // revive dead particles (do not keep them alive forever, they can clump up, need to reseed)
      PartSys->particles[i].ttl = hw_random16(500) + 200;
      PartSys->particles[i].x = hw_random(PartSys->maxX);
      PartSys->particles[i].y = hw_random(PartSys->maxY);
      PartSys->particleFlags[i].collide = true; // particle colllides
    }
    uint32_t scale = 16 - ((31 - SEGMENT.custom3) >> 1);
    uint16_t xnoise = PartSys->particles[i].x / scale; // position in perlin noise, scaled by slider
    uint16_t ynoise = PartSys->particles[i].y / scale;
    int16_t baseheight = perlin8(xnoise, ynoise, SEGENV.aux0); // noise value at particle position
    PartSys->particles[i].hue = baseheight; // color particles to perlin noise value
    if (SEGMENT.call % 8 == 0) { // do not apply the force every frame, is too chaotic
      int8_t xslope = (baseheight + (int16_t)perlin8(xnoise - 10, ynoise, SEGENV.aux0));
      int8_t yslope = (baseheight + (int16_t)perlin8(xnoise, ynoise - 10, SEGENV.aux0));
      PartSys->applyForce(i, xslope, yslope);
    }
  }

  if (SEGMENT.call % (16 - (SEGMENT.custom2 >> 4)) == 0)
    PartSys->applyFriction(2);

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PARTICLEPERLIN[] PROGMEM = "PS Fuzzy Noise@Speed,Particles,Bounce,Friction,Scale,Cylinder,Smear,Collide;;!;2;pal=64,sx=50,ix=200,c1=130,c2=30,c3=5";

/*
  Particle smashing down like meteors and exploding as they hit the ground, has many parameters to play with
  by DedeHai (Damian Schneider)
*/
#define NUMBEROFSOURCES 8
void mode_particleimpact(void) {
  ParticleSystem2D *PartSys = nullptr;
  uint32_t numMeteors;
  PSsettings2D meteorsettings;
  meteorsettings.asByte = 0b00101000; // PS settings for meteors: bounceY and gravity enabled

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, NUMBEROFSOURCES)) // init, no additional data needed
      FX_FALLBACK_STATIC; // allocation failed or not 2D
    PartSys->setKillOutOfBounds(true);
    PartSys->setGravity(); // enable default gravity
    PartSys->setBounceY(true); // always use ground bounce
    PartSys->setWallRoughness(220); // high roughness
    numMeteors = min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES);
    for (uint32_t i = 0; i < numMeteors; i++) {
      PartSys->sources[i].source.ttl = hw_random16(10 * i); // set initial delay for meteors
      PartSys->sources[i].source.vy = 10; // at positive speeds, no particles are emitted and if particle dies, it will be relaunched
    }
  }
  else
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setWrapX(SEGMENT.check1);
  PartSys->setBounceX(SEGMENT.check2);
  PartSys->setMotionBlur(SEGMENT.custom3<<3);
  uint8_t hardness = map(SEGMENT.custom2, 0, 255, PS_P_MINSURFACEHARDNESS - 2, 255);
  PartSys->setWallHardness(hardness);
  PartSys->enableParticleCollisions(SEGMENT.check3, hardness); // enable collisions and set particle collision hardness
  numMeteors = min(PartSys->numSources, (uint32_t)NUMBEROFSOURCES);
  uint32_t emitparticles; // number of particles to emit for each rocket's state

  for (uint32_t i = 0; i < numMeteors; i++) {
    // determine meteor state by its speed:
    if ( PartSys->sources[i].source.vy < 0) // moving down, emit sparks
      emitparticles = 1;
    else if ( PartSys->sources[i].source.vy > 0) // moving up means meteor is on 'standby'
      emitparticles = 0;
    else { // speed is zero, explode!
      PartSys->sources[i].source.vy = 10; // set source speed positive so it goes into timeout and launches again
      emitparticles = map(SEGMENT.intensity, 0, 255, 10, hw_random16(PartSys->usedParticles>>2)); // defines the size of the explosion
    }
    for (int e = emitparticles; e > 0; e--) {
        PartSys->sprayEmit(PartSys->sources[i]);
    }
  }

  // update the meteors, set the speed state
  for (uint32_t i = 0; i < numMeteors; i++) {
    if (PartSys->sources[i].source.ttl) {
      PartSys->sources[i].source.ttl--; // note: this saves an if statement, but moving down particles age twice
      if (PartSys->sources[i].source.vy < 0) { // move down
        PartSys->applyGravity(PartSys->sources[i].source);
        PartSys->particleMoveUpdate(PartSys->sources[i].source, PartSys->sources[i].sourceFlags, &meteorsettings);

        // if source reaches the bottom, set speed to 0 so it will explode on next function call (handled above)
        if (PartSys->sources[i].source.y < PS_P_RADIUS<<1) { // reached the bottom pixel on its way down
          PartSys->sources[i].source.vy = 0; // set speed zero so it will explode
          PartSys->sources[i].source.vx = 0;
          PartSys->sources[i].sourceFlags.collide = true;
          #ifdef ESP8266
          PartSys->sources[i].maxLife = 900;
          PartSys->sources[i].minLife = 100;
          #else
          PartSys->sources[i].maxLife = 1250;
          PartSys->sources[i].minLife = 250;
          #endif
          PartSys->sources[i].source.ttl = hw_random16((768 - (SEGMENT.speed << 1))) + 40; // standby time til next launch (in frames)
          PartSys->sources[i].vy = (SEGMENT.custom1 >> 2);  // emitting speed y
          PartSys->sources[i].var = (SEGMENT.custom1 >> 2); // speed variation around vx,vy (+/- var)
        }
      }
    }
    else if (PartSys->sources[i].source.vy > 0) {  // meteor is exploded and time is up (ttl==0 and positive speed), relaunch it
      // reinitialize meteor
      PartSys->sources[i].source.y = PartSys->maxY + (PS_P_RADIUS << 2); // start 4 pixels above the top
      PartSys->sources[i].source.x = hw_random(PartSys->maxX);
      PartSys->sources[i].source.vy = -hw_random16(30) - 30; // meteor downward speed
      PartSys->sources[i].source.vx = hw_random16(50) - 25; // TODO: make this dependent on position so they do not move out of frame
      PartSys->sources[i].source.hue = hw_random16(); // random color
      PartSys->sources[i].source.ttl = 500; // long life, will explode at bottom
      PartSys->sources[i].sourceFlags.collide = false; // trail particles will not collide
      PartSys->sources[i].maxLife = 300; // spark particle life
      PartSys->sources[i].minLife = 100;
      PartSys->sources[i].vy = -9; // emitting speed (down)
      PartSys->sources[i].var = 3; // speed variation around vx,vy (+/- var)
    }
  }

  for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->particles[i].ttl > 5) PartSys->particles[i].ttl -= 5; //ttl is linked to brightness, this allows to use higher brightness but still a short spark lifespan
  }

  PartSys->update(); // update and render
}
#undef NUMBEROFSOURCES
static const char _data_FX_MODE_PARTICLEIMPACT[] PROGMEM = "PS Impact@Launches,!,Force,Hardness,Blur,Cylinder,Walls,Collide;;!;2;pal=0,sx=32,ix=85,c1=70,c2=130,c3=0,o3=1";

/*
  Particle Attractor, a particle attractor sits in the matrix center, a spray bounces around and seeds particles
  uses inverse square law like in planetary motion
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleattractor(void) {
  ParticleSystem2D *PartSys = nullptr;
  PSsettings2D sourcesettings;
  sourcesettings.asByte = 0b00001100; // PS settings for bounceY, bounceY used for source movement (it always bounces whereas particles do not)
  PSparticleFlags attractorFlags;
  attractorFlags.asByte = 0; // no flags set
  PSparticle *attractor; // particle pointer to the attractor
  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem2D(PartSys, 1, sizeof(PSparticle), true)) // init using 1 source and advanced particle settings
      FX_FALLBACK_STATIC; // allocation failed or not 2D
    PartSys->sources[0].source.hue = hw_random16();
    PartSys->sources[0].source.vx = -7; // will collied with wall and get random bounce direction
    PartSys->sources[0].sourceFlags.collide = true; // seeded particles will collide
    PartSys->sources[0].sourceFlags.perpetual = true; //source does not age
    #ifdef ESP8266
    PartSys->sources[0].maxLife = 200; // lifetime in frames (ESP8266 has less particles)
    PartSys->sources[0].minLife = 30;
    #else
    PartSys->sources[0].maxLife = 350; // lifetime in frames
    PartSys->sources[0].minLife = 50;
    #endif
    PartSys->sources[0].var = 4; // emiting variation
    PartSys->setWallHardness(255);  //bounce forever
    PartSys->setWallRoughness(200); //randomize wall bounce
  }
  else {
    PartSys = reinterpret_cast<ParticleSystem2D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  }

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setColorByAge(SEGMENT.check1);
  PartSys->setParticleSize(SEGMENT.custom1 >> 1); //set size globally
  PartSys->setUsedParticles(map(SEGMENT.intensity, 0, 255, 25, 190));
  attractor = reinterpret_cast<PSparticle *>(PartSys->PSdataEnd);
  // set attractor properties
  attractor->ttl = 100; // never dies
  if (SEGMENT.check2) {
    if ((SEGMENT.call % 3) == 0) // move slowly
      PartSys->particleMoveUpdate(*attractor, attractorFlags, &sourcesettings); // move the attractor
  }
  else {
    attractor->x = PartSys->maxX >> 1; // set to center
    attractor->y = PartSys->maxY >> 1;
  }
  if (SEGMENT.call == 0) {
    attractor->vx = PartSys->sources[0].source.vy; // set to spray movemement but reverse x and y
    attractor->vy = PartSys->sources[0].source.vx;
  }

  if (SEGMENT.custom2 > 0) // collisions enabled
    PartSys->enableParticleCollisions(true, map(SEGMENT.custom2, 1, 255, 120, 255)); // enable collisions and set particle collision hardness
  else
    PartSys->enableParticleCollisions(false);

  if (SEGMENT.call % 5 == 0)
    PartSys->sources[0].source.hue++;

  SEGENV.aux0 += 256; // emitting angle, one full turn in 255 frames (0xFFFF is 360°)
  if (SEGMENT.call % 2 == 0) // alternate direction of emit
    PartSys->angleEmit(PartSys->sources[0], SEGENV.aux0, 12);
  else
    PartSys->angleEmit(PartSys->sources[0], SEGENV.aux0 + 0x7FFF, 12); // emit at 180° as well
  // apply force
  uint32_t strength = SEGMENT.speed;
  um_data_t *um_data;
  if (UsermodManager::getUMData(&um_data, USERMOD_ID_AUDIOREACTIVE)) { // AR active, do not use simulated data
    uint32_t volumeSmth = (uint32_t)(*(float*) um_data->u_data[0]); // 0-255
    strength = (SEGMENT.speed * volumeSmth) >> 8;
  }
  for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
    PartSys->pointAttractor(i, *attractor, strength, SEGMENT.check3);
  }


  if (SEGMENT.call % (33 - SEGMENT.custom3) == 0)
    PartSys->applyFriction(2);
  PartSys->particleMoveUpdate(PartSys->sources[0].source, PartSys->sources[0].sourceFlags, &sourcesettings); // move the source
  PartSys->update(); // update and render
}
//static const char _data_FX_MODE_PARTICLEATTRACTOR[] PROGMEM = "PS Attractor@Mass,Particles,Size,Collide,Friction,AgeColor,Move,Swallow;;!;2;pal=9,sx=100,ix=82,c1=1,c2=0";
static const char _data_FX_MODE_PARTICLEATTRACTOR[] PROGMEM = "PS Attractor@Mass,Particles,Size,Collide,Friction,AgeColor,Move,Swallow;;!;2;pal=9,sx=100,ix=82,c1=2,c2=0";

/*
  Particle Spray, just a particle spray with many parameters
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/


/*
  Particle base Graphical Equalizer
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/


/*
  Particle rotating GEQ
  Particles sprayed from center with rotating spray
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
#define NUMBEROFSOURCES 16

/*
  Particle replacement of Ghost Rider by DedeHai (Damian Schneider), original FX by stepko adapted by Blaz Kristan (AKA blazoncek)
*/
#define MAXANGLESTEP 2200 //32767 means 180°

/*
  PS Blobs: large particles bouncing around, changing size and form
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/

/*
  Particle Galaxy, particles spiral like in a galaxy
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/

#endif //WLED_DISABLE_PARTICLESYSTEM2D
#endif // WLED_DISABLE_2D

///////////////////////////
// 1D Particle System FX //
///////////////////////////

#ifndef WLED_DISABLE_PARTICLESYSTEM1D
/*
  Particle version of Drip and Rain
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleDrip(void) {
  ParticleSystem1D *PartSys = nullptr;
  //uint8_t numSprays;
  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 4)) // init
      FX_FALLBACK_STATIC; // allocation failed or single pixel
    PartSys->setKillOutOfBounds(true); // out of bounds particles dont return (except on top, taken care of by gravity setting)
    PartSys->sources[0].source.hue = hw_random16();
    SEGENV.aux1 = 0xFFFF; // invalidate
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setBounce(true);
  PartSys->setWallHardness(50);

  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  PartSys->setGravity(SEGMENT.custom3 >> 1); // set gravity (8 is default strength)
  PartSys->setParticleSize(SEGMENT.check3); // 1 or 2 pixel rendering

  if (SEGMENT.check2) { //collisions enabled
    PartSys->enableParticleCollisions(true); //enable, full hardness
  }
  else
    PartSys->enableParticleCollisions(false);

  PartSys->sources[0].sourceFlags.collide = false; //drops do not collide

  if (SEGMENT.check1) { //rain mode, emit at random position, short life (3-8 seconds at 50fps)
    if (SEGMENT.custom1 == 0) //splash disabled, do not bounce raindrops
      PartSys->setBounce(false);
    PartSys->sources[0].var = 5;
    PartSys->sources[0].v = -(8 + (SEGMENT.speed >> 2)); //speed + var must be < 128, inverted speed (=down)
    // lifetime in frames
    PartSys->sources[0].minLife = 30;
    PartSys->sources[0].maxLife = 200;
    PartSys->sources[0].source.x = hw_random(PartSys->maxX); //random emit position
  }
  else { //drip
    PartSys->sources[0].var = 0;
    PartSys->sources[0].v = -(SEGMENT.speed >> 1); //speed + var must be < 128, inverted speed (=down)
    PartSys->sources[0].minLife = 3000;
    PartSys->sources[0].maxLife = 3000;
    PartSys->sources[0].source.x = PartSys->maxX - PS_P_RADIUS_1D;
  }

  if (SEGENV.aux1 != SEGMENT.intensity) //slider changed
    SEGENV.aux0 = 1; //must not be zero or "% 0" happens below which crashes on ESP32

  SEGENV.aux1 = SEGMENT.intensity; // save state

  // every nth frame emit a particle
  if (SEGMENT.call % SEGENV.aux0 == 0) {
    int32_t interval = 300 / ((SEGMENT.intensity) + 1);
    SEGENV.aux0 = interval + hw_random(interval + 5);
    // if (SEGMENT.check1) // rain mode
    //   PartSys->sources[0].source.hue = 0;
    // else
    PartSys->sources[0].source.hue = hw_random8(); //set random color  TODO: maybe also not random but color cycling? need another slider or checkmark for this.
    PartSys->sprayEmit(PartSys->sources[0]);
  }

  for (uint32_t i = 0; i < PartSys->usedParticles; i++) { // check all particles
    if (PartSys->particles[i].ttl) {
      if (PartSys->particleFlags[i].collide == false) { // use collision flag to identify splash particles
        if (PartSys->particles[i].x < (PS_P_RADIUS_1D << 1)) { // reached bottom
          if (PartSys->particles[i].ttl > 120) // short life: make drop particle fade out and die
            PartSys->particles[i].ttl = 120;
          if (SEGMENT.custom1 > 0) { // splash enabled
            PartSys->particles[i].ttl = 0; // kill drop particle, replace with splash
            PartSys->sources[0].maxLife = 160;
            PartSys->sources[0].minLife = 40;
            PartSys->sources[0].var = 10 + (SEGMENT.custom1 >> 3);
            PartSys->sources[0].v = 0;
            PartSys->sources[0].source.hue = PartSys->particles[i].hue;
            PartSys->sources[0].source.x = PS_P_RADIUS_1D;
            PartSys->sources[0].sourceFlags.collide = true; //splashes do collide if enabled
            for (int j = 0; j < 2 + (SEGMENT.custom1 >> 2); j++) {
              PartSys->sprayEmit(PartSys->sources[0]);
            }
          }
        }
      } else {
        PartSys->particles[i].ttl--; // age splash particles faster (allows for higher splash brightness)
      }
    }

    if (SEGMENT.check1) { //rain mode, fade hue to max
      if (PartSys->particles[i].hue < 245)
        PartSys->particles[i].hue += 8;
    }
    //increase speed on high settings by calling the move function twice note: this can lead to missed collisions
    if (SEGMENT.speed > 200)
      PartSys->particleMoveUpdate(PartSys->particles[i], PartSys->particleFlags[i]);
  }

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PARTICLEDRIP[] PROGMEM = "PS DripDrop@Speed,!,Splash,Blur,Gravity,Rain,PushSplash,Smooth;,!;!;1;pal=0,sx=150,ix=25,c1=220,c2=30,c3=21";


/*
  Particle Version of "Bouncing Balls by Aircoookie"
  Also does rolling balls and juggle (and popcorn)
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particlePinball(void) {
  ParticleSystem1D *PartSys = nullptr;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 1, 128, 0, true)) // init
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->sources[0].sourceFlags.collide = true; // seeded particles will collide (if enabled)
    PartSys->sources[0].source.x = -1000; // shoot up from below
    //PartSys->setKillOutOfBounds(true); // out of bounds particles dont return (except on top, taken care of by gravity setting)
    SEGENV.aux0 = 1;
    SEGENV.aux1 = 5000; // set settings out of range to ensure uptate on first call
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS

  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  //uint32_t hardness = 240 + (SEGMENT.custom1>>4);
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setGravity(map(SEGMENT.custom3, 0 , 31, 0 , 8)); // set gravity (8 is default strength)
  PartSys->setBounce(SEGMENT.custom3); // disables bounce if no gravity is used
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  PartSys->enableParticleCollisions(SEGMENT.check1, 255); // enable collisions and set particle collision to high hardness
  PartSys->setColorByPosition(SEGMENT.check3);
  uint32_t maxParticles = max(20, SEGMENT.intensity / (1 + (SEGMENT.check2 * (SEGMENT.custom1 >> 5)))); // max particles depends on intensity and rolling balls mode + size
  if (SEGMENT.custom1 < 255)
    PartSys->setParticleSize(SEGMENT.custom1); // set size globally
  else {
    PartSys->perParticleSize = true; // use random individual particle size (see below)
    maxParticles *= 2; // use more particles if individual s  ize is used as there is more space
  }
  PartSys->setUsedParticles(maxParticles); // reduce if using larger size and rolling balls mode

  bool updateballs = false;
  if (SEGENV.aux1 != SEGMENT.speed + SEGMENT.intensity + SEGMENT.check2 + SEGMENT.custom1 + PartSys->usedParticles) { // user settings change or more particles are available
    SEGENV.step = SEGMENT.call; // reset delay
    updateballs = true;
    PartSys->sources[0].maxLife = SEGMENT.custom3 ? 1000 : 0xFFFF; // maximum lifetime in frames/2 (very long if not using gravity, this is enough to travel 4000 pixels at min speed)
    PartSys->sources[0].minLife = PartSys->sources[0].maxLife >> 1;
  }

  if (SEGMENT.check2) { // rolling balls
    PartSys->setGravity(0);
    PartSys->setWallHardness(255);
    int speedsum = 0;
    for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
        PartSys->particles[i].ttl = 500; // keep particles alive
      if (updateballs) { // speed changed or particle is dead, set particle properties
        PartSys->particleFlags[i].collide = true;
        if (PartSys->particles[i].x == 0) { // still at initial position
          PartSys->particles[i].x = hw_random16(PartSys->maxX); // random initial position for all particles
          PartSys->particles[i].vx = (hw_random16() & 0x01) ? 1 : -1; // random initial direction
        }
        PartSys->particles[i].hue = hw_random8(); //set ball colors to random
        PartSys->advPartProps[i].sat = 255;
        PartSys->advPartProps[i].size = hw_random8(); // set ball size for individual size mode
      }
      speedsum += abs(PartSys->particles[i].vx);
    }
    int32_t avgSpeed = speedsum / PartSys->usedParticles;
    int32_t setSpeed = 2 + (SEGMENT.speed >> 2);
    if (avgSpeed < setSpeed) { // if balls are slow, speed up some of them at random to keep the animation going
      for (int i = 0; i < setSpeed - avgSpeed; i++) {
        int idx = hw_random16(PartSys->usedParticles);
        if (abs(PartSys->particles[idx].vx) < PS_P_MAXSPEED)
          PartSys->particles[idx].vx += PartSys->particles[idx].vx >= 0 ? 1 : -1; // add 1, keep direction
      }
    }
    else if (avgSpeed > setSpeed + 8) // if avg speed is too high, apply friction to slow them down
      PartSys->applyFriction(1);
  }
  else { // bouncing balls
    PartSys->setWallHardness(220);
    PartSys->sources[0].var = SEGMENT.speed >> 3;
    int32_t newspeed = 2 + (SEGMENT.speed >> 1) - (SEGMENT.speed >> 3);
    PartSys->sources[0].v = newspeed;
    //check for balls that are 'laying on the ground' and remove them
    for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
      if (PartSys->particles[i].ttl < 50) PartSys->particles[i].ttl = 0; // no dark particles
      else if (PartSys->particles[i].vx == 0 && PartSys->particles[i].x < (PS_P_RADIUS_1D + SEGMENT.custom1))
        PartSys->particles[i].ttl -= 50; // age fast

      if (updateballs) {
        if (SEGMENT.custom3 == 0) // gravity off, update speed
          PartSys->particles[i].vx = PartSys->particles[i].vx > 0 ? newspeed : -newspeed; //keep the direction
      }
    }

    // every nth frame emit a ball
    if (SEGMENT.call > SEGENV.step) {
      int interval = 260 - ((int)SEGMENT.intensity);
      SEGENV.step += interval + hw_random16(interval);
      PartSys->sources[0].source.hue = hw_random16(); //set ball color
      PartSys->sources[0].sat = 255;
      PartSys->sources[0].size = hw_random8(); //set ball size
      PartSys->sprayEmit(PartSys->sources[0]);
    }
  }
  SEGENV.aux1 = SEGMENT.speed + SEGMENT.intensity + SEGMENT.check2 + SEGMENT.custom1 + PartSys->usedParticles;
  //for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
  //  PartSys->particleMoveUpdate(PartSys->particles[i], PartSys->particleFlags[i]); // double the speed  note: this leads to bad collisions, also need to run collision detection before
  //}

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PSPINBALL[] PROGMEM = "PS Pinball@Speed,!,Size,Blur,Gravity,Collide,Rolling,Position Color;,!;!;1;pal=0,ix=220,c2=0,c3=8,o1=1";

/*
  Particle Replacement for original Dancing Shadows:
  "Spotlights moving back and forth that cast dancing shadows.
  Shine this through tree branches/leaves or other close-up objects that cast
  interesting shadows onto a ceiling or tarp.
  By Steve Pomeroy @xxv"
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/

/*
  Particle Fireworks 1D replacement
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleFireworks1D(void) {
  ParticleSystem1D *PartSys = nullptr;
  uint8_t *forcecounter;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 4, 150, 4, true)) // init advanced particle system
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setKillOutOfBounds(true);
    PartSys->sources[0].sourceFlags.custom1 = 1; // set rocket state to standby
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  forcecounter = PartSys->PSdataEnd;
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  int32_t gravity = (1 + (SEGMENT.speed >> 3)); // gravity value used for rocket speed calculation
  PartSys->setGravity(SEGMENT.speed ? gravity : 0); // set gravity
  PartSys->setParticleSize(SEGMENT.check3); // 1 or 2 pixel rendering (global size, disables per particle size)

  if (PartSys->sources[0].sourceFlags.custom1 == 1) { // rocket is on standby
    PartSys->sources[0].source.ttl--;
    if (PartSys->sources[0].source.ttl == 0) { // time is up, relaunch

      if (hw_random8() < SEGMENT.custom1) // randomly choose direction according to slider, fire at start of segment if true
        SEGENV.aux0 = 1;
      else
        SEGENV.aux0 = 0;

      PartSys->sources[0].sourceFlags.custom1 = 0; //flag used for rocket state
      PartSys->sources[0].source.hue = hw_random16(); // different color for each launch
      PartSys->sources[0].var = 10 * SEGMENT.check2; // emit variation, 0 if trail mode is off
      PartSys->sources[0].v = -10 * SEGMENT.check2; // emit speed, 0 if trail mode is off
      PartSys->sources[0].minLife = 180;
      PartSys->sources[0].maxLife = SEGMENT.check2 ? 700 : 240; // exhaust particle life
      PartSys->sources[0].source.x = SEGENV.aux0 * PartSys->maxX; // start from bottom or top
      uint32_t speed = sqrtf((gravity * ((PartSys->maxX >> 2) + hw_random16(PartSys->maxX >> 1))) >> 4); // set speed such that rocket explods in frame
      PartSys->sources[0].source.vx = min(speed, (uint32_t)127);
      PartSys->sources[0].source.ttl = 4000;
      PartSys->sources[0].sat = 30; // low saturation exhaust
      PartSys->sources[0].sourceFlags.reversegrav = false ; // normal gravity

      if (SEGENV.aux0) { // inverted rockets launch from end
        PartSys->sources[0].sourceFlags.reversegrav = true;
        //PartSys->sources[0].source.x = PartSys->maxX; // start from top
        PartSys->sources[0].source.vx = -PartSys->sources[0].source.vx; // revert direction
        PartSys->sources[0].v = -PartSys->sources[0].v; // invert exhaust emit speed
      }
    }
  }
  else { // rocket is launched
    int32_t rocketgravity = -gravity;
    int32_t currentspeed = PartSys->sources[0].source.vx;
    if (SEGENV.aux0) { // negative speed rocket
      rocketgravity = -rocketgravity;
      currentspeed = -currentspeed;
    }
    PartSys->applyForce(PartSys->sources[0].source, rocketgravity, forcecounter[0]);
    PartSys->particleMoveUpdate(PartSys->sources[0].source, PartSys->sources[0].sourceFlags);
    PartSys->particleMoveUpdate(PartSys->sources[0].source, PartSys->sources[0].sourceFlags); // increase rocket speed by calling the move function twice, also ages twice
    uint32_t rocketheight = SEGENV.aux0 ? PartSys->maxX - PartSys->sources[0].source.x : PartSys->sources[0].source.x;

    if (currentspeed < 0 && PartSys->sources[0].source.ttl > 50) // reached apogee
      PartSys->sources[0].source.ttl = 50 - gravity;// min((uint32_t)50, 15 + (rocketheight >> (PS_P_RADIUS_SHIFT_1D + 3))); // alive for a few more frames

    if (PartSys->sources[0].source.ttl < 2) { // explode
      PartSys->sources[0].sourceFlags.custom1 = 1; // set standby state
      PartSys->sources[0].var = 5 + ((((PartSys->maxX >> 1) + rocketheight) * (20 + (SEGMENT.intensity << 1))) / (PartSys->maxX << 2)); // set explosion particle speed
      PartSys->sources[0].minLife = 1200;
      PartSys->sources[0].maxLife = 2600;
      PartSys->sources[0].source.ttl = 100 + hw_random16(64 - (SEGMENT.speed >> 2)); // standby time til next launch
      PartSys->sources[0].sat = SEGMENT.custom3 < 16 ? 10 + (SEGMENT.custom3 << 4) : 255; //color saturation
      PartSys->sources[0].size = SEGMENT.check3 ? hw_random16(SEGMENT.intensity) : 0; // random particle size in explosion
      uint32_t explosionsize = 8 + (PartSys->maxXpixel >> 2) + (PartSys->sources[0].source.x >> (PS_P_RADIUS_SHIFT_1D - 1));
      explosionsize += hw_random16((explosionsize * SEGMENT.intensity) >> 8);
      PartSys->setColorByAge(false); // disable
      PartSys->setColorByPosition(false); // disable
      for (uint32_t e = 0; e < explosionsize; e++) { // emit explosion particles
        int idx = PartSys->sprayEmit(PartSys->sources[0]); // emit a particle
        if (idx < 0) break; // no more particles available
        if(SEGMENT.custom3 > 23) {
          if(SEGMENT.custom3 == 31) { // highest slider value
            PartSys->setColorByAge(SEGMENT.check1); // color by age if colorful mode is enabled
            PartSys->setColorByPosition(!SEGMENT.check1); // color by position otherwise
          }
          else { // if custom3 is set to high value (but not highest), set particle color by initial speed
            PartSys->particles[idx].hue = map(abs(PartSys->particles[idx].vx), 0, PartSys->sources[0].var, 0, 16 + hw_random16(200)); // set hue according to speed, use random amount of palette width
            PartSys->particles[idx].hue += PartSys->sources[0].source.hue; // add hue offset of the rocket (random starting color)
          }
        }
        else {
          if (SEGMENT.check1) // colorful mode
            PartSys->sources[0].source.hue = hw_random16(); //random color for each particle
        }
      }
    }
  }
  if ((SEGMENT.call & 0x01) == 0 && PartSys->sources[0].sourceFlags.custom1 == false) // every second frame and not in standby
    PartSys->sprayEmit(PartSys->sources[0]); // emit exhaust particle

  if ((SEGMENT.call & 0x03) == 0) // every fourth frame
    PartSys->applyFriction(1); // apply friction to all particles

  PartSys->update(); // update and render

  for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->particles[i].ttl > 20) PartSys->particles[i].ttl -= 20; //ttl is linked to brightness, this allows to use higher brightness but still a short spark lifespan
    else PartSys->particles[i].ttl = 0;
  }
}
static const char _data_FX_MODE_PS_FIREWORKS1D[] PROGMEM = "PS Fireworks 1D@Gravity,Explosion,Firing side,Blur,Color,Colorful,Trail,Smooth;,!;!;1;c2=30,o1=1";

/*
  Particle based Sparkle effect
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleSparkler(void) {
  ParticleSystem1D *PartSys = nullptr;
  uint32_t numSparklers;
  PSsettings1D sparklersettings;
  sparklersettings.asByte = 0; // PS settings for sparkler (set below)

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 16, 128 ,0, true)) // init, no additional data needed
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
  } else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)

  sparklersettings.wrap = !SEGMENT.check2;
  sparklersettings.bounce = SEGMENT.check2; // note: bounce always takes priority over wrap

  numSparklers = PartSys->numSources;
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur/overlay
  //PartSys->setSmearBlur(SEGMENT.custom2); // anable smearing blur
  PartSys->setParticleSize( SEGMENT.check3 ? 60 : 0); // single pixel or large particle rendering

  for (uint32_t i = 0; i < numSparklers; i++) {
    PartSys->sources[i].source.hue = hw_random16();
    PartSys->sources[i].var = 0; // sparks stationary
    PartSys->sources[i].minLife = 150 + SEGMENT.intensity;
    PartSys->sources[i].maxLife = 250 + (SEGMENT.intensity << 1);
    int32_t speed = SEGMENT.speed >> 1;
    if (SEGMENT.check1) // sparks move (slide option)
      PartSys->sources[i].var = SEGMENT.intensity >> 3;
    PartSys->sources[i].source.vx = PartSys->sources[i].source.vx > 0 ? speed : -speed; // update speed, do not change direction
    PartSys->sources[i].source.ttl = 400; // replenish its life (setting it perpetual uses more code)
    PartSys->sources[i].sat = SEGMENT.custom1; // color saturation
    if (SEGMENT.speed == 255) // random position at highest speed setting
      PartSys->sources[i].source.x = hw_random(PartSys->maxX);
    else
      PartSys->particleMoveUpdate(PartSys->sources[i].source, PartSys->sources[i].sourceFlags, &sparklersettings); //move sparkler
  }

  numSparklers = min(1 + (SEGMENT.custom3 >> 1), (int)numSparklers);  // set used sparklers, 1 to 16

  if (SEGENV.aux0 != SEGMENT.custom3) { //number of used sparklers changed, redistribute
    for (uint32_t i = 1; i < numSparklers; i++) {
      PartSys->sources[i].source.x = (PartSys->sources[0].source.x + (PartSys->maxX / numSparklers) * i ) % PartSys->maxX; //distribute evenly
    }
  }
  SEGENV.aux0 = SEGMENT.custom3;

  for (uint32_t i = 0; i < numSparklers; i++) {
    if (hw_random()  % (((271 - SEGMENT.intensity) >> 4)) == 0)
      PartSys->sprayEmit(PartSys->sources[i]); //emit a particle
  }

  PartSys->update(); // update and render

  for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->particles[i].ttl > (64 - (SEGMENT.intensity >> 2))) PartSys->particles[i].ttl -= (64 - (SEGMENT.intensity >> 2)); //ttl is linked to brightness, this allows to use higher brightness but still a short spark lifespan
    else PartSys->particles[i].ttl = 0;
  }
}
static const char _data_FX_MODE_PS_SPARKLER[] PROGMEM = "PS Sparkler@Move,!,Saturation,Blur,Sparklers,Slide,Bounce,Large;,!;!;1;pal=0,sx=255,c1=0,c2=0,c3=6";

/*
  Particle based Hourglass, particles falling at defined intervals
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleHourglass(void) {
  ParticleSystem1D *PartSys = nullptr;
  constexpr int positionOffset = PS_P_RADIUS_1D / 2;; // resting position offset
  bool* direction;
  uint32_t* settingTracker;
  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 0, 255, 8, false)) // init
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setBounce(true);
    PartSys->setWallHardness(100);
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  settingTracker = reinterpret_cast<uint32_t *>(PartSys->PSdataEnd);  //assign data pointer
  direction = reinterpret_cast<bool *>(PartSys->PSdataEnd + 4);  //assign data pointer
  PartSys->setUsedParticles(1 + ((SEGMENT.intensity * 255) >> 8));
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  PartSys->setGravity(map(SEGMENT.custom3, 0, 31, 1, 30));
  PartSys->enableParticleCollisions(true, 64); // hardness value (found by experimentation on different settings)

  uint32_t colormode = SEGMENT.custom1 >> 5; // 0-7

  if (SEGMENT.intensity != *settingTracker) { // initialize
    *settingTracker = SEGMENT.intensity;
    for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
      PartSys->particleFlags[i].reversegrav = true; // resting particles dont fall
      *direction = 0; // down
      SEGENV.aux1 = 1; // initialize below
    }
    SEGENV.aux0 = PartSys->usedParticles - 1; // initial state, start with highest number particle
  }

  // re-order particles in case heavy collisions flipped particles (highest number index particle is on the "bottom")
  for (uint32_t i = 0; i < PartSys->usedParticles - 1; i++) {
    if (PartSys->particles[i].x < PartSys->particles[i+1].x && PartSys->particleFlags[i].fixed == false && PartSys->particleFlags[i+1].fixed == false) {
      std::swap(PartSys->particles[i].x, PartSys->particles[i+1].x);
    }
  }
  // calculate target position depending on direction
  auto calcTargetPos = [&](size_t i) {
    return PartSys->particleFlags[i].reversegrav ?
          PartSys->maxX - i * PS_P_RADIUS_1D - positionOffset
        : (PartSys->usedParticles - i) * PS_P_RADIUS_1D - positionOffset;
  };

  for (uint32_t i = 0; i < PartSys->usedParticles; i++) { // check if particle reached target position after falling
    if (PartSys->particleFlags[i].fixed == false && abs(PartSys->particles[i].vx) < 5) {
      int32_t targetposition = calcTargetPos(i);
      bool belowtarget = PartSys->particleFlags[i].reversegrav ? (PartSys->particles[i].x > targetposition) : (PartSys->particles[i].x < targetposition);
      bool closeToTarget = abs(targetposition - PartSys->particles[i].x) < PS_P_RADIUS_1D;
      if (belowtarget || closeToTarget) { // overshot target or close to target and slow speed
        PartSys->particles[i].x = targetposition; // set exact position
        PartSys->particleFlags[i].fixed = true;   // pin particle
      }
    }
    if (colormode == 7)
      PartSys->setColorByPosition(true); // color fixed by position
    else {
      PartSys->setColorByPosition(false);
      uint8_t basehue = ((SEGMENT.custom1 & 0x1F) << 3); // use 5 LSBs to select color
      switch(colormode) {
        case 0: PartSys->particles[i].hue = 120; break; // fixed at 120, if flip is activated, this can make red and green (use palette 34)
        case 1: PartSys->particles[i].hue = basehue; break; // fixed selectable color
        case 2: // 2 colors inverleaved (same code as 3)
        case 3: PartSys->particles[i].hue = ((SEGMENT.custom1 & 0x1F) << 1) + (i % 3)*74; break; // 3 interleved colors
        case 4: PartSys->particles[i].hue = basehue + (i * 255) / PartSys->usedParticles;  break; // gradient palette colors
        case 5: PartSys->particles[i].hue = basehue + (i * 1024) / PartSys->usedParticles;  break; // multi gradient palette colors
        case 6: PartSys->particles[i].hue = i + (strip.now >> 3);  break; // disco! moving color gradient
        default: break; // use color by position
      }
    }
    if (SEGMENT.check1 && !PartSys->particleFlags[i].reversegrav) // flip color when fallen
      PartSys->particles[i].hue += 120;
  }

  if (SEGENV.aux1 == 1) { // last countdown call before dropping starts, reset all particles
    for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
      PartSys->particleFlags[i].collide = true;
      PartSys->particleFlags[i].perpetual = true;
      PartSys->particles[i].ttl = 260;
      PartSys->particles[i].x = calcTargetPos(i);
      PartSys->particleFlags[i].fixed = true;
    }
  }

  if (SEGENV.aux1 == 0) { // countdown passed, run
    if (strip.now >= SEGENV.step) { // drop a particle
      // set next drop time
      if (SEGMENT.check3 && *direction) // fast reset
        SEGENV.step = strip.now + 100; // drop one particle every 100ms
      else // normal interval
        SEGENV.step = strip.now + max(100, SEGMENT.speed * 100); // map speed slider from 0.1s to 25.5s
      if (SEGENV.aux0 < PartSys->usedParticles) {
        PartSys->particleFlags[SEGENV.aux0].reversegrav = *direction; // let this particle fall or rise
        PartSys->particleFlags[SEGENV.aux0].fixed = false; // unpin
      }
      else { // overflow
        *direction = !(*direction); // flip direction
        SEGENV.aux1 = (SEGMENT.check2) * SEGMENT.vLength() + 100; // set restart countdown, make it short if auto start is unchecked
      }
      if (*direction == 0) // down, start dropping the highest number particle
        SEGENV.aux0--; // next particle
      else
        SEGENV.aux0++;
    }
  }
  else if (SEGMENT.check2) // auto start/reset
    SEGENV.aux1--; // countdown

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PS_HOURGLASS[] PROGMEM = "PS Hourglass@Interval,!,Color,Blur,Gravity,Colorflip,Start,Fast Reset;,!;!;1;pal=34,sx=5,ix=200,c1=140,c2=80,c3=4,o1=1,o2=1,o3=1";

/*
  Particle based Spray effect (like a volcano, possible replacement for popcorn)
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particle1Dspray(void) {
  ParticleSystem1D *PartSys = nullptr;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 1))
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setKillOutOfBounds(true);
    PartSys->setWallHardness(150);
    PartSys->setParticleSize(1);
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setBounce(SEGMENT.check2);
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  int32_t gravity = -((int32_t)SEGMENT.custom3 - 16);  // gravity setting, 0-15 is positive (down), 17 - 31 is negative (up)
  PartSys->setGravity(abs(gravity)); // use reversgrav setting to invert gravity (for proper 'floor' and out of bounce handling)

  PartSys->sources[0].source.hue = SEGMENT.aux0; // hw_random16();
  PartSys->sources[0].var = 20;
  PartSys->sources[0].minLife = 200;
  PartSys->sources[0].maxLife = 400;
  PartSys->sources[0].source.x = map(SEGMENT.custom1, 0 , 255, 0, PartSys->maxX); // spray position
  PartSys->sources[0].v = map(SEGMENT.speed, 0 , 255, -127 + PartSys->sources[0].var, 127 - PartSys->sources[0].var); // particle emit speed
  PartSys->sources[0].sourceFlags.reversegrav = gravity < 0 ? true : false;

  if (hw_random()  % (1 + ((255 - SEGMENT.intensity) >> 3)) == 0) {
    PartSys->sprayEmit(PartSys->sources[0]); // emit a particle
    SEGMENT.aux0++; // increment hue
  }

  //update color settings
  PartSys->setColorByAge(SEGMENT.check1); // overruled by 'color by position'
  PartSys->setColorByPosition(SEGMENT.check3);
  for (uint i = 0; i < PartSys->usedParticles; i++) {
    PartSys->particleFlags[i].reversegrav = PartSys->sources[0].sourceFlags.reversegrav; // update gravity direction
  }
  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PS_1DSPRAY[] PROGMEM = "PS Spray 1D@Speed(+/-),!,Position,Blur,Gravity(+/-),AgeColor,Bounce,Position Color;,!;!;1;sx=200,ix=220,c1=0,c2=0";

/*
  Particle based balance: particles move back and forth (1D pendent to 2D particle box)
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleBalance(void) {
  ParticleSystem1D *PartSys = nullptr;
  uint32_t i;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 1, 128)) // init, no additional data needed, use half of max particles
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setParticleSize(1);
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setMotionBlur(SEGMENT.custom2); // enable motion blur
  PartSys->setBounce(!SEGMENT.check2);
  PartSys->setWrap(SEGMENT.check2);
  uint8_t hardness = SEGMENT.custom1 > 0 ? map(SEGMENT.custom1, 0, 255, 50, 250) : 200; // set hardness,  make the walls hard if collisions are disabled
  PartSys->enableParticleCollisions(SEGMENT.custom1, hardness); // enable collisions if custom1 > 0
  PartSys->setWallHardness(200);
  PartSys->setUsedParticles(map(SEGMENT.intensity, 0, 255, 10, 255));
  if (PartSys->usedParticles > SEGENV.aux1) { // more particles, reinitialize
    for (i = 0; i < PartSys->usedParticles; i++) {
      PartSys->particles[i].x = i * PS_P_RADIUS_1D;
      PartSys->particles[i].ttl = 300;
      PartSys->particleFlags[i].perpetual = true;
      PartSys->particleFlags[i].collide = true;
    }
  }
  SEGENV.aux1 = PartSys->usedParticles;

  // re-order particles in case collisions flipped particles
  for (i = 0; i < PartSys->usedParticles - 1; i++) {
    if (PartSys->particles[i].x > PartSys->particles[i+1].x) {
      if (SEGMENT.check2) { // check for wrap around
        if (PartSys->particles[i].x - PartSys->particles[i+1].x > 3 * PS_P_RADIUS_1D)
          continue;
      }
      std::swap(PartSys->particles[i].x, PartSys->particles[i+1].x);
    }
  }

  if (SEGMENT.call % (((255 - SEGMENT.speed) >> 6) + 1) == 0) { // how often the force is applied depends on speed setting
    int32_t xgravity;
    int32_t increment = (SEGMENT.speed >> 6) + 1;
    SEGENV.aux0 += increment;
    if (SEGMENT.check3) // random, use perlin noise
      xgravity = ((int16_t)perlin8(SEGENV.aux0) - 128);
    else // sinusoidal
      xgravity = (int16_t)cos8_t(SEGENV.aux0) - 128;//((int32_t)(SEGMENT.custom3 << 2) * cos8(SEGENV.aux0)
    // scale the force
    xgravity = (xgravity * ((SEGMENT.custom3+1) << 2)) / 128; // xgravity: -127 to +127
    PartSys->applyForce(xgravity);
  }

  uint32_t randomindex = hw_random16(PartSys->usedParticles);
  PartSys->particles[randomindex].vx = ((int32_t)PartSys->particles[randomindex].vx * 200) / 255;  // apply friction to random particle to reduce clumping

  //if (SEGMENT.check2 && (SEGMENT.call & 0x07) == 0) // no walls, apply friction to smooth things out
  if ((SEGMENT.call & 0x0F) == 0 && SEGMENT.custom3 > 4) // apply friction every 16th frame to smooth things out (except for low tilt)
    PartSys->applyFriction(1); // apply friction to all particles

  //update colors
  PartSys->setColorByPosition(SEGMENT.check1);
  if (!SEGMENT.check1) {
    for (i = 0; i < PartSys->usedParticles; i++) {
        PartSys->particles[i].hue = (1024 * i) / PartSys->usedParticles; // color by particle index
    }
  }
  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PS_BALANCE[] PROGMEM = "PS 1D Balance@!,!,Hardness,Blur,Tilt,Position Color,Wrap,Random;,!;!;1;pal=18,c2=0,c3=4,o1=1";

/*
Particle based Chase effect
Uses palette for particle color
by DedeHai (Damian Schneider)
*/

/*
  Particle Fireworks Starburst replacement (smoother rendering, more settings)
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleStarburst(void) {
  ParticleSystem1D *PartSys = nullptr;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 1, 200, 0, true)) // init
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setKillOutOfBounds(true);
    PartSys->enableParticleCollisions(true, 200);
    PartSys->sources[0].source.ttl = 1; // set initial standby time
    PartSys->sources[0].sat = 0; // emitted particles start out white
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setMotionBlur(SEGMENT.custom2); // anable motion blur
  PartSys->setGravity(SEGMENT.check1 * 8); // enable gravity

  if (PartSys->sources[0].source.ttl-- == 0) { // stanby time elapsed TODO: make it a timer?
    uint32_t explosionsize = 4 + hw_random16(SEGMENT.intensity >> 2);
    PartSys->sources[0].source.hue = hw_random16();
    PartSys->sources[0].var = 10 + (explosionsize << 1);
    PartSys->sources[0].minLife = 150;
    PartSys->sources[0].maxLife = 300;
    PartSys->sources[0].source.x = hw_random(PartSys->maxX); //random explosion position
    PartSys->sources[0].source.ttl = 10 + hw_random16(255 - SEGMENT.speed);
    PartSys->sources[0].size = SEGMENT.custom1; // Fragment size
    PartSys->sources[0].sourceFlags.collide = SEGMENT.check3;
    for (uint32_t e = 0; e < explosionsize; e++) { // emit particles
      if (SEGMENT.check2)
        PartSys->sources[0].source.hue = hw_random16(); //random color for each particle
      PartSys->sprayEmit(PartSys->sources[0]); //emit a particle
    }
  }
  //shrink all particles
  for (uint32_t i = 0; i < PartSys->usedParticles; i++) {
    if (PartSys->advPartProps[i].size)
      PartSys->advPartProps[i].size --;
    if (PartSys->advPartProps[i].sat < 250)
      PartSys->advPartProps[i].sat += 2 + (SEGMENT.custom3 >> 3);
  }

  if (SEGMENT.call % 5 == 0) {
    PartSys->applyFriction(1); //slow down particles
  }

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PS_STARBURST[] PROGMEM = "PS Starburst@Chance,Fragments,Size,Blur,Cooling,Gravity,Colorful,Push;,!;!;1;pal=52,sx=150,ix=150,c1=120,c2=0,c3=21";

/*
  Particle based 1D GEQ effect, each frequency bin gets an emitter, distributed over the strip
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particle1DGEQ(void) {

  if (!strip.isMatrix || !SEGMENT.is2D()) FX_FALLBACK_STATIC;
  const uint16_t cols = SEG_W, rows = SEG_H;
  if (cols < 2 || rows < 2) return;
  struct VUData { uint8_t volS; uint8_t ref; uint8_t tick; };
  if (!SEGENV.allocateData(sizeof(VUData))) FX_FALLBACK_STATIC;
  VUData *d = (VUData*)SEGENV.data;
  if (SEGMENT.call == 0) { d->volS = 0; d->ref = 0; d->tick = 0; }

  // 输入：audioLoudness 是 App 侧 AGC 之前的原始响度（0~255），其绝对值与手机音量成正比。
  // 为做到"与音量无关"，不使用绝对映射，而是以当前素材自身的峰值为参考做相对映射：
  // 换歌、调手机音量只改变输入绝对值，不改变"最响到顶、安静下落"的观感。
  uint8_t loud = 0;
  if (um_data_t *um_data = getAudioData()){
    if (um_data->u_size > 8 && um_data->u_data[8]) loud = *(uint8_t*)um_data->u_data[8];
  }

  // 自适应参考：首个有效帧直接对齐当前电平（避免起播长时间偏暗），
  // 之后上行每帧追 1/4 差值（约 0.25s 跟上新最响值），
  // 下行约 1 单位/秒（约 42 帧降 1）：足够慢，让参考记住整首歌的峰值，
  // 否则持续 3~4 秒的稍低电平就会把参考拉下来、整柱回升到满。
  if (d->ref == 0) {
    if (loud > 8) d->ref = loud;
  } else if (loud > d->ref) {
    d->ref = (uint8_t)(d->ref + (loud - d->ref + 3) / 4);
  } else if (++d->tick >= 42) {         // 约 1 单位/秒（42fps）
    d->tick = 0;
    if (d->ref > 16) d->ref--;
  }
  const uint8_t ref = d->ref;
  const bool    silent = (loud <= 8 || ref <= 16);

  // 实测真实音乐（手机直通）响度集中在参考峰值的 88%~100%（约 26 单位 / 1.8dB）：
  // 以当前素材峰值 ref 的 88% 作为熄灭线，安静段压到接近熄灭，只有最响段才到顶；
  // gamma 1.3 让中段层次更明显。
  uint8_t target = 0;
  if (!silent) {
    const float floorL = (float)ref * 0.88f;
    float lvl = ((float)loud - floorL) / ((float)ref - floorL);
    if (lvl > 1.0f) lvl = 1.0f;
    if (lvl > 0.0f) target = (uint8_t)(powf(lvl, 1.3f) * 255.0f + 0.5f);
  }
  int16_t dv = (int16_t)target - d->volS;
  // 上升快、回落也快（1/4 帧差）：避免显示长期贴着近期峰值，声量一降就跟着落；
  // 上升项 +7 保证 dv=1 时也至少升 1 级，否则目标 255 会永远停在 254（顶行不亮）
  int16_t step = (dv > 0) ? (int16_t)((dv * 5 + 7) / 8) : (int16_t)(dv / 4);
  int16_t nv = (int16_t)d->volS + step;
  d->volS = (uint8_t)(nv < 0 ? 0 : nv);
  SEGMENT.fill(BLACK);
  uint8_t fillH = d->volS; // 0..255 posY
  if (fillH < 4) return;   // 安静时全部熄灭
  // 颜色沿高度从下往上取自调色板：palette=0 时取段主色（单色），
  // 多色调色板则按色标顺序自下而上排列，色标之间由调色板插值自然混色
  for (uint16_t y=0;y<rows;y++){
    uint8_t posY = (uint8_t)(((uint32_t)(rows-1-y)*255)/(rows-1)); // 0=底 255=顶
    if (posY > fillH) continue;
    CRGB c(SEGMENT.color_from_palette(posY, false, false, 0));
    for (uint16_t x=0;x<cols;x++) SEGMENT.setPixelColorXY(x,y,c);
  }
}
static const char _data_FX_MODE_PS_1D_GEQ[] PROGMEM = "PS GEQ 1D@;!;!;;";

/*
  Particle based Fire effect
  Uses palette for particle color
  by DedeHai (Damian Schneider)
*/
void mode_particleFire1D(void) {
  ParticleSystem1D *PartSys = nullptr;

  if (SEGMENT.call == 0) { // initialization
    if (!initParticleSystem1D(PartSys, 5)) // init
      FX_FALLBACK_STATIC; // allocation failed or is single pixel
    PartSys->setKillOutOfBounds(true);
    PartSys->setParticleSize(1);
  }
  else
    PartSys = reinterpret_cast<ParticleSystem1D *>(SEGENV.data); // if not first call, just set the pointer to the PS
  if (PartSys == nullptr)
    FX_FALLBACK_STATIC; // something went wrong, no data!

  // Particle System settings
  PartSys->updateSystem(); // update system properties (dimensions and data pointers)
  PartSys->setMotionBlur(128 + (SEGMENT.custom2 >> 1)); // enable motion blur
  PartSys->setColorByAge(true);
  uint32_t emitparticles = 1;
  uint32_t j = hw_random16();
  for (uint i = 0; i < 3; i++) { // 3 base flames
    if (PartSys->sources[i].source.ttl > 50)
      PartSys->sources[i].source.ttl -= 10; // TODO: in 2D making the source fade out slow results in much smoother flames, need to check if it can be done the same
    else
      PartSys->sources[i].source.ttl = 100 + hw_random16(200);
  }
  for (uint i = 0; i < PartSys->numSources; i++) {
    j = (j + 1) % PartSys->numSources;
    PartSys->sources[j].source.x = 0;
    PartSys->sources[j].var = 2 + (SEGMENT.speed >> 4);
    // base flames
    if (j > 2) {
      PartSys->sources[j].minLife = 150 + SEGMENT.intensity + (j << 2); // TODO: in 2D, min life is maxlife/2 and that looks very nice
      PartSys->sources[j].maxLife = 200 + SEGMENT.intensity + (j << 3);
      PartSys->sources[j].v = (SEGMENT.speed >> (2 + (j << 1)));
      if (emitparticles) {
        emitparticles--;
        PartSys->sprayEmit(PartSys->sources[j]); // emit a particle
      }
    }
    else {
      PartSys->sources[j].minLife = PartSys->sources[j].source.ttl + SEGMENT.intensity;
      PartSys->sources[j].maxLife = PartSys->sources[j].minLife + 50;
      PartSys->sources[j].v = SEGMENT.speed >> 2;
      if (SEGENV.call & 0x01) // every second frame
        PartSys->sprayEmit(PartSys->sources[j]); // emit a particle
    }
  }

  for (uint i = 0; i < PartSys->usedParticles; i++) {
    PartSys->particles[i].x += PartSys->particles[i].ttl >> 7; // 'hot' particles are faster, apply some extra velocity
    if (PartSys->particles[i].ttl > 3 + ((255 - SEGMENT.custom1) >> 1))
      PartSys->particles[i].ttl -= map(SEGMENT.custom1, 0, 255, 1, 3); // age faster
  }

  PartSys->update(); // update and render
}
static const char _data_FX_MODE_PS_FIRE1D[] PROGMEM = "PS Fire 1D@!,!,Cooling,Blur;,!;!;1;pal=35,sx=100,ix=50,c1=80,c2=100,c3=28,o1=1,o2=1";

/*
  Particle based AR effect, swoop particles along the strip with selected frequency loudness
  by DedeHai (Damian Schneider)
*/


/*
  Particle based AR effect, creates exploding particles on beats
  by DedeHai (Damian Schneider)
*/

/*
Particles bound by springs
by DedeHai (Damian Schneider)
*/

#endif // WLED_DISABLE_PARTICLESYSTEM1D

/*
 * Slow Transition effect
 * Displays the currently selected palette/color with a very slow transition
 * speed slider controls the number of minutes for the transition (0 = 10s)
 * by DedeHai
 */
typedef struct SlowTransitionData {
  CRGBPalette16 startPalette;        // initial palette
  CRGBPalette16 currentPalette;      // blended palette for current frame, need permanent storage so we can start from this if target changes mid transition
  CRGBPalette16 endPalette;          // target palette
  uint8_t startWhite;
  uint8_t currentWhite;
  uint8_t endWhite;
  uint8_t startCCT;
  uint8_t currentCCT;
  uint8_t endCCT;
} slow_transition_data;

void mode_slow_transition(void) {
  // aliases
  uint32_t* startTime = &SEGMENT.step;  // use step to store start time of transition
  uint16_t* stepsDone = &SEGMENT.aux0;
  uint16_t* startSpeed = &SEGMENT.aux1; // speed setting at the start of the transition, used to detect changes

  size_t dataSize = sizeof(slow_transition_data);
  if (!SEGMENT.allocateData(dataSize)) FX_FALLBACK_STATIC;
  slow_transition_data* data = reinterpret_cast<slow_transition_data*>(SEGMENT.data);
  // Note: compare currentCCT (not endCCT). SEGMENT.cct is set to currentCCT at the end of each call, if they differ, it was changed externally
  bool changed = (data->endPalette != SEGPALETTE || *startSpeed != SEGMENT.speed || data->endWhite != W(SEGCOLOR(0)) || data->currentCCT != SEGMENT.cct); // detect changes in target color or speed setting

  // (re) init
  if (changed || SEGMENT.call == 0) {
    if (SEGMENT.call == 0) {
      data->startPalette = SEGPALETTE;
      data->currentPalette = SEGPALETTE;
      data->endPalette = SEGPALETTE;
      data->startWhite = data->currentWhite = data->endWhite = W(SEGCOLOR(0));
      data->startCCT = data->currentCCT = data->endCCT = SEGMENT.cct;
      *stepsDone = 0xFFFF; // set to max, fading will start once a change is detected
    }
    else {
      data->startPalette = data->currentPalette;
      data->endPalette = SEGPALETTE;
      data->startWhite = data->currentWhite;
      data->endWhite = W(SEGCOLOR(0));
      data->startCCT = data->currentCCT;
      data->endCCT = SEGMENT.cct;
      *stepsDone = 0; // reset counter
    }
    *startSpeed = SEGMENT.speed;
    *startTime = millis(); // set start time note: intentionally not using strip.now as this is based on real time
  }

  uint32_t totalSteps = SEGMENT.check2 ? 16 * 255 : 255;
  uint32_t duration = (SEGMENT.speed == 0) ? 10000 : (uint32_t)SEGMENT.speed * 60000; // 10s if zero (good for testing), otherwise map 1-255 to 1-255 minutes
  uint32_t elapsed = millis() - *startTime; // note: will overflow after ~50 days if just left alone (edge case unhandled)
  uint32_t expectedSteps = (uint64_t)elapsed * totalSteps / duration;
  expectedSteps = min(expectedSteps, totalSteps); // limit to total steps

  if (*stepsDone > expectedSteps)
    *stepsDone = expectedSteps;// in case sweep was disabled mid transition

  if (*stepsDone < expectedSteps) {
    *stepsDone = expectedSteps; // jump to expected steps to make sure timing is correct (need up to 4080 frames, at 20fps that is ~200 seconds)
    uint8_t blendAmount;
    if (SEGMENT.check2) {
      // sweep: one palette entry at a time
      uint8_t i = *stepsDone % 16;
      blendAmount  = *stepsDone / 16;
      data->currentPalette[i] = CRGB(color_blend(CRGBW(data->startPalette[i]), CRGBW(data->endPalette[i]), blendAmount));
    } else {
      // full palette at once
      blendAmount = (uint8_t)*stepsDone;
      for (uint8_t i = 0; i < 16; i++) {
        data->currentPalette[i] = CRGB(color_blend(CRGBW(data->startPalette[i]), CRGBW(data->endPalette[i]), blendAmount));
      }
    }
    data->currentWhite = (data->startWhite * (255 - blendAmount) + data->endWhite * blendAmount) / 255;
    data->currentCCT = (data->startCCT * (255 - blendAmount) + data->endCCT * blendAmount) / 255;
    if (*stepsDone >= totalSteps) {
      // transition complete, apply end palette
      data->currentPalette = data->endPalette; // set to end palette (sweep may not have set all entries)
      data->currentWhite = data->endWhite;
      data->currentCCT = data->endCCT;
    }
  }
  // display current palette (plus white) over segment
  for (unsigned i = 0; i < SEGLEN; i++) {
    uint8_t paletteIndex = (i * 255) / SEGLEN;
    CRGBW palcol = ColorFromPalette(data->currentPalette, paletteIndex, 255, LINEARBLEND_NOWRAP);
    palcol.w = data->currentWhite; // TODO: currently "sweep mode" does not support white sweep
    SEGMENT.setPixelColor(i, palcol.color32);
  }
  SEGMENT.cct = data->currentCCT;
}
static const char _data_FX_MODE_SLOW_TRANSITION[] PROGMEM = "Slow Transition@Time (min),,,,,,Sweep;!;!;1;pal=2,sx=0,ix=0";

//////////////////////////////////////////////////////////////////////////////////////////
// mode data
static const char _data_RESERVED[] PROGMEM = "RSVD";

// add (or replace reserved) effect mode and data into vector
// use id==255 to find unallocated gaps (with "Reserved" data string)
// if vector size() is smaller than id (single) data is appended at the end (regardless of id)
// return the actual id used for the effect or 255 if the add failed.
uint8_t WS2812FX::addEffect(uint8_t id, mode_ptr mode_fn, const char *mode_name) {
  if (id == 255) { // find empty slot
    for (size_t i=1; i<_mode.size(); i++) if (_modeData[i] == _data_RESERVED) { id = i; break; }
  }
  if (id < _mode.size()) {
    if (_modeData[id] != _data_RESERVED) return 255; // do not overwrite an already added effect
    _mode[id]     = mode_fn;
    _modeData[id] = mode_name;
    return id;
  } else if (_mode.size() < 255) { // 255 is reserved for indicating the effect wasn't added
    _mode.push_back(mode_fn);
    _modeData.push_back(mode_name);
    if (_modeCount < _mode.size()) _modeCount++;
    return _mode.size() - 1;
  } else {
    DEBUG_PRINT(F("WARNING: effect list full, could not add effect: "));
    DEBUG_PRINTLN(FPSTR(mode_name));
    return 255; // The vector is full so return 255
  }
}

void WS2812FX::setupEffectData() {
  // Solid must be first! (assuming vector is empty upon call to setup)
  _mode.push_back(&mode_static);
  _modeData.push_back(_data_FX_MODE_STATIC);
  // fill reserved word in case there will be any gaps in the array
  for (size_t i=1; i<_modeCount; i++) {
    _mode.push_back(&mode_static);
    _modeData.push_back(_data_RESERVED);
  }
  // now replace all pre-allocated effects
  // NOTE: effects removed for the C01 product have been compacted out of the FX_MODE_* list. Add new effects only at the end.
  // --- 1D non-audio effects ---
  addEffect(FX_MODE_BLINK, &mode_blink, _data_FX_MODE_BLINK);
  addEffect(FX_MODE_BREATH, &mode_breath, _data_FX_MODE_BREATH);
  addEffect(FX_MODE_RAINBOW, &mode_rainbow, _data_FX_MODE_RAINBOW);
  addEffect(FX_MODE_RAINBOW_CYCLE, &mode_rainbow_cycle, _data_FX_MODE_RAINBOW_CYCLE);
  // pruned 2026-12-17: FX_MODE_THEATER_CHASE unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_RUNNING_LIGHTS, &mode_running_lights, _data_FX_MODE_RUNNING_LIGHTS);
  addEffect(FX_MODE_DISSOLVE, &mode_dissolve, _data_FX_MODE_DISSOLVE);
  // pruned 2026-12-17: FX_MODE_MULTI_STROBE unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_CHASE_COLOR, &mode_chase_color, _data_FX_MODE_CHASE_COLOR);
  // pruned 2026-12-17: FX_MODE_CHASE_FLASH_RANDOM unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_COLORFUL, &mode_colorful, _data_FX_MODE_COLORFUL);
  addEffect(FX_MODE_COLORCLOUDS, &mode_ColorClouds, _data_FX_MODE_COLORCLOUDS);
  addEffect(FX_MODE_COLORWAVES, &mode_colorwaves, _data_FX_MODE_COLORWAVES);
  addEffect(FX_MODE_FIREWORKS, &mode_fireworks, _data_FX_MODE_FIREWORKS);
  addEffect(FX_MODE_GRADIENT, &mode_gradient, _data_FX_MODE_GRADIENT);
  addEffect(FX_MODE_FAIRY, &mode_fairy, _data_FX_MODE_FAIRY);
  #ifdef WLED_ENABLE_GIF
  addEffect(FX_MODE_IMAGE, &mode_image, _data_FX_MODE_IMAGE);
  #endif
  addEffect(FX_MODE_JUGGLE, &mode_juggle, _data_FX_MODE_JUGGLE);
  // pruned 2026-12-17: FX_MODE_NOISE16_4 unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_COLORTWINKLE unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_METEOR, &mode_meteor, _data_FX_MODE_METEOR);
  //addEffect(FX_MODE_METEOR_SMOOTH, &mode_meteor_smooth, _data_FX_MODE_METEOR_SMOOTH); // merged with mode_meteor 
  addEffect(FX_MODE_RAILWAY, &mode_railway, _data_FX_MODE_RAILWAY);
  addEffect(FX_MODE_RIPPLE, &mode_ripple, _data_FX_MODE_RIPPLE);
  addEffect(FX_MODE_GLITTER, &mode_glitter, _data_FX_MODE_GLITTER);
  #ifdef WLED_PS_DONT_REPLACE_1D_FX
  addEffect(FX_MODE_ROLLINGBALLS, &mode_rolling_balls, _data_FX_MODE_ROLLINGBALLS);
  // pruned 2026-12-17: FX_MODE_STARBURST unregistered, ID slot reserved (static fallback)
  #endif
  // pruned 2026-12-17: FX_MODE_SUNRISE unregistered, ID slot reserved (static fallback)

  // --- 1D audio effects ---
  addEffect(FX_MODE_PIXELWAVE, &mode_pixelwave, _data_FX_MODE_PIXELWAVE);
  // pruned 2026-12-17: FX_MODE_JUGGLES unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_MATRIPIX unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_GRAVIMETER unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_PLASMOID, &mode_plasmoid, _data_FX_MODE_PLASMOID);
  addEffect(FX_MODE_PUDDLES, &mode_puddles, _data_FX_MODE_PUDDLES);
  addEffect(FX_MODE_WATERFALL, &mode_waterfall, _data_FX_MODE_WATERFALL);
  addEffect(FX_MODE_FREQPIXELS, &mode_freqpixels, _data_FX_MODE_FREQPIXELS);
  addEffect(FX_MODE_NOISEFIRE, &mode_noisefire, _data_FX_MODE_NOISEFIRE);
  // pruned 2026-12-17: FX_MODE_NOISEMOVE unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_GRAVCENTER, &mode_gravcenter, _data_FX_MODE_GRAVCENTER);
  addEffect(FX_MODE_BLURZ, &mode_blurz, _data_FX_MODE_BLURZ);
  addEffect(FX_MODE_FLOWSTRIPE, &mode_FlowStripe, _data_FX_MODE_FLOWSTRIPE);
  addEffect(FX_MODE_ROCKTAVES, &mode_rocktaves, _data_FX_MODE_ROCKTAVES);

  // --- 2D  effects ---
#ifndef WLED_DISABLE_2D
  addEffect(FX_MODE_2DCRAZYBEES, &mode_2Dcrazybees, _data_FX_MODE_2DCRAZYBEES);

  #ifdef WLED_PS_DONT_REPLACE_2D_FX
  addEffect(FX_MODE_2DGHOSTRIDER, &mode_2Dghostrider, _data_FX_MODE_2DGHOSTRIDER);
  // pruned 2026-12-17: FX_MODE_2DBLOBS unregistered, ID slot reserved (static fallback)
  #endif

  addEffect(FX_MODE_2DSCROLLTEXT, &mode_2Dscrollingtext, _data_FX_MODE_2DSCROLLTEXT);
  addEffect(FX_MODE_2DDISTORTIONWAVES, &mode_2Ddistortionwaves, _data_FX_MODE_2DDISTORTIONWAVES);

  addEffect(FX_MODE_LUMI_AURORA, &mode_lumi_aurora, _data_FX_MODE_LUMI_AURORA);
  // 光屿 Lumi 系列（M2，新增 10 个，只追加不移动 0..188）
  addEffect(FX_MODE_LUMI_FOREST,   &mode_lumi_forest,   _data_FX_MODE_LUMI_FOREST);
  addEffect(FX_MODE_LUMI_CAUSTICS, &mode_lumi_caustics, _data_FX_MODE_LUMI_CAUSTICS);
  addEffect(FX_MODE_STAGELIGHT, &mode_stagelight, _data_FX_MODE_STAGELIGHT);
  addEffect(FX_MODE_TRIBREATH, &mode_tribreath, _data_FX_MODE_TRIBREATH);
  addEffect(FX_MODE_AUDIOSPIRAL, &mode_audiospiral, _data_FX_MODE_AUDIOSPIRAL);
  addEffect(FX_MODE_SONICPULSE, &mode_sonicpulse, _data_FX_MODE_SONICPULSE);
  addEffect(FX_MODE_BASSLAVA, &mode_basslava, _data_FX_MODE_BASSLAVA);
  addEffect(FX_MODE_SPECTRUMLAMP, &mode_spectrumlamp, _data_FX_MODE_SPECTRUMLAMP); // audio
  addEffect(FX_MODE_AUDIOSOLUTION, &mode_audiosolution, _data_FX_MODE_AUDIOSOLUTION); // audio
  // 通用圆柱专有灯效套件（10 款，全百分比坐标自适应，兼容 G01/C01 等任意圆柱矩阵，ID 85..94）
  addEffect(FX_MODE_CYL_NEON_VORTEX,   &mode_cyl_neon_vortex,   _data_FX_MODE_CYL_NEON_VORTEX);
  addEffect(FX_MODE_CYL_LAVA_LAMP,     &mode_cyl_lava_lamp,     _data_FX_MODE_CYL_LAVA_LAMP);
  addEffect(FX_MODE_CYL_CYBER_RINGS,   &mode_cyl_cyber_rings,   _data_FX_MODE_CYL_CYBER_RINGS); // audio
  addEffect(FX_MODE_CYL_SUNRISE_HALO,  &mode_cyl_sunrise_halo,  _data_FX_MODE_CYL_SUNRISE_HALO);
  addEffect(FX_MODE_CYL_OCEAN_WAVE,    &mode_cyl_ocean_wave,    _data_FX_MODE_CYL_OCEAN_WAVE);
  addEffect(FX_MODE_CYL_DOUBLE_HELIX,  &mode_cyl_double_helix,  _data_FX_MODE_CYL_DOUBLE_HELIX);
  addEffect(FX_MODE_CYL_HOURGLASS,     &mode_cyl_hourglass,     _data_FX_MODE_CYL_HOURGLASS);
  addEffect(FX_MODE_CYL_LIGHTHOUSE,    &mode_cyl_lighthouse,    _data_FX_MODE_CYL_LIGHTHOUSE);
  addEffect(FX_MODE_CYL_NEON_RAIN,     &mode_cyl_neon_rain,     _data_FX_MODE_CYL_NEON_RAIN);
  addEffect(FX_MODE_CYL_SONIC_TORNADO, &mode_cyl_sonic_tornado, _data_FX_MODE_CYL_SONIC_TORNADO); // audio
  addEffect(FX_MODE_CYL_BOBA_PARADE,     &mode_cyl_boba_parade,     _data_FX_MODE_CYL_BOBA_PARADE);
  addEffect(FX_MODE_CYL_CLOUD_PET,       &mode_cyl_cloud_pet,       _data_FX_MODE_CYL_CLOUD_PET);
  addEffect(FX_MODE_CYL_QUANTUM_LATTICE, &mode_cyl_quantum_lattice, _data_FX_MODE_CYL_QUANTUM_LATTICE);
  addEffect(FX_MODE_CYL_NEURAL_PULSE,    &mode_cyl_neural_pulse,    _data_FX_MODE_CYL_NEURAL_PULSE);
  addEffect(FX_MODE_CYL_PRISM_GLASS,     &mode_cyl_prism_glass,     _data_FX_MODE_CYL_PRISM_GLASS);
  addEffect(FX_MODE_CYL_JELLY_BOUNCE,    &mode_cyl_jelly_bounce,    _data_FX_MODE_CYL_JELLY_BOUNCE); // audio
  addEffect(FX_MODE_CYL_CAT_EQ,          &mode_cyl_cat_eq,          _data_FX_MODE_CYL_CAT_EQ); // audio
  addEffect(FX_MODE_CYL_WARP_DRIVE,      &mode_cyl_warp_drive,      _data_FX_MODE_CYL_WARP_DRIVE); // audio
  addEffect(FX_MODE_CYL_HOLO_HUD,        &mode_cyl_holo_hud,        _data_FX_MODE_CYL_HOLO_HUD); // audio
  addEffect(FX_MODE_CYL_CYBER_EQUATOR,   &mode_cyl_cyber_equator,   _data_FX_MODE_CYL_CYBER_EQUATOR); // audio
  addEffect(FX_MODE_CYL_TURING_CORAL,    &mode_cyl_turing_coral,    _data_FX_MODE_CYL_TURING_CORAL);
  addEffect(FX_MODE_CYL_FLUID_SMOKE,     &mode_cyl_fluid_smoke,     _data_FX_MODE_CYL_FLUID_SMOKE);
  addEffect(FX_MODE_CYL_3D_MOBIUS,       &mode_cyl_3d_mobius,       _data_FX_MODE_CYL_3D_MOBIUS);
  addEffect(FX_MODE_CYL_WAVE_PDE,        &mode_cyl_wave_pde,        _data_FX_MODE_CYL_WAVE_PDE); // audio
  addEffect(FX_MODE_CYL_FERROFLUID,      &mode_cyl_ferrofluid,      _data_FX_MODE_CYL_FERROFLUID); // audio
  addEffect(FX_MODE_CYL_GRAVITY_WELL,    &mode_cyl_gravity_well,    _data_FX_MODE_CYL_GRAVITY_WELL); // audio
  addEffect(FX_MODE_CYL_FIREFLY_SYNC, &mode_cyl_firefly_sync, _data_FX_MODE_CYL_FIREFLY_SYNC);
  addEffect(FX_MODE_CYL_PETAL_SNOW, &mode_cyl_petal_snow, _data_FX_MODE_CYL_PETAL_SNOW);
  addEffect(FX_MODE_CYL_JELLYFISH, &mode_cyl_jellyfish, _data_FX_MODE_CYL_JELLYFISH);
  addEffect(FX_MODE_CYL_HOARFROST, &mode_cyl_hoarfrost, _data_FX_MODE_CYL_HOARFROST);
  addEffect(FX_MODE_CYL_OPAL_SUNBEAM, &mode_cyl_opal_sunbeam, _data_FX_MODE_CYL_OPAL_SUNBEAM);
  addEffect(FX_MODE_CYL_CHAMPAGNE, &mode_cyl_champagne, _data_FX_MODE_CYL_CHAMPAGNE);
  addEffect(FX_MODE_CYL_PAINT_POUR, &mode_cyl_paint_pour, _data_FX_MODE_CYL_PAINT_POUR);
  addEffect(FX_MODE_CYL_TETRIS_360, &mode_cyl_tetris_360, _data_FX_MODE_CYL_TETRIS_360);
  addEffect(FX_MODE_CYL_STORM_LIGHTNING, &mode_cyl_storm_lightning, _data_FX_MODE_CYL_STORM_LIGHTNING); // audio
  addEffect(FX_MODE_CYL_DANDELION, &mode_cyl_dandelion, _data_FX_MODE_CYL_DANDELION); // audio
  addEffect(FX_MODE_CYL_SOUND_PAINT, &mode_cyl_sound_paint, _data_FX_MODE_CYL_SOUND_PAINT); // audio
  addEffect(FX_MODE_CYL_WALL_WASH, &mode_cyl_wall_wash, _data_FX_MODE_CYL_WALL_WASH);
  addEffect(FX_MODE_2DNOISE, &mode_2Dnoise, _data_FX_MODE_2DNOISE);

  //non audio
  // pruned 2026-12-17: FX_MODE_2DDNA unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_2DMATRIX, &mode_2Dmatrix, _data_FX_MODE_2DMATRIX);
  addEffect(FX_MODE_2DMETABALLS, &mode_2Dmetaballs, _data_FX_MODE_2DMETABALLS);
  addEffect(FX_MODE_2DFUNKYPLANK, &mode_2DFunkyPlank, _data_FX_MODE_2DFUNKYPLANK); // audio
  addEffect(FX_MODE_2DPULSER, &mode_2DPulser, _data_FX_MODE_2DPULSER);
  addEffect(FX_MODE_2DDRIFT, &mode_2DDrift, _data_FX_MODE_2DDRIFT);
  addEffect(FX_MODE_2DWAVERLY, &mode_2DWaverly, _data_FX_MODE_2DWAVERLY); // audio
  addEffect(FX_MODE_2DSUNRADIATION, &mode_2DSunradiation, _data_FX_MODE_2DSUNRADIATION);
  addEffect(FX_MODE_2DCOLOREDBURSTS, &mode_2DColoredBursts, _data_FX_MODE_2DCOLOREDBURSTS);
  addEffect(FX_MODE_2DJULIA, &mode_2DJulia, _data_FX_MODE_2DJULIA);
  // pruned 2026-12-17: FX_MODE_2DGAMEOFLIFE unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_2DTARTAN unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_2DPOLARLIGHTS unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_2DSWIRL, &mode_2DSwirl, _data_FX_MODE_2DSWIRL); // audio
  // pruned 2026-12-17: FX_MODE_2DLISSAJOUS unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_2DFRIZZLES, &mode_2DFrizzles, _data_FX_MODE_2DFRIZZLES);
  // pruned 2026-12-17: FX_MODE_2DHIPHOTIC unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_2DSINDOTS unregistered, ID slot reserved (static fallback)
  addEffect(FX_MODE_2DDNASPIRAL, &mode_2DDNASpiral, _data_FX_MODE_2DDNASPIRAL);
  addEffect(FX_MODE_2DBLACKHOLE, &mode_2DBlackHole, _data_FX_MODE_2DBLACKHOLE);
  addEffect(FX_MODE_2DSOAP, &mode_2Dsoap, _data_FX_MODE_2DSOAP);
  addEffect(FX_MODE_2DOCTOPUS, &mode_2Doctopus, _data_FX_MODE_2DOCTOPUS);
  addEffect(FX_MODE_2DWAVINGCELL, &mode_2Dwavingcell, _data_FX_MODE_2DWAVINGCELL);

#ifndef WLED_DISABLE_PARTICLESYSTEM2D
  // pruned 2026-12-17: FX_MODE_PARTICLEPERLIN unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_PARTICLEBOX unregistered, ID slot reserved (static fallback)
  // pruned 2026-12-17: FX_MODE_PARTICLEATTRACTOR unregistered, ID slot reserved (static fallback)
#endif // WLED_DISABLE_PARTICLESYSTEM2D
#endif // WLED_DISABLE_2D

#ifndef WLED_DISABLE_PARTICLESYSTEM1D
// pruned 2026-12-17: FX_MODE_PS1DGEQ unregistered, ID slot reserved (static fallback)
#endif // WLED_DISABLE_PARTICLESYSTEM1D

}
