#include "wled.h"
#include "lumi_log.h"

#if defined(LUMI_BLE_PROVISIONING) && defined(ARDUINO_ARCH_ESP32)

#include <NimBLEDevice.h>
#include "lumi_ble_shared.h"
#include <Preferences.h>
#if defined(ARDUINO_ARCH_ESP32)
#include "esp_coexist.h"
#include "esp_wifi.h"
#endif
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace {

constexpr const char* IMPROV_SERVICE_UUID     = "00467768-6228-2272-4663-277478268000";
constexpr const char* IMPROV_STATE_UUID       = "00467768-6228-2272-4663-277478268001";
constexpr const char* IMPROV_ERROR_UUID       = "00467768-6228-2272-4663-277478268002";
constexpr const char* IMPROV_RPC_COMMAND_UUID = "00467768-6228-2272-4663-277478268003";
constexpr const char* IMPROV_RPC_RESULT_UUID  = "00467768-6228-2272-4663-277478268004";

constexpr uint8_t PACKET_CURRENT_STATE = 0x01;
constexpr uint8_t PACKET_ERROR_STATE   = 0x02;
constexpr uint8_t PACKET_RPC_COMMAND   = 0x03;
constexpr uint8_t PACKET_RPC_RESULT    = 0x04;

constexpr uint8_t CMD_WIFI_SETTINGS       = 0x01;
constexpr uint8_t CMD_GET_CURRENT_STATE   = 0x03;
constexpr uint8_t CMD_GET_DEVICE_INFO     = 0x04;
constexpr uint8_t CMD_GET_WIFI_NETWORKS   = 0x05;
constexpr uint8_t CMD_GET_IP              = 0x50;

constexpr uint8_t STATE_AUTHORIZED        = 0x02;
constexpr uint8_t STATE_PROVISIONING      = 0x03;
constexpr uint8_t STATE_PROVISIONED       = 0x04;

constexpr uint8_t ERROR_NONE              = 0x00;
constexpr uint8_t ERROR_BAD_CHECKSUM      = 0x01;
constexpr uint8_t ERROR_BAD_COMMAND       = 0x02;
constexpr uint8_t ERROR_UNABLE_TO_CONNECT = 0x03;
constexpr uint8_t ERROR_UNKNOWN_COMMAND   = 0x04;

constexpr uint32_t PROVISION_TIMEOUT_MS = 45000;
constexpr uint32_t ADVERTISE_TIMEOUT_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t SHUTDOWN_GRACE_MS    = 20000;
constexpr size_t MAX_WIFI_RESULTS       = 10;
// Async scans under AP+BLE coexistence can take far longer than the
// app's retry window (field log: still running after minutes), so
// scan proactively, cache the result and answer from cache. The
// Arduino default scan timeout is 60 s; shorten it so a stuck scan
// fails and can be restarted instead of blocking for a minute.
constexpr uint32_t SCAN_CACHE_MAX_AGE_MS = 30000;
constexpr uint32_t SCAN_TIMEOUT_MS       = 15000;
constexpr uint32_t SCAN_MAX_MS_PER_CHAN  = 100;

struct WifiCandidate {
  std::string ssid;
  int32_t rssi;
  uint8_t auth;
};

portMUX_TYPE commandMux = portMUX_INITIALIZER_UNLOCKED;
// Small queue instead of a single slot: the app sends device-info,
// state and network-scan commands back to back, and a single slot
// silently overwrites a command if two writes land before loop()
// drains the first one.
constexpr size_t COMMAND_QUEUE_DEPTH = 4;
std::array<std::array<uint8_t, 260>, COMMAND_QUEUE_DEPTH> pendingCommands{};
std::array<size_t, COMMAND_QUEUE_DEPTH> pendingCommandLengths{};
size_t commandQueueHead = 0;
size_t commandQueueTail = 0;
size_t commandQueueCount = 0;

NimBLEServer* bleServer = nullptr;
NimBLECharacteristic* stateCharacteristic = nullptr;
NimBLECharacteristic* errorCharacteristic = nullptr;
NimBLECharacteristic* resultCharacteristic = nullptr;

bool bleStarted = false;
bool bleInitialized = false;
// OTA snapshot (commandMux): pre-OTA provisioning business state,
// restored on OTA failure so advertising and loop() stay in sync.
bool otaSnapshotValid = false;
bool otaProvisionWasStarted = false;
bool windowNeverExpires = false;
const char* windowReason = "unprovisioned";
bool bootCountCleared = false;
const char* pendingTriggerReason = nullptr;
// Provisioning light indicator: users have no TTL access, so the
// lamp itself must show state -- breathing blue while the BLE
// window is open, green 2.5 s on success, red 2.5 s on failure,
// then the previous effect/brightness is restored.
bool indActive = false;
byte indSavedBri = 0;
uint8_t indSavedMode = 0;
uint32_t indSavedColor = 0;
uint32_t indResultUntil = 0;
uint32_t indResultColor = 0;
uint32_t indLastAt = 0;
bool provisionPending = false;
// Previous Wi-Fi config kept until new credentials actually connect:
// a typo must not destroy a working config (configNeedsWrite only
// fires on success, restore on timeout).
std::vector<WiFiConfig> wifiBackup;
bool wifiBackupValid = false;
bool shutdownStarted = false;
uint8_t currentState = STATE_AUTHORIZED;
uint8_t currentError = ERROR_NONE;
uint32_t bleStartedAt = 0;
uint32_t provisioningStartedAt = 0;
uint32_t shutdownStartedAt = 0;
int lastProvisionWifiStatus = -1;

// Cached Wi-Fi scan results for CMD_GET_WIFI_NETWORKS. Only touched
// from loop() context (command handling and the loop poll), never
// from BLE callbacks, so no locking is needed.
std::vector<WifiCandidate> scanCache;
uint32_t scanCacheAt = 0;
bool scanCacheValid = false;
bool scanInProgress = false;
bool scanRefreshRequested = false;
uint32_t scanStartedAt = 0;
uint32_t lastScanAttemptAt = 0;
uint32_t lastHeartbeatAt = 0;
// Advertising restart is deferred to loop() via lumi_ble_shared:
// starting advertising inside the NimBLE disconnect callback
// allocates while the host is still tearing the connection down,
// and field heartbeats showed heap collapsing after a restart.

bool hasStoredWifi() {
  return !multiWiFi.empty() &&
         strlen(multiWiFi[0].clientSSID) > 0 &&
         strcmp(multiWiFi[0].clientSSID, DEFAULT_CLIENT_SSID) != 0;
}

void setCoexPreference(bool wifiFirst) {
#if defined(ARDUINO_ARCH_ESP32)
  // BLE provisioning shares one radio with Wi-Fi; scanning/connecting
  // must win airtime over BLE notifications or scans return empty and
  // association stalls while the phone is connected over BLE.
  esp_coex_preference_set(wifiFirst ? ESP_COEX_PREFER_WIFI : ESP_COEX_PREFER_BALANCE);
#else
  (void)wifiFirst;
#endif
}

void ensureStaInterfaceForScan() {
  // WiFi.scanNetworks() needs the STA interface. In pure AP mode
  // (first boot, no stored credentials) scans fail immediately on
  // ESP32, so enable AP+STA before starting a scan.
  const wifi_mode_t mode = WiFi.getMode();
  if (mode == WIFI_AP) {
    lumiLogf("[LumiBLE] scan: switching WIFI_AP -> WIFI_AP_STA\n");
    WiFi.mode(WIFI_AP_STA);
  } else if (mode == WIFI_MODE_NULL) {
    lumiLogf("[LumiBLE] scan: switching WIFI_MODE_NULL -> WIFI_STA\n");
    WiFi.mode(WIFI_STA);
  }
}

void setState(uint8_t value) {
  currentState = value;
  if (stateCharacteristic != nullptr) {
    stateCharacteristic->setValue(&value, 1);
    stateCharacteristic->notify();
  }
}

void setError(uint8_t value) {
  currentError = value;
  if (errorCharacteristic != nullptr) {
    errorCharacteristic->setValue(&value, 1);
    errorCharacteristic->notify();
  }
}

void appendString(std::vector<uint8_t>& data, const char* value) {
  const size_t length = std::min<size_t>(strlen(value), 255);
  data.push_back(static_cast<uint8_t>(length));
  data.insert(data.end(), value, value + length);
}

void sendPacket(uint8_t packetType, const std::vector<uint8_t>& payload) {
  if (resultCharacteristic == nullptr) return;

  std::array<uint8_t, 260> packet{};
  // Keep the complete notification within a 247-byte ATT MTU (244-byte value).
  const size_t payloadLength = std::min<size_t>(payload.size(), 230);
  size_t offset = 0;
  memcpy(packet.data() + offset, "IMPROV", 6);
  offset += 6;
  packet[offset++] = 0x01;
  packet[offset++] = packetType;
  packet[offset++] = static_cast<uint8_t>(payloadLength);
  if (payloadLength > 0) {
    memcpy(packet.data() + offset, payload.data(), payloadLength);
    offset += payloadLength;
  }
  uint8_t checksum = 0;
  for (size_t i = 6; i < offset; ++i) checksum += packet[i];
  packet[offset++] = checksum;
  resultCharacteristic->setValue(packet.data(), offset);
  resultCharacteristic->notify();
}

void sendRpcResult(uint8_t command, const std::vector<uint8_t>& result = {}) {
  std::vector<uint8_t> payload;
  payload.reserve(result.size() + 2);
  payload.push_back(command);
  payload.push_back(static_cast<uint8_t>(std::min<size_t>(result.size(), 228)));
  payload.insert(payload.end(), result.begin(), result.begin() + std::min<size_t>(result.size(), 228));
  sendPacket(PACKET_RPC_RESULT, payload);
}

uint8_t improvAuthType(int encryptionType) {
  if (encryptionType == WIFI_AUTH_OPEN) return 0x01;
  if (encryptionType == WIFI_AUTH_WEP) return 0x02;
  return 0x04;  // WPA2 is the safest generic value for WPA/WPA2/WPA3 routers.
}

// AI: below section was generated by an AI
void startWifiScan(const char* reason) {
  if (scanInProgress) return;
  setCoexPreference(true);
  ensureStaInterfaceForScan();
  WiFi.setScanTimeout(SCAN_TIMEOUT_MS);
  // Short per-channel dwell: 13 channels at the 300 ms default keep
  // the radio off the AP channel for seconds under BLE coexistence.
  const int16_t started = WiFi.scanNetworks(true, false, false, SCAN_MAX_MS_PER_CHAN);
  scanInProgress = started != WIFI_SCAN_FAILED;
  scanStartedAt = millis();
  lastScanAttemptAt = scanStartedAt;
  lumiLogf("[LumiBLE] scan started (%s, mode=%d, result=%d)\n",
                reason, static_cast<int>(WiFi.getMode()), static_cast<int>(started));
}

// Harvest a finished scan into the cache. Called from loop() so a
// scan started at advertising/connect time is ready before the app
// asks. WLED's own findWiFi() does not scan while provisioning
// (multiWiFi.size() <= 1), and /json/net only scans on request, so
// this scan owns WiFi.scanComplete() during the provisioning window.
void pollWifiScan() {
  if (!scanInProgress) return;
  const int16_t count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING) {
    // Never let a hung scan hold the radio (and with it the AP web
    // server) hostage: past the scan timeout, force-stop the scan
    // at the driver level and clear Arduino scan state so the next
    // attempt starts clean. This poll itself never blocks.
    if (millis() - scanStartedAt > SCAN_TIMEOUT_MS + 2000) {
      lumiLogf("[LumiBLE] scan stuck RUNNING for %u ms, forcing scan stop/delete\n",
                    static_cast<unsigned>(millis() - scanStartedAt));
#if defined(ARDUINO_ARCH_ESP32)
      esp_wifi_scan_stop();
#endif
      WiFi.scanDelete();
      scanInProgress = false;
      lastScanAttemptAt = millis();
    }
    return;
  }
  scanInProgress = false;
  const uint32_t elapsed = millis() - scanStartedAt;
  if (count == WIFI_SCAN_FAILED) {
    lumiLogf("[LumiBLE] scan failed after %u ms (cache=%u)\n",
                  static_cast<unsigned>(elapsed),
                  static_cast<unsigned>(scanCache.size()));
    return;
  }

  std::vector<WifiCandidate> candidates;
  candidates.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.length() == 0 || ssid.length() > 32) continue;
    if (std::any_of(candidates.begin(), candidates.end(),
                    [&ssid](const WifiCandidate& c) { return c.ssid == ssid.c_str(); })) continue;
    candidates.push_back({
      std::string(ssid.c_str(), ssid.length()),
      WiFi.RSSI(i),
      improvAuthType(WiFi.encryptionType(i)),
    });
  }
  WiFi.scanDelete();

  std::sort(candidates.begin(), candidates.end(), [](const WifiCandidate& a, const WifiCandidate& b) {
    return a.rssi > b.rssi;
  });
  if (candidates.size() > MAX_WIFI_RESULTS) candidates.resize(MAX_WIFI_RESULTS);

  scanCache = candidates;
  scanCacheAt = millis();
  scanCacheValid = true;
  lumiLogf("[LumiBLE] scan complete in %u ms: %d network(s), cached %u\n",
                static_cast<unsigned>(elapsed), static_cast<int>(count),
                static_cast<unsigned>(scanCache.size()));
}

