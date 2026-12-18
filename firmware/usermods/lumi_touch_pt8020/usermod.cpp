#include "wled.h"
#include "lumi_log.h"

#if defined(LUMI_TOUCH_PT8020) && defined(ARDUINO_ARCH_ESP32)

#include <Wire.h>

// LumiIsle G01 touch board V2: PT8020BS16 capacitive touch controller.
// Everything is hard-coded for the product: I2C SDA=GPIO0, SCL=GPIO1,
// address 0x70, five keys (center power, north brightness+, east next
// effect, south brightness-, west previous effect). No user settings.

void lumiRequestProvisioning(const char* reason);

namespace {

constexpr uint8_t  TOUCH_ADDR        = 0x70;
constexpr int      TOUCH_SDA_PIN     = 0;
constexpr int      TOUCH_SCL_PIN     = 1;
constexpr uint32_t TOUCH_I2C_HZ      = 100000;  // chip maximum
constexpr uint8_t  REG_CTRL1         = 0x01;
constexpr uint8_t  REG_THEN1         = 0x03;
constexpr uint8_t  REG_THEN2         = 0x04;
constexpr uint8_t  REG_ATRH          = 0x1B;
constexpr uint8_t  REG_ATRL          = 0x1C;
constexpr uint8_t  REG_KEYL          = 0x22;
// CTRL1=0xC5 selects adaptive threshold mode: sensitivity is set by
// ATRH/ATRL (16-bit), not THS0-THS4. Chip default is 150, lower is
// more sensitive. The touch board sits behind 2 mm acrylic plus a
// small air gap, where 150 barely responds, so use 100 (~1.5x).
constexpr uint16_t ADAPTIVE_THRESHOLD = 100;

constexpr uint32_t CALIBRATION_MS    = 4500;  // chip needs >4 s after power-on
constexpr uint32_t POLL_MS           = 100;
constexpr uint32_t INIT_RETRY_MS     = 5000;
constexpr uint8_t  MAX_READ_FAILURES = 10;
constexpr uint8_t  BRI_STEP          = 16;
constexpr uint32_t LONG_PRESS_MS     = 600;
constexpr uint32_t REPEAT_MS         = 250;
// Center key held this long re-enters BLE provisioning (product is
// assembled, SW1/SW2 unreachable). Well under the PT8020B 16 s
// hardware reset limit; short press still toggles power on release.
constexpr uint32_t CENTER_LONG_MS    = 5000;

// Channel->function mapping rotated one step from the board design:
// as assembled, the board sits 90 degrees off design north, so the
// physical brightness keys landed on the effect channels and vice
// versa (observed on device). Physical north now reports TCH2, east
// TCH3, south TCH4, west TCH1.
enum TouchKey : int8_t {
  KEY_NONE = -1,
  KEY_CENTER = 0,  // TCH0 power
  KEY_WEST   = 1,  // TCH1 previous effect (physical west)
  KEY_NORTH  = 2,  // TCH2 brightness + (physical north)
  KEY_EAST   = 3,  // TCH3 next effect (physical east)
  KEY_SOUTH  = 4,  // TCH4 brightness - (physical south)
};

const char* keyName(int8_t key) {
  switch (key) {
    case KEY_CENTER: return "center(power)";
    case KEY_NORTH:  return "north(bri+)";
    case KEY_EAST:   return "east(next)";
    case KEY_SOUTH:  return "south(bri-)";
    case KEY_WEST:   return "west(prev)";
    default:         return "none";
  }
}

// Center wins on multi-touch, then brightness keys, then effect keys.
int8_t priorityKey(uint8_t bits) {
  static const int8_t order[] = {KEY_CENTER, KEY_NORTH, KEY_SOUTH, KEY_EAST, KEY_WEST};
  for (int8_t key : order) {
    if (bits & (1u << key)) return key;
  }
  return KEY_NONE;
}

bool writeReg(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readKeyBits(uint8_t& bits) {
  for (int attempt = 0; attempt < 2; attempt++) {  // first read after low-power wake may fail
    Wire.beginTransmission(TOUCH_ADDR);
    Wire.write(REG_KEYL);
    if (Wire.endTransmission(false) != 0) continue;
    if (Wire.requestFrom(TOUCH_ADDR, static_cast<uint8_t>(1)) != 1) continue;
    bits = Wire.read() & 0x1F;
    return true;
  }
  return false;
}

void adjustBrightness(int delta) {
  if (bri == 0 && delta < 0) return;
  int next = static_cast<int>(bri) + delta;
  if (next < 1) next = 1;
  if (next > 255) next = 255;
  if (next == bri) return;
  bri = static_cast<byte>(next);
  stateUpdated(CALL_MODE_BUTTON);
}

void pressAction(int8_t key) {
  lumiLogf("[LumiTouch] press %s\n", keyName(key));
  switch (key) {
    case KEY_CENTER:
      // Power toggle is deferred to release so a 5 s hold can
      // re-enter provisioning without also toggling the lamp.
      break;
    case KEY_NORTH:
      adjustBrightness(BRI_STEP);
      break;
    case KEY_SOUTH:
      adjustBrightness(-BRI_STEP);
      break;
    case KEY_EAST:
      effectCurrent = (effectCurrent + 1) % strip.getModeCount();
      stateChanged = true;
      colorUpdated(CALL_MODE_BUTTON);
      break;
    case KEY_WEST: {
      const int count = strip.getModeCount();
      effectCurrent = (effectCurrent + count - 1) % count;
      stateChanged = true;
      colorUpdated(CALL_MODE_BUTTON);
      break;
    }
    default:
      break;
  }
}

}  // namespace

class LumiTouchPt8020Usermod : public Usermod {
 public:
  void setup() override {
    Wire.begin(TOUCH_SDA_PIN, TOUCH_SCL_PIN, TOUCH_I2C_HZ);
    Wire.setTimeOut(50);
    bootAt_ = millis();
    nextInitAt_ = bootAt_ + 500;
  }

