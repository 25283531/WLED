#pragma once
// Shared NimBLE server/advertising coordination for LumiIsle usermods.
//
// NimBLE-Arduino has ONE server instance and setCallbacks() REPLACES
// the callback object. Provisioning and BLE audio both need connect /
// disconnect events, so neither may own the server callbacks: this
// header installs a single dispatcher once and fans events out to
// both registered handlers. Advertising is owner-refcounted by mask
// (provisioning bit + audio bit) with an OTA suppression override, so
// one module stopping never kills the other's discoverability, and a
// disconnect never restarts advertising inside the NimBLE callback
// (field: heap collapse on C3) -- poll() restarts it from loop()
// after a 1 s backoff.
#if defined(ARDUINO_ARCH_ESP32) && (defined(LUMI_BLE_PROVISIONING) || defined(UM_AUDIOREACTIVE_BLE_SYNC))
#include <NimBLEDevice.h>

namespace lumiBle {

enum Owner : uint8_t { OWNER_PROVISION = 1, OWNER_AUDIO = 2 };

using ConnectFn = void (*)(NimBLEServer*, NimBLEConnInfo&);
using DisconnectFn = void (*)(NimBLEServer*, NimBLEConnInfo&, int);

struct State {
  NimBLEServer* server = nullptr;
  ConnectFn provisionConnect = nullptr;
  DisconnectFn provisionDisconnect = nullptr;
  ConnectFn audioConnect = nullptr;
  DisconnectFn audioDisconnect = nullptr;
  uint8_t desiredMask = 0;
  bool otaSuppressed = false;
  bool restartPending = false;
  uint32_t restartAt = 0;
};

inline State& state() { static State s; return s; }

class Dispatcher : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* server, NimBLEConnInfo& info) override {
    State& s = state();
    if (s.provisionConnect) s.provisionConnect(server, info);
    if (s.audioConnect) s.audioConnect(server, info);
  }
  void onDisconnect(NimBLEServer* server, NimBLEConnInfo& info, int reason) override {
    State& s = state();
    if (s.provisionDisconnect) s.provisionDisconnect(server, info, reason);
    if (s.audioDisconnect) s.audioDisconnect(server, info, reason);
    // Never startAdvertising() here: flag it, poll() does it from
    // loop() after backoff, and only if some owner still wants it.
    s.restartAt = millis() + 1000;
    s.restartPending = true;
  }
};

inline Dispatcher& dispatcher() { static Dispatcher d; return d; }

// Init stack (once) + create server + install dispatcher (once).
// Returns nullptr if stack init fails; safe to call repeatedly.
inline NimBLEServer* ensureServer(const char* deviceName) {
  State& s = state();
  if (!NimBLEDevice::isInitialized()) {
    if (!NimBLEDevice::init(deviceName)) return nullptr;
    NimBLEDevice::setMTU(247);
  } else if (deviceName && deviceName[0]) {
    NimBLEDevice::setDeviceName(deviceName);
  }
  if (s.server == nullptr) {
    s.server = NimBLEDevice::createServer();
    if (s.server != nullptr) s.server->setCallbacks(&dispatcher());
  }
  return s.server;
}

inline void applyAdvertising() {
  State& s = state();
  if (!NimBLEDevice::isInitialized()) return;
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv == nullptr) return;
  const bool want = (s.desiredMask != 0) && !s.otaSuppressed;
  if (want && !adv->isAdvertising()) adv->start();
  if (!want && adv->isAdvertising()) adv->stop();
}

inline void setDesired(Owner owner, bool want) {
  State& s = state();
  if (want) s.desiredMask |= owner; else s.desiredMask &= ~owner;
  applyAdvertising();
}

// OTA: stop advertising, suppress restarts, drop current client so
// the single radio + heap go to the upload. Restore with false.
inline void setOtaSuppressed(bool suppressed) {
  State& s = state();
  s.otaSuppressed = suppressed;
  if (suppressed) {
    s.restartPending = false;
    if (NimBLEDevice::isInitialized()) {
      NimBLEDevice::stopAdvertising();
      if (s.server != nullptr) {
        for (uint16_t handle : s.server->getPeerDevices()) s.server->disconnect(handle);
      }
    }
  } else {
    applyAdvertising();
  }
}

// Call from loop(): deferred advertising restart after disconnect.
inline void poll() {
  State& s = state();
  if (!s.restartPending) return;
  if ((int32_t)(millis() - s.restartAt) < 0) return;
  s.restartPending = false;
  applyAdvertising();
}

}  // namespace lumiBle
#endif