void sendCachedNetworks() {
  std::vector<uint8_t> payload;
  size_t sent = 0;
  for (const auto& candidate : scanCache) {
    const size_t entryLength = 1 + candidate.ssid.size() + 2;
    if (payload.size() + entryLength > 228) break;
    payload.push_back(static_cast<uint8_t>(candidate.ssid.size()));
    payload.insert(payload.end(), candidate.ssid.begin(), candidate.ssid.end());
    payload.push_back(static_cast<uint8_t>(static_cast<int8_t>(candidate.rssi)));
    payload.push_back(candidate.auth);
    ++sent;
  }
  // One notification carries the whole list (payload capped at 228
  // bytes for a 247-byte ATT MTU); log what went out so a missing
  // list in the app can be split into "not sent" vs "not parsed".
  lumiLogf("[LumiBLE] networks result sent: %u network(s), %u payload byte(s), 1 packet\n",
                static_cast<unsigned>(sent),
                static_cast<unsigned>(payload.size()));
  sendRpcResult(CMD_GET_WIFI_NETWORKS, payload);
}

void handleWifiScan() {
  pollWifiScan();
  const uint32_t cacheAge = scanCacheValid ? millis() - scanCacheAt : 0;
  lumiLogf("[LumiBLE] networks requested (scanComplete=%d, cache=%u, cacheAge=%u ms, scanning=%d)\n",
                static_cast<int>(WiFi.scanComplete()),
                static_cast<unsigned>(scanCache.size()),
                static_cast<unsigned>(cacheAge),
                scanInProgress ? 1 : 0);
  if (scanCacheValid && !scanCache.empty()) {
    // Answer from cache immediately; refresh in the background when
    // the cache is stale so the next request sees fresher results.
    if (cacheAge > SCAN_CACHE_MAX_AGE_MS) startWifiScan("cache stale");
    sendCachedNetworks();
    return;
  }
  // No usable cache yet: make sure a scan is running and return an
  // empty result; the app retries until the cache is populated.
  if (!scanInProgress) startWifiScan("networks requested");
  lumiLogf("[LumiBLE] networks result sent: 0 network(s), 0 payload byte(s), 1 packet (no cache yet)\n");
  sendRpcResult(CMD_GET_WIFI_NETWORKS);
}
// AI: end