  void loop() override {
    const uint32_t now = millis();

    if (!initialized_) {
      if (now < nextInitAt_) return;
      if (writeReg(REG_THEN1, 0x1F) &&   // only CH0-CH4 enabled
          writeReg(REG_THEN2, 0x00) &&   // CH8-CH9 off
          writeReg(REG_ATRH, ADAPTIVE_THRESHOLD >> 8) &&
          writeReg(REG_ATRL, ADAPTIVE_THRESHOLD & 0xFF) &&
          writeReg(REG_CTRL1, 0xC5)) {   // adaptive threshold + SETEN
        initialized_ = true;
        readFailures_ = 0;
        // Do not read keys until the chip calibration window has passed.
        // Normal boot: 4.5 s after power-on. Hot-plug later: 4.5 s after init.
        pollStartAt_ = (now < bootAt_ + CALIBRATION_MS) ? bootAt_ + CALIBRATION_MS
                                                        : now + CALIBRATION_MS;
        lumiLogf("[LumiTouch] PT8020B initialized (addr 0x70, SDA=GPIO0 SCL=GPIO1, adaptive threshold=%u)\n",
                      ADAPTIVE_THRESHOLD);
      } else {
        if (!initFailureLogged_) {
          initFailureLogged_ = true;
          lumiLogf("[LumiTouch] PT8020B not responding, will retry" "\n");
        }
        nextInitAt_ = now + INIT_RETRY_MS;
      }
      return;
    }

    if (now < pollStartAt_ || now - lastPollAt_ < POLL_MS) return;
    lastPollAt_ = now;

    uint8_t bits = 0;
    if (!readKeyBits(bits)) {
      if (++readFailures_ >= MAX_READ_FAILURES) {
        lumiLogf("[LumiTouch] PT8020B read failures, re-initializing" "\n");
        initialized_ = false;
        initFailureLogged_ = false;
        nextInitAt_ = now + INIT_RETRY_MS;
        stableKey_ = KEY_NONE;
        candidateKey_ = KEY_NONE;
      }
      return;
    }
    readFailures_ = 0;

    // Debounce: two consecutive identical polls confirm a change.
    const int8_t key = priorityKey(bits);
    if (key != candidateKey_) {
      candidateKey_ = key;
      candidateCount_ = 1;
      return;
    }
    if (++candidateCount_ < 2 || key == stableKey_) {
      handleLongPress(now);
      return;
    }

    if (stableKey_ != KEY_NONE) {
      lumiLogf("[LumiTouch] release %s\n", keyName(stableKey_));
      if (stableKey_ == KEY_CENTER && !centerLongFired_) {
        toggleOnOff();
        stateUpdated(CALL_MODE_BUTTON);
      }
    }
    stableKey_ = key;
    centerLongFired_ = false;
    pressedAt_ = now;
    lastRepeatAt_ = now;
    if (key != KEY_NONE) pressAction(key);
  }

 private:
  void handleLongPress(uint32_t now) {
    if (stableKey_ == KEY_CENTER) {
      if (!centerLongFired_ && now - pressedAt_ >= CENTER_LONG_MS) {
        centerLongFired_ = true;
        lumiLogf("[LumiTouch] center held 5s, requesting BLE provisioning" "\n");
        ::lumiRequestProvisioning("touch-long-press");
      }
      return;
    }
    if (stableKey_ != KEY_NORTH && stableKey_ != KEY_SOUTH) return;
    if (now - pressedAt_ < LONG_PRESS_MS) return;
    if (now - lastRepeatAt_ < REPEAT_MS) return;
    lastRepeatAt_ = now;
    adjustBrightness(stableKey_ == KEY_NORTH ? BRI_STEP : -BRI_STEP);
  }

  uint32_t bootAt_ = 0;
  uint32_t nextInitAt_ = 0;
  uint32_t pollStartAt_ = 0;
  uint32_t lastPollAt_ = 0;
  uint32_t pressedAt_ = 0;
  uint32_t lastRepeatAt_ = 0;
  uint8_t readFailures_ = 0;
  uint8_t candidateCount_ = 0;
  int8_t stableKey_ = KEY_NONE;
  int8_t candidateKey_ = KEY_NONE;
  bool centerLongFired_ = false;
  bool initialized_ = false;
  bool initFailureLogged_ = false;
};

LumiTouchPt8020Usermod lumiTouchPt8020;
REGISTER_USERMOD(lumiTouchPt8020);

#endif
