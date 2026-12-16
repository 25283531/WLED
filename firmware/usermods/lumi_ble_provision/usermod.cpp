#include "wled.h"

#if defined(LUMI_BLE_PROVISIONING) && defined(ARDUINO_ARCH_ESP32)

#include <NimBLEDevice.h>
#if defined(ARDUINO_ARCH_ESP32)
#include "esp_coexist.h"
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
bool provisionPending = false;
bool shutdownStarted = false;
uint8_t currentState = STATE_AUTHORIZED;
uint8_t currentError = ERROR_NONE;
uint32_t bleStartedAt = 0;
uint32_t provisioningStartedAt = 0;
uint32_t shutdownStartedAt = 0;
int lastProvisionWifiStatus = -1;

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
    Serial.printf("[LumiBLE] scan: switching WIFI_AP -> WIFI_AP_STA\n");
    WiFi.mode(WIFI_AP_STA);
  } else if (mode == WIFI_MODE_NULL) {
    Serial.printf("[LumiBLE] scan: switching WIFI_MODE_NULL -> WIFI_STA\n");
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

void handleWifiScan() {
  const int16_t count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING) {
    Serial.printf("[LumiBLE] scan still running, returning empty result\n");
    sendRpcResult(CMD_GET_WIFI_NETWORKS);
    return;
  }
  if (count == WIFI_SCAN_FAILED) {
    setCoexPreference(true);
    ensureStaInterfaceForScan();
    const int16_t started = WiFi.scanNetworks(true);
    Serial.printf("[LumiBLE] scan started (mode=%d, result=%d)\n",
                  static_cast<int>(WiFi.getMode()), static_cast<int>(started));
    sendRpcResult(CMD_GET_WIFI_NETWORKS);
    return;
  }
  Serial.printf("[LumiBLE] scan complete: %d network(s) found\n", static_cast<int>(count));

  std::vector<WifiCandidate> candidates;
  candidates.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.length() == 0 || ssid.length() > 32) continue;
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

  std::vector<uint8_t> payload;
  std::vector<std::string> emitted;
  for (const auto& candidate : candidates) {
    if (std::find(emitted.begin(), emitted.end(), candidate.ssid) != emitted.end()) continue;
    if (emitted.size() >= MAX_WIFI_RESULTS) break;

    const size_t entryLength = 1 + candidate.ssid.size() + 2;
    if (payload.size() + entryLength > 228) break;
    payload.push_back(static_cast<uint8_t>(candidate.ssid.size()));
    payload.insert(payload.end(), candidate.ssid.begin(), candidate.ssid.end());
    payload.push_back(static_cast<uint8_t>(static_cast<int8_t>(candidate.rssi)));
    payload.push_back(candidate.auth);
    emitted.push_back(candidate.ssid);
  }
  sendRpcResult(CMD_GET_WIFI_NETWORKS, payload);
}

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

  if (multiWiFi.empty()) multiWiFi.emplace_back();
  multiWiFi.resize(1);
  strlcpy(multiWiFi[0].clientSSID, ssid.c_str(), sizeof(multiWiFi[0].clientSSID));
  strlcpy(multiWiFi[0].clientPass, password.c_str(), sizeof(multiWiFi[0].clientPass));
  memset(multiWiFi[0].bssid, 0, sizeof(multiWiFi[0].bssid));
  multiWiFi[0].staticIP = (uint32_t)0U;
  multiWiFi[0].staticGW = (uint32_t)0U;
  multiWiFi[0].staticSN = (uint32_t)0x00FFFFFF;

  Serial.printf("[LumiBLE] provisioning credentials received for SSID \"%s\"\n", ssid.c_str());
  setCoexPreference(true);
  lastProvisionWifiStatus = -1;
  configNeedsWrite = true;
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
    Serial.printf("[LumiBLE] command rejected: bad header (len=%u)\n",
                  static_cast<unsigned>(length));
    setError(ERROR_BAD_COMMAND);
    return;
  }
  if (packet[7] != PACKET_RPC_COMMAND) {
    Serial.printf("[LumiBLE] command rejected: packet type 0x%02x is not RPC command\n",
                  packet[7]);
    setError(ERROR_BAD_COMMAND);
    return;
  }

  const uint8_t packetPayloadLength = packet[8];
  if (length < static_cast<size_t>(10 + packetPayloadLength)) {
    Serial.printf("[LumiBLE] command rejected: truncated packet (len=%u, payload=%u)\n",
                  static_cast<unsigned>(length), packetPayloadLength);
    setError(ERROR_BAD_COMMAND);
    return;
  }
  uint8_t checksum = 0;
  for (size_t i = 6; i < static_cast<size_t>(9 + packetPayloadLength); ++i) checksum += packet[i];
  if (checksum != packet[9 + packetPayloadLength]) {
    Serial.printf("[LumiBLE] command rejected: bad checksum\n");
    setError(ERROR_BAD_CHECKSUM);
    return;
  }
  if (packetPayloadLength < 2 || length < static_cast<size_t>(10 + packetPayloadLength)) {
    Serial.printf("[LumiBLE] command rejected: payload too short (%u)\n",
                  packetPayloadLength);
    setError(ERROR_BAD_COMMAND);
    return;
  }

  const uint8_t command = packet[9];
  const uint8_t commandDataLength = packet[10];
  Serial.printf("[LumiBLE] command 0x%02x received (data len=%u)\n",
                command, commandDataLength);
  if (commandDataLength > packetPayloadLength - 2) {
    Serial.printf("[LumiBLE] command rejected: data length overruns payload\n");
    setError(ERROR_BAD_COMMAND);
    return;
  }
  const std::vector<uint8_t> commandData(packet + 11, packet + 11 + commandDataLength);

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
      Serial.printf("[LumiBLE] command rejected: unknown command 0x%02x\n", command);
      setError(ERROR_UNKNOWN_COMMAND);
      break;
  }
}