bool applyWifiCredentials(const std::vector<uint8_t>& payload) {
  if (payload.empty()) return false;

  size_t offset = 0;
  const uint8_t ssidLength = payload[offset++];
  if (ssidLength == 0 || ssidLength > 32 || offset + ssidLength > payload.size()) return false;
  const std::string ssid(
    reinterpret_cast<const char*>(payload.data() + offset),
    ssidLength
  );
  offset += ssidLength;
  if (offset >= payload.size()) return false;

  const uint8_t passwordLength = payload[offset++];
  if (passwordLength > 64 || offset + passwordLength > payload.size()) return false;
  const std::string password(
    reinterpret_cast<const char*>(payload.data() + offset),
    passwordLength
  );

  wifiBackup = multiWiFi;
  wifiBackupValid = true;
  if (multiWiFi.empty()) multiWiFi.emplace_back();
  multiWiFi.resize(1);
  strlcpy(multiWiFi[0].clientSSID, ssid.c_str(), sizeof(multiWiFi[0].clientSSID));
  strlcpy(multiWiFi[0].clientPass, password.c_str(), sizeof(multiWiFi[0].clientPass));
  memset(multiWiFi[0].bssid, 0, sizeof(multiWiFi[0].bssid));
  multiWiFi[0].staticIP = (uint32_t)0U;
  multiWiFi[0].staticGW = (uint32_t)0U;
  multiWiFi[0].staticSN = (uint32_t)0x00FFFFFF;

  lumiLogf("[LumiBLE] provisioning credentials received for SSID \"%s\"\n", ssid.c_str());
  setCoexPreference(true);
  lastProvisionWifiStatus = -1;
  // configNeedsWrite deferred until WLED_CONNECTED (see loop()):
  // wrong credentials must not overwrite the stored working config.
  forceReconnect = true;
  provisionPending = true;
  provisioningStartedAt = millis();
  setError(ERROR_NONE);
  setState(STATE_PROVISIONING);
  sendRpcResult(CMD_WIFI_SETTINGS);
  return true;
}

void handleCommand(const uint8_t* packet, size_t length) {
  if (length < 11 || memcmp(packet, "IMPROV", 6) != 0 || packet[6] != 0x01) {
    lumiLogf("[LumiBLE] command rejected: bad header (len=%u)\n",
                  static_cast<unsigned>(length));
    setError(ERROR_BAD_COMMAND);
    return;
  }
  if (packet[7] != PACKET_RPC_COMMAND) {
    lumiLogf("[LumiBLE] command rejected: packet type 0x%02x is not RPC command\n",
                  packet[7]);
    setError(ERROR_BAD_COMMAND);
    return;
  }

  const uint8_t packetPayloadLength = packet[8];
  if (length < static_cast<size_t>(10 + packetPayloadLength)) {
    lumiLogf("[LumiBLE] command rejected: truncated packet (len=%u, payload=%u)\n",
                  static_cast<unsigned>(length), packetPayloadLength);
    setError(ERROR_BAD_COMMAND);
    return;
  }
  uint8_t checksum = 0;
  for (size_t i = 6; i < static_cast<size_t>(9 + packetPayloadLength); ++i) checksum += packet[i];
  if (checksum != packet[9 + packetPayloadLength]) {
    lumiLogf("[LumiBLE] command rejected: bad checksum\n");
    setError(ERROR_BAD_CHECKSUM);
    return;
  }
  if (packetPayloadLength < 2 || length < static_cast<size_t>(10 + packetPayloadLength)) {
    lumiLogf("[LumiBLE] command rejected: payload too short (%u)\n",
                  packetPayloadLength);
    setError(ERROR_BAD_COMMAND);
    return;
  }

  const uint8_t command = packet[9];
  const uint8_t commandDataLength = packet[10];
  lumiLogf("[LumiBLE] command 0x%02x received (data len=%u)\n",
                command, commandDataLength);
  if (commandDataLength > packetPayloadLength - 2) {
    lumiLogf("[LumiBLE] command rejected: data length overruns payload\n");
    setError(ERROR_BAD_COMMAND);
    return;
  }
  const std::vector<uint8_t> commandData(packet + 11, packet + 11 + commandDataLength);

  // AI: below section was generated by an AI
  // After provisioning succeeded the app only needs the IP/state
  // readback before disconnecting. Drop anything else (a second
  // credential write, a scan request) so a late write during the
  // shutdown grace window cannot restart provisioning or scanning
  // while Wi-Fi/mDNS are still settling on the new connection.
  if (currentState == STATE_PROVISIONED &&
      command != CMD_GET_IP && command != CMD_GET_CURRENT_STATE &&
      command != CMD_GET_DEVICE_INFO) {
    lumiLogf("[LumiBLE] command 0x%02x ignored after provisioning succeeded\n", command);
    return;
  }
  // AI: end

  switch (command) {
    case CMD_WIFI_SETTINGS:
      if (!applyWifiCredentials(commandData)) setError(ERROR_BAD_COMMAND);
      break;
    case CMD_GET_CURRENT_STATE:
      sendRpcResult(CMD_GET_CURRENT_STATE, {currentState});
      break;
    case CMD_GET_DEVICE_INFO: {
      std::vector<uint8_t> info;
      String firmwareName = "LumiIsle ";
      firmwareName += WLED_PRODUCT_NAME;
      appendString(info, firmwareName.c_str());
      char versionBuffer[16];
      snprintf(versionBuffer, sizeof(versionBuffer), "%u", static_cast<unsigned>(VERSION));
      appendString(info, versionBuffer);
      appendString(info, ESP.getChipModel());
      appendString(info, SERVERNAME);
      sendRpcResult(CMD_GET_DEVICE_INFO, info);
      break;
    }
    case CMD_GET_WIFI_NETWORKS:
      handleWifiScan();
      break;
    case CMD_GET_IP:
      if (WLED_CONNECTED) {
        const IPAddress ip = WiFi.localIP();
        std::vector<uint8_t> result = {ip[0], ip[1], ip[2], ip[3]};
        appendString(result, cmDNS);
        sendRpcResult(CMD_GET_IP, result);
      } else {
        sendRpcResult(CMD_GET_IP, {0, 0, 0, 0, 0});
      }
      break;
    default:
      lumiLogf("[LumiBLE] command rejected: unknown command 0x%02x\n", command);
      setError(ERROR_UNKNOWN_COMMAND);
      break;
  }
}