class ProvisionCharacteristicCallbacks : public NimBLECharacteristicCallbacks {
 public:
  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo&) override {
    const NimBLEAttValue value = characteristic->getValue();
    const size_t length = std::min<size_t>(value.size(), pendingCommands[0].size());
    Serial.printf("[LumiBLE] characteristic write received (len=%u)\n",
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

  void onSubscribe(NimBLECharacteristic* characteristic, NimBLEConnInfo&, uint16_t) override {
    characteristic->notify();
  }
};

class ProvisionServerCallbacks : public NimBLEServerCallbacks {
 public:
  void onConnect(NimBLEServer* server, NimBLEConnInfo& connInfo) override {
    Serial.printf("[LumiBLE] BLE client connected\n");
    server->updateConnParams(connInfo.getConnHandle(), 24, 48, 0, 180);
    setState(provisionPending ? STATE_PROVISIONING : currentState);
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    Serial.printf("[LumiBLE] BLE client disconnected (reason=%d)\n", reason);
    if (currentState == STATE_PROVISIONED && !shutdownStarted) {
      shutdownStarted = true;
      shutdownStartedAt = millis();
    } else if (!shutdownStarted && bleStarted) {
      // NimBLE stops advertising while a client is connected and
      // does not resume on disconnect; without this the lamp is
      // undiscoverable after the first app session ends.
      Serial.printf("[LumiBLE] restarting BLE advertising\n");
      NimBLEDevice::getAdvertising()->start();
    }
  }
};

ProvisionCharacteristicCallbacks characteristicCallbacks;
ProvisionServerCallbacks serverCallbacks;

void startBleProvisioning() {
  if (bleStarted || hasStoredWifi()) return;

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
  Serial.printf("[LumiBLE] WiFi TX power set to 19.5 dBm for provisioning\n");
  // The fallback AP page and STA scan/connect share one radio with
  // BLE advertising; prefer Wi-Fi for the whole provisioning window
  // so web transfers do not collapse while BLE is advertising.
  setCoexPreference(true);

  if (!NimBLEDevice::init(deviceName.c_str())) return;
  NimBLEDevice::setMTU(247);
  bleServer = NimBLEDevice::createServer();
  bleServer->setCallbacks(&serverCallbacks);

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
  advertising->addServiceUUID(IMPROV_SERVICE_UUID);
  advertising->enableScanResponse(true);
  advertising->setMinInterval(0x100);  // 160 ms
  advertising->setMaxInterval(0x140);  // 200 ms
  advertising->start();

  bleStarted = true;
  bleStartedAt = millis();
  Serial.printf("[LumiBLE] BLE provisioning advertising as %s\n", deviceName.c_str());
}

void stopBleProvisioning() {
  if (!bleStarted) return;
  Serial.printf("[LumiBLE] stopping BLE provisioning (advertising off)\n");
  setCoexPreference(false);
  NimBLEDevice::stopAdvertising();
  // Do NOT call NimBLEDevice::deinit(true) here: on ESP32-C3 with
  // NimBLE-Arduino 2.6.0 it deletes the server and crashes with a
  // null dereference in NimBLEServer::~NimBLEServer() (decoded from
  // a field crash: MTVAL=0x1c, RA in ~NimBLEServer, called from
  // LumiBleProvisionUsermod::loop()). Provisioning runs once per
  // boot, so keep the BLE stack initialized but not advertising;
  // the objects stay alive so late callbacks remain safe.
  bleStarted = false;
  bleServer = nullptr;
  stateCharacteristic = nullptr;
  errorCharacteristic = nullptr;
  resultCharacteristic = nullptr;
}

}  // namespace

class LumiBleProvisionUsermod : public Usermod {
 public:
  void setup() override {
    startBleProvisioning();
  }

  void loop() override {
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
    if (provisionPending) {
      const int wifiStatus = static_cast<int>(WiFi.status());
      if (wifiStatus != lastProvisionWifiStatus) {
        lastProvisionWifiStatus = wifiStatus;
        Serial.printf("[LumiBLE] provisioning: WiFi.status()=%d\n", wifiStatus);
      }
      if (WLED_CONNECTED) {
        Serial.printf("[LumiBLE] provisioning succeeded, IP %s\n",
                      WiFi.localIP().toString().c_str());
        setCoexPreference(false);
        provisionPending = false;
        setError(ERROR_NONE);
        setState(STATE_PROVISIONED);
        NimBLEDevice::stopAdvertising();
        shutdownStarted = true;
        shutdownStartedAt = now;
      } else if (now - provisioningStartedAt > PROVISION_TIMEOUT_MS) {
        Serial.printf("[LumiBLE] provisioning timed out, WiFi.status()=%d\n",
                      static_cast<int>(WiFi.status()));
        setCoexPreference(false);
        provisionPending = false;
        setError(ERROR_UNABLE_TO_CONNECT);
        setState(STATE_AUTHORIZED);
      }
    }

    if (shutdownStarted && now - shutdownStartedAt > SHUTDOWN_GRACE_MS) {
      stopBleProvisioning();
      return;
    }

    if (!shutdownStarted &&
        bleServer != nullptr &&
        bleServer->getConnectedCount() == 0 &&
        now - bleStartedAt > ADVERTISE_TIMEOUT_MS) {
      DEBUG_PRINTLN(F("LumiIsle BLE provisioning window expired"));
      stopBleProvisioning();
    }
  }

};

LumiBleProvisionUsermod lumiBleProvision;
REGISTER_USERMOD(lumiBleProvision);

#endif