class ProvisionCharacteristicCallbacks : public NimBLECharacteristicCallbacks {
 public:
  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo&) override {
    if (characteristic == nullptr) return;
    const NimBLEAttValue value = characteristic->getValue();
    const size_t length = std::min<size_t>(value.size(), pendingCommands[0].size());
    lumiLogf("[LumiBLE] characteristic write received (len=%u)\n",
                  static_cast<unsigned>(value.size()));
    if (length == 0) return;
    portENTER_CRITICAL(&commandMux);
    if (commandQueueCount < COMMAND_QUEUE_DEPTH) {
      memcpy(pendingCommands[commandQueueTail].data(), value.data(), length);
      pendingCommandLengths[commandQueueTail] = length;
      commandQueueTail = (commandQueueTail + 1) % COMMAND_QUEUE_DEPTH;
      commandQueueCount++;
    }
    portEXIT_CRITICAL(&commandMux);
  }

  void onSubscribe(NimBLECharacteristic* characteristic, NimBLEConnInfo&, uint16_t subValue) override {
    if (subValue == 0) return; // unsubscribe: do not push
    if (characteristic == resultCharacteristic) return; // results are pushed on command only
    characteristic->notify();
  }
};

void provisionOnConnect(NimBLEServer* server, NimBLEConnInfo& connInfo) {
    lumiLogf("[LumiBLE] BLE client connected\n");
    // Ask loop() to (re)scan so results are cached before the app
    // requests them; callbacks must not drive Wi-Fi directly.
    scanRefreshRequested = true;
    server->updateConnParams(connInfo.getConnHandle(), 24, 48, 0, 180);
    setState(provisionPending ? STATE_PROVISIONING : currentState);
}

void provisionOnDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) {
    lumiLogf("[LumiBLE] BLE client disconnected (reason=%d)\n", reason);
    // Cross-task flags under commandMux; advertising restart is the
    // shared dispatcher's job (deferred to loop(), owner-masked, so
    // a provisioned lamp is not re-advertised by an audio disconnect).
    portENTER_CRITICAL(&commandMux);
    if (currentState == STATE_PROVISIONED && !shutdownStarted) {
      shutdownStartedAt = millis();
      shutdownStarted = true;
    }
    portEXIT_CRITICAL(&commandMux);
}

ProvisionCharacteristicCallbacks characteristicCallbacks;

void startIndicator();
void restoreIndicator();

void startBleProvisioning(const char* reason, bool neverExpires) {
  if (bleStarted) {
    windowNeverExpires = windowNeverExpires || neverExpires;
    bleStartedAt = millis();
    lumiLogf("[LumiBLE] provisioning window extended (reason=%s, neverExpires=%d)\n",
                  reason, windowNeverExpires ? 1 : 0);
    return;
  }
  windowReason = reason;
  windowNeverExpires = neverExpires;
  shutdownStarted = false;
  provisionPending = false;
  currentState = STATE_AUTHORIZED;
  currentError = ERROR_NONE;
  if (bleInitialized) {
    // Stack stays initialized after a window closes (deinit crashes
    // on C3, see stopBleProvisioning); re-entry only restarts
    // advertising with the characteristics created at first init.
    txPower = WIFI_POWER_19_5dBm;
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    setCoexPreference(true);
    if (stateCharacteristic != nullptr) stateCharacteristic->setValue(&currentState, 1);
    if (errorCharacteristic != nullptr) errorCharacteristic->setValue(&currentError, 1);
    lumiBle::setDesired(lumiBle::OWNER_PROVISION, true);
    bleStarted = true;
    bleStartedAt = millis();
    scanCacheValid = false;
    startIndicator();
    lumiLogf("[LumiBLE] BLE provisioning re-entered (reason=%s, neverExpires=%d)\n",
                  reason, neverExpires ? 1 : 0);
    return;
  }

  String deviceName = WLED_PRODUCT_NAME;
  deviceName += "-";
  deviceName += escapedMac.substring(8);
  deviceName.toUpperCase();
  if (deviceName.length() > 20) deviceName = deviceName.substring(0, 20);

  // LOLIN_WIFI_FIX defaults txPower to 8.5 dBm for boards with poor
  // antenna matching; this product has an external antenna and the
  // low power starves both the fallback AP web page (transfers stall
  // after the title) and STA scan/connect. Restore full power for
  // provisioning and keep it in the txPower variable so later
  // initConnection()/initAP() calls do not drop it again.
  txPower = WIFI_POWER_19_5dBm;
  WiFi.setTxPower(WIFI_POWER_19_5dBm);
  lumiLogf("[LumiBLE] WiFi TX power set to 19.5 dBm for provisioning\n");
  // The fallback AP page and STA scan/connect share one radio with
  // BLE advertising; prefer Wi-Fi for the whole provisioning window
  // so web transfers do not collapse while BLE is advertising.
  setCoexPreference(true);

  lumiBle::registerProvisionCallbacks(&provisionOnConnect, &provisionOnDisconnect);
  lumiBle::registerServiceUuid(lumiBle::OWNER_PROVISION, IMPROV_SERVICE_UUID);
  bleServer = lumiBle::ensureServer(deviceName.c_str());
  if (bleServer == nullptr) return;

  NimBLEService* service = bleServer->createService(IMPROV_SERVICE_UUID);
  stateCharacteristic = service->createCharacteristic(
    IMPROV_STATE_UUID,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY
  );
  errorCharacteristic = service->createCharacteristic(
    IMPROV_ERROR_UUID,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY
  );
  NimBLECharacteristic* commandCharacteristic = service->createCharacteristic(
    IMPROV_RPC_COMMAND_UUID,
    NIMBLE_PROPERTY::WRITE
  );
  resultCharacteristic = service->createCharacteristic(
    IMPROV_RPC_RESULT_UUID,
    NIMBLE_PROPERTY::NOTIFY
  );

  stateCharacteristic->setCallbacks(&characteristicCallbacks);
  errorCharacteristic->setCallbacks(&characteristicCallbacks);
  resultCharacteristic->setCallbacks(&characteristicCallbacks);
  commandCharacteristic->setCallbacks(&characteristicCallbacks);
  currentState = STATE_AUTHORIZED;
  currentError = ERROR_NONE;
  stateCharacteristic->setValue(&currentState, 1);
  errorCharacteristic->setValue(&currentError, 1);
  service->start();

  NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
  advertising->setName(deviceName.c_str());
  advertising->enableScanResponse(true);
  advertising->setMinInterval(0x100);  // 160 ms
  advertising->setMaxInterval(0x140);  // 200 ms
  lumiBle::setDesired(lumiBle::OWNER_PROVISION, true);

  bleStarted = true;
  bleInitialized = true;
  startIndicator();
  bleStartedAt = millis();
  lumiLogf("[LumiBLE] BLE provisioning advertising as %s (reason=%s, neverExpires=%d)\n",
                deviceName.c_str(), reason, neverExpires ? 1 : 0);
}

void stopBleProvisioning() {
  restoreIndicator();
  if (!bleStarted) return;
  lumiLogf("[LumiBLE] stopping BLE provisioning (advertising off)\n");
  setCoexPreference(false);
  lumiBle::setDesired(lumiBle::OWNER_PROVISION, false); // audio owner unaffected
  // Do NOT call NimBLEDevice::deinit(true) here: on ESP32-C3 with
  // NimBLE-Arduino 2.6.0 it deletes the server and crashes with a
  // null dereference in NimBLEServer::~NimBLEServer() (decoded from
  // a field crash: MTVAL=0x1c, RA in ~NimBLEServer, called from
  // LumiBleProvisionUsermod::loop()). Provisioning runs once per
  // boot, so keep the BLE stack initialized but not advertising;
  // the objects stay alive so late callbacks remain safe.
  bleStarted = false;
  // Keep server/characteristic pointers: a later re-entry (touch
  // long-press, power-cycle, app request) restarts advertising on
  // the same objects instead of re-initializing the BLE stack.
}

uint8_t readBootCount() {
  Preferences prefs;
  if (!prefs.begin("lumi-prov", true)) return 0;
  const uint8_t count = prefs.getUChar("bootcnt", 0);
  prefs.end();
  return count;
}

void writeBootCount(uint8_t count) {
  Preferences prefs;
  if (!prefs.begin("lumi-prov", false)) return;
  prefs.putUChar("bootcnt", count);
  prefs.end();
}

void clearBootCount(const char* why) {
  if (bootCountCleared) return;
  bootCountCleared = true;
  if (readBootCount() != 0) {
    writeBootCount(0);
    lumiLogf("[LumiBLE] power-cycle counter cleared (%s)\n", why);
  }
}

void startIndicator() {
  if (indActive) return;
  if (strip.getSegmentsNum() == 0) return; // OTA resetSegments window
  Segment& seg = strip.getMainSegment();
  indSavedBri = bri;
  indSavedMode = seg.mode;
  indSavedColor = seg.colors[0];
  indActive = true;
  indResultUntil = 0;
  indLastAt = 0;
  seg.mode = 0;                 // static
  seg.colors[0] = 0x0040FF;     // blue
  if (bri == 0) bri = 64;
  stateUpdated(CALL_MODE_BUTTON);
}

void showIndicatorResult(uint32_t color) {
  if (strip.getSegmentsNum() == 0) return; // OTA resetSegments window
  if (!indActive) startIndicator();
  Segment& seg = strip.getMainSegment();
  seg.mode = 0;
  seg.colors[0] = color;
  bri = 180;
  indResultColor = color;
  indResultUntil = millis() + 2500;
  stateUpdated(CALL_MODE_BUTTON);
}

void restoreIndicator() {
  if (!indActive) return;
  if (strip.getSegmentsNum() == 0) return; // OTA resetSegments window
  Segment& seg = strip.getMainSegment();
  seg.mode = indSavedMode;
  seg.colors[0] = indSavedColor;
  bri = indSavedBri;
  indActive = false;
  indResultUntil = 0;
  stateUpdated(CALL_MODE_BUTTON);
}

void updateIndicator(uint32_t now) {
  if (!indActive) return;
  if (strip.getSegmentsNum() == 0) return; // OTA resetSegments window
  if (indResultUntil != 0) {
    if ((int32_t)(now - indResultUntil) < 0) return;
    indResultUntil = 0;
    if (indResultColor == 0x00FF40) {  // success: restore effect
      restoreIndicator();
      return;
    }
    // failure: back to breathing blue, window still open
    strip.getMainSegment().colors[0] = 0x0040FF;
  }
  if (now - indLastAt < 50) return;
  indLastAt = now;
  // Breathing: triangle wave 30..180 over 2 s
  const uint32_t phase = now % 2000;
  const uint32_t tri = phase < 1000 ? phase : 2000 - phase;
  bri = static_cast<byte>(30 + (tri * 150) / 1000);
  stateUpdated(CALL_MODE_BUTTON);
}

}  // namespace

// Entry point for the touch usermod (center key held 5 s). Only
// flags the request; loop() opens the window so BLE/Wi-Fi work
// never runs inside the touch poll.
void lumiRequestProvisioning(const char* reason) {
  pendingTriggerReason = reason;
}

class LumiBleProvisionUsermod : public Usermod {
 public:
  void setup() override {
    // Power-cycle entry: three boots that each die within the
    // stable-run window (counter cleared after 15 s uptime in
    // loop()) open a forced provisioning window. This is the
    // fallback when the touch board is dead and the lamp is
    // already assembled, so SW1/SW2 are unreachable.
    const uint8_t bootCount = readBootCount() + 1;
    writeBootCount(bootCount);
    lumiLogf("[LumiBLE] boot count=%u storedWifi=%d\n",
                  bootCount, hasStoredWifi() ? 1 : 0);
    if (!hasStoredWifi()) {
      // Unprovisioned product must stay discoverable until the
      // first successful provisioning; no 10-minute timeout.
      startBleProvisioning("unprovisioned", true);
    } else if (bootCount >= 3) {
      writeBootCount(0);
      bootCountCleared = true;
      startBleProvisioning("power-cycle-x3", false);
    }
  }

  void readFromJsonState(JsonObject& root) override {
    // App re-provisioning entry: POST /json/state {"lumiProvision":true}
    if (root["lumiProvision"] | false) {
      pendingTriggerReason = "app";
    }
  }

  void addToJsonState(JsonObject& root) override {
    root["lumiProvisioning"] = bleStarted;
  }

  void onUpdateBegin(bool init) override {
    // Free the radio for the OTA upload unconditionally (audio BLE
    // may be advertising even when provisioning is closed): stop
    // advertising, suppress restarts, drop the client. Runs on
    // async_tcp: no stateUpdated()/indicator work here.
    if (init) {
      lumiLogf("[LumiBLE] OTA begin: stopping BLE advertising" "\n");
      // AI: below section was generated by an AI
      // Snapshot business state; do NOT clear bleStarted (that left
      // zombie advertising with a dead provisioning loop on OTA
      // failure). Main loop is parked during OTA anyway.
      portENTER_CRITICAL(&commandMux);
      if (!otaSnapshotValid) {
        otaSnapshotValid = true;
        otaProvisionWasStarted = bleStarted;
      }
      portEXIT_CRITICAL(&commandMux);
      lumiBle::setOtaSuppressed(true);
      setCoexPreference(true); // Wi-Fi preferred during upload
      // AI: end
    } else {
      // AI: below section was generated by an AI
      bool wasStarted = false;
      portENTER_CRITICAL(&commandMux);
      if (otaSnapshotValid) {
        wasStarted = otaProvisionWasStarted;
        otaSnapshotValid = false;
        otaProvisionWasStarted = false;
      }
      portEXIT_CRITICAL(&commandMux);
      if (wasStarted) {
        // Restore pre-OTA provisioning: business loop, owner bit and
        // coex preference; extend window timers by the OTA duration.
        bleStarted = true;
        bleStartedAt = millis();
        portENTER_CRITICAL(&commandMux);
        if (shutdownStarted) shutdownStartedAt = millis();
        portEXIT_CRITICAL(&commandMux);
        setCoexPreference(true);
        lumiBle::setDesired(lumiBle::OWNER_PROVISION, true);
      } else {
        // Provisioning was closed before OTA: keep it closed, clear
        // any stale owner bit and reset coex (no zombie broadcast).
        lumiBle::setDesired(lumiBle::OWNER_PROVISION, false);
        setCoexPreference(false);
      }
      lumiBle::setOtaSuppressed(false); // deferred restart via poll()
      // AI: end
    }
  }

  void loop() override {
    if (pendingTriggerReason != nullptr) {
      const char* reason = pendingTriggerReason;
      pendingTriggerReason = nullptr;
      lumiLogf("[LumiBLE] provisioning requested (reason=%s)\n", reason);
      startBleProvisioning(reason, !hasStoredWifi());
    }
    if (!bootCountCleared && millis() > 15000) {
      clearBootCount("stable run 15s");
    }
    updateIndicator(millis());
    lumiBle::poll(); // deferred advertising restart (owner-masked)
    if (!bleStarted) return;

    // Drain the whole queue each iteration so back-to-back app
    // commands (device info, state, scan) are all handled promptly.
    for (;;) {
      std::array<uint8_t, 260> command{};
      size_t commandLength = 0;
      portENTER_CRITICAL(&commandMux);
      if (commandQueueCount > 0) {
        command = pendingCommands[commandQueueHead];
        commandLength = pendingCommandLengths[commandQueueHead];
        commandQueueHead = (commandQueueHead + 1) % COMMAND_QUEUE_DEPTH;
        commandQueueCount--;
      }
      portEXIT_CRITICAL(&commandMux);
      if (commandLength == 0) break;
      handleCommand(command.data(), commandLength);
    }

    const uint32_t now = millis();

    // Keep the scan cache warm during provisioning: start scanning
    // as soon as advertising begins (first loop iterations) and
    // refresh on client connect when the cache is missing or stale.
    // Throttle attempts so a failing scan does not spin.
    pollWifiScan();
    const bool cacheStale = !scanCacheValid || now - scanCacheAt > SCAN_CACHE_MAX_AGE_MS;
    // AI: when re-provisioning an already-connected lamp (touch
    // long-press), a proactive scan pulls the single radio off
    // channel for ~6 s, drops the app WebSocket and dips heap to
    // ~43 KB. Defer scanning until a BLE client actually connects;
    // the cache is warm by the time the app asks for networks.
    const bool deferScanWhileOnline = WLED_CONNECTED &&
        (bleServer == nullptr || bleServer->getConnectedCount() == 0);
    if (!provisionPending && !scanInProgress && cacheStale && !deferScanWhileOnline &&
        (!scanCacheValid || scanRefreshRequested) &&
        now - lastScanAttemptAt > 15000) {
      lastScanAttemptAt = now;
      scanRefreshRequested = false;
      startWifiScan(scanCacheValid ? "client connected" : "provisioning start");
    }

    // Heartbeat while provisioning so a field report of LEDs going
    // dark can be correlated with main-loop liveness: if heartbeats
    // continue past the dark moment the loop is alive and the LED
    // output state changed; if they stop, the loop is blocked.
    // Stops with provisioning (bleStarted false) to avoid log spam.
    if (now - lastHeartbeatAt > 30000) {
      lastHeartbeatAt = now;
      lumiLogf("[LumiBLE] heartbeat uptime=%us heap=%u maxAlloc=%u wifiMode=%d scanComplete=%d cache=%u scanning=%d provisionPending=%d bleClients=%d\n",
                    static_cast<unsigned>(now / 1000),
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    static_cast<unsigned>(ESP.getMaxAllocHeap()),
                    static_cast<int>(WiFi.getMode()),
                    static_cast<int>(WiFi.scanComplete()),
                    static_cast<unsigned>(scanCache.size()),
                    scanInProgress ? 1 : 0,
                    provisionPending ? 1 : 0,
                    bleServer != nullptr ? bleServer->getConnectedCount() : -1);
    }

    if (provisionPending) {
      const int wifiStatus = static_cast<int>(WiFi.status());
      if (wifiStatus != lastProvisionWifiStatus) {
        lastProvisionWifiStatus = wifiStatus;
        lumiLogf("[LumiBLE] provisioning: WiFi.status()=%d\n", wifiStatus);
      }
      if (WLED_CONNECTED) {
        lumiLogf("[LumiBLE] provisioning succeeded, IP %s\n",
                      WiFi.localIP().toString().c_str());
        setCoexPreference(false);
        provisionPending = false;
        wifiBackupValid = false;
        wifiBackup.clear();
        configNeedsWrite = true; // only now persist new credentials
        clearBootCount("provisioning succeeded");
        setError(ERROR_NONE);
        setState(STATE_PROVISIONED);
        showIndicatorResult(0x00FF40);  // green
        lumiBle::setDesired(lumiBle::OWNER_PROVISION, false);
        portENTER_CRITICAL(&commandMux);
        shutdownStartedAt = now;
        shutdownStarted = true;
        portEXIT_CRITICAL(&commandMux);
      } else if (now - provisioningStartedAt > PROVISION_TIMEOUT_MS) {
        lumiLogf("[LumiBLE] provisioning timed out, WiFi.status()=%d\n",
                      static_cast<int>(WiFi.status()));
        setCoexPreference(false);
        provisionPending = false;
        if (wifiBackupValid) { // restore previous working config
          multiWiFi = wifiBackup;
          wifiBackupValid = false;
          wifiBackup.clear();
          forceReconnect = true;
        }
        setError(ERROR_UNABLE_TO_CONNECT);
        setState(STATE_AUTHORIZED);
        showIndicatorResult(0xFF2020);  // red
      }
    }

    // Read-side snapshot under commandMux (disconnect callback and
    // OTA restore write these from other tasks).
    bool shutdownSnapshot;
    uint32_t shutdownAtSnapshot;
    portENTER_CRITICAL(&commandMux);
    shutdownSnapshot = shutdownStarted;
    shutdownAtSnapshot = shutdownStartedAt;
    portEXIT_CRITICAL(&commandMux);
    if (shutdownSnapshot && now - shutdownAtSnapshot > SHUTDOWN_GRACE_MS) {
      stopBleProvisioning();
      return;
    }

    if (!windowNeverExpires && !shutdownSnapshot &&
        bleServer != nullptr &&
        bleServer->getConnectedCount() == 0 &&
        now - bleStartedAt > ADVERTISE_TIMEOUT_MS) {
      lumiLogf("[LumiBLE] provisioning window timed out (reason=%s), closing\n",
                    windowReason);
      stopBleProvisioning();
    }
  }

};

LumiBleProvisionUsermod lumiBleProvision;
REGISTER_USERMOD(lumiBleProvision);

#endif
