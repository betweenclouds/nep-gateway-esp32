#include "mqtt_publisher.h"

#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <math.h>

#include "config.h"
#include "gateway_state.h"
#include "log.h"
#include "settings.h"
#include "wifi_manager.h"

namespace mqtt_publisher {

namespace {

const char* kTag = "mqtt";

WiFiClient g_net;
PubSubClient g_client(g_net);
char g_clientId[32];
uint32_t g_lastAttempt = 0;
bool g_wasConnected = false;

// Serial numbers for which discovery has been published this session.
uint32_t g_knownSerials[cfg::kMaxKnownSerials];
size_t g_knownCount = 0;

// Last valid measurement; g_pending marks it as not yet delivered (offline).
nep::Telemetry g_lastTelemetry;
uint8_t g_lastRaw[nep::kPacketSize];
size_t g_lastRawLen = 0;
bool g_pending = false;
// After discovery for a new serial, HA needs a moment to create the entities
// and subscribe; the telemetry sent right after is lost (not retained). Resend
// it once a few seconds later.
unsigned long g_resendAtMillis = 0;
constexpr unsigned long kResendAfterDiscoveryMs = 5000;
// True once the inverter has been silent for cfg::kInverterSilentAfterMs and
// the offline telemetry has been published; cleared by the next packet.
bool g_inverterOffline = false;

bool inverterSilent() {
  return g_state.haveTelemetry && millis() - g_state.lastPacketMillis > cfg::kInverterSilentAfterMs;
}

void scheduleResend() {
  if (!g_state.haveTelemetry) return;
  g_resendAtMillis = millis() + kResendAfterDiscoveryMs;
}

struct SensorDef {
  const char* id;
  const char* name;
  const char* deviceClass;   // nullptr = none
  const char* unit;          // nullptr = none
  const char* key;
  const char* stateClass;    // nullptr = none
  const char* const* options;  // enum options or nullptr
  bool dualOnly;               // only published for dual-input models
};

const SensorDef kSensors[] = {
    {"ac_power", "AC Output Power", "power", "W", "ac_power_w", "measurement", nullptr, false},
    {"bus_voltage", "Internal Bus Voltage", "voltage", "V", "bus_voltage_v", "measurement", nullptr, false},
    {"ac_freq", "AC Grid Frequency", "frequency", "Hz", "ac_freq_hz", "measurement", nullptr, false},
    {"dc_voltage", "DC PV Voltage", "voltage", "V", "dc_voltage_v", "measurement", nullptr, false},
    {"dc_current", "DC PV Current", "current", "A", "dc_current_a", "measurement", nullptr, false},
    {"dc_current_1", "DC Current Input 1", "current", "A", "dc_current_1_a", "measurement", nullptr, true},
    {"dc_current_2", "DC Current Input 2", "current", "A", "dc_current_2_a", "measurement", nullptr, true},
    {"dc_power", "DC PV Power", "power", "W", "dc_power_w", "measurement", nullptr, false},
    {"efficiency", "Inverter Efficiency", nullptr, "%", "efficiency_percent", "measurement", nullptr, false},
    {"temperature", "DSP Temperature", "temperature", "°C", "temperature_c", "measurement", nullptr, false},
    {"daily_energy", "Daily Energy", "energy", "Wh", "daily_energy_wh", "total_increasing", nullptr, false},
    {"reactive_power", "Reactive Power", "reactive_power", "var", "reactive_power_var", "measurement", nullptr, false},
    {"error_state", "Error State", "enum", nullptr, "error_state", nullptr, nep::kErrorStateOptions, false},
    {"operating_mode", "Operating Mode", "enum", nullptr, "operating_mode", nullptr, nep::kOperatingModeOptions, false},
};

double round2(float v) { return static_cast<double>(roundf(v * 100.0f)) / 100.0; }

bool publishRaw(const char* topic, const char* payload, bool retained) {
  const bool ok = g_client.publish(topic, payload, retained);
  if (!ok) {
    LOG(kTag, "publish to %s failed (%u bytes, buffer %u)", topic, static_cast<unsigned>(strlen(payload)),
        static_cast<unsigned>(cfg::kMqttBufferSize));
  }
  return ok;
}

bool isKnownSerial(uint32_t serial) {
  for (size_t i = 0; i < g_knownCount; ++i) {
    if (g_knownSerials[i] == serial) return true;
  }
  return false;
}

void rememberSerial(uint32_t serial) {
  if (isKnownSerial(serial)) return;
  if (g_knownCount < cfg::kMaxKnownSerials) {
    g_knownSerials[g_knownCount++] = serial;
  } else {
    g_knownSerials[g_knownCount - 1] = serial;  // overwrite the newest slot
  }
}

void forgetSerials() { g_knownCount = 0; }

void publishDiscovery(const nep::Telemetry& t) {
  char deviceId[32];
  char stateTopic[48];
  snprintf(deviceId, sizeof(deviceId), "nep_bdm_%s", t.serial_hex);
  snprintf(stateTopic, sizeof(stateTopic), "%s%s", cfg::kMqttTelemetryPrefix, t.serial_hex);

  const bool dual = t.model == nep::Model::DualInput;
  size_t ok = 0;
  size_t wanted = 0;
  for (const SensorDef& s : kSensors) {
    if (s.dualOnly && !dual) continue;
    ++wanted;
    JsonDocument doc;
    doc["name"] = s.name;
    doc["state_topic"] = stateTopic;
    char tmpl[64];
    snprintf(tmpl, sizeof(tmpl), "{{ value_json.%s }}", s.key);
    doc["value_template"] = tmpl;
    char uid[48];
    snprintf(uid, sizeof(uid), "nep_%s_%s", t.serial_hex, s.id);
    doc["unique_id"] = uid;
    doc["availability_topic"] = cfg::kMqttStatusTopic;
    if (s.deviceClass != nullptr) doc["device_class"] = s.deviceClass;
    if (s.unit != nullptr) doc["unit_of_measurement"] = s.unit;
    if (s.stateClass != nullptr) doc["state_class"] = s.stateClass;
    if (s.options != nullptr) {
      JsonArray opts = doc["options"].to<JsonArray>();
      for (const char* const* o = s.options; *o != nullptr; ++o) opts.add(*o);
    }
    JsonObject dev = doc["device"].to<JsonObject>();
    JsonArray ids = dev["identifiers"].to<JsonArray>();
    ids.add(deviceId);
    char devName[40];
    snprintf(devName, sizeof(devName), "NEP BDM (%s)", t.serial_hex);
    dev["name"] = devName;
    dev["manufacturer"] = "Northern Electric Power (NEP)";
    dev["model"] = t.model_name;
    dev["sw_version"] = t.version;

    char topic[96];
    snprintf(topic, sizeof(topic), "%s/sensor/nep_%s/%s/config", cfg::kHaDiscoveryPrefix, t.serial_hex, s.id);
    char payload[768];
    const size_t len = serializeJson(doc, payload, sizeof(payload));
    if (len >= sizeof(payload) - 1) {
      LOG(kTag, "discovery payload for %s truncated", s.id);
      continue;
    }
    if (publishRaw(topic, payload, true)) ++ok;
  }

  // Connectivity binary sensor: on while packets arrive, off after
  // cfg::kInverterSilentAfterMs of silence (night).
  ++wanted;
  {
    JsonDocument doc;
    doc["name"] = "Inverter Online";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ 'ON' if value_json.online else 'OFF' }}";
    char uid[48];
    snprintf(uid, sizeof(uid), "nep_%s_online", t.serial_hex);
    doc["unique_id"] = uid;
    doc["availability_topic"] = cfg::kMqttStatusTopic;
    doc["device_class"] = "connectivity";
    doc["entity_category"] = "diagnostic";
    JsonObject dev = doc["device"].to<JsonObject>();
    JsonArray ids = dev["identifiers"].to<JsonArray>();
    ids.add(deviceId);
    char topic[96];
    snprintf(topic, sizeof(topic), "%s/binary_sensor/nep_%s/online/config", cfg::kHaDiscoveryPrefix, t.serial_hex);
    char payload[384];
    serializeJson(doc, payload, sizeof(payload));
    if (publishRaw(topic, payload, true)) ++ok;
  }
  LOG(kTag, "Published HA discovery for serial %s (%u/%u entities)", t.serial_hex, static_cast<unsigned>(ok),
      static_cast<unsigned>(wanted));
  rememberSerial(t.serial);
}

// offline = the inverter has been silent: live values become 0, values that
// have no meaningful "zero" (voltages, frequency, temperature, operating
// mode) become null, which HA shows as unknown. The daily energy keeps its last value so the
// day's total stays visible and total_increasing statistics are not reset.
void publishJson(const nep::Telemetry& t, bool offline) {
  JsonDocument doc;
  doc["online"] = !offline;
  if (offline) {
    doc["ac_power_w"] = 0;
    doc["bus_voltage_v"] = nullptr;
    doc["ac_freq_hz"] = nullptr;
    doc["dc_voltage_v"] = 0;
    doc["dc_current_a"] = 0;
    if (t.model == nep::Model::DualInput) {
      doc["dc_current_1_a"] = 0;
      doc["dc_current_2_a"] = 0;
    }
    doc["dc_power_w"] = 0;
    doc["efficiency_percent"] = 0;
    doc["temperature_c"] = nullptr;
    doc["daily_energy_wh"] = round2(t.daily_energy_wh);
    doc["reactive_power_var"] = 0;
    doc["status"] = t.status;
    doc["error_state"] = t.error_state;
    doc["operating_mode"] = nullptr;  // unknown in HA, greys out the tile like the temperature
  } else {
    doc["ac_power_w"] = round2(t.ac_power_w);
    doc["bus_voltage_v"] = round2(t.bus_voltage_v);
    doc["ac_freq_hz"] = round2(t.ac_freq_hz);
    doc["dc_voltage_v"] = round2(t.dc_voltage_v);
    doc["dc_current_a"] = round2(t.dc_current_a);
    if (t.model == nep::Model::DualInput) {
      doc["dc_current_1_a"] = round2(t.dc_current_ch1_a);
      doc["dc_current_2_a"] = round2(t.dc_current_ch2_a);
    }
    doc["dc_power_w"] = round2(t.dc_power_w);
    doc["efficiency_percent"] = round2(t.efficiency_percent);
    doc["temperature_c"] = round2(t.temperature_c);
    doc["daily_energy_wh"] = round2(t.daily_energy_wh);
    doc["reactive_power_var"] = round2(t.reactive_power_var);
    doc["status"] = t.status;
    doc["error_state"] = t.error_state;
    doc["operating_mode"] = t.operating_mode;
  }
  doc["version"] = t.version;
  doc["model"] = t.model_name;
  doc["gateway_id"] = t.gateway_id_hex;

  char payload[640];
  serializeJson(doc, payload, sizeof(payload));
  char topic[48];
  snprintf(topic, sizeof(topic), "%s%s", cfg::kMqttTelemetryPrefix, t.serial_hex);
  if (publishRaw(topic, payload, false)) {
    LOG(kTag, "Telemetry -> %s: %s", topic, payload);
  }
}

void sendTelemetry(const nep::Telemetry& t, const uint8_t* raw, size_t rawLen) {
  if (!isKnownSerial(t.serial)) {
    publishDiscovery(t);
    scheduleResend();
  }
  publishJson(t, false);

  char topic[48];
  char hex[2 * nep::kPacketSize + 1];
  bytesToHex(raw, rawLen > nep::kPacketSize ? nep::kPacketSize : rawLen, hex, sizeof(hex));
  snprintf(topic, sizeof(topic), "%s%s", cfg::kMqttRawPrefix, t.serial_hex);
  publishRaw(topic, hex, false);
}

void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  if (strcmp(topic, cfg::kHaStatusTopic) != 0) return;
  if (len == 6 && memcmp(payload, "online", 6) == 0) {
    LOG(kTag, "Home Assistant came online, discovery will be re-sent");
    forgetSerials();
    if (g_lastTelemetry.serial != 0) {
      publishDiscovery(g_lastTelemetry);
      scheduleResend();
    }
  }
}

void onConnected() {
  LOG(kTag, "Connected to %s:%u as %s", settings::get().mqttHost, static_cast<unsigned>(settings::get().mqttPort), g_clientId);
  g_client.publish(cfg::kMqttStatusTopic, "online", true);
  g_client.publish(cfg::kMqttVersionTopic, FIRMWARE_VERSION " (" FIRMWARE_BUILD ")", true);
  g_client.subscribe(cfg::kHaStatusTopic);
  forgetSerials();  // re-announce after every reconnect
  if (g_pending) {
    g_pending = false;
    if (inverterSilent()) {
      LOG(kTag, "Buffered measurement is too old, not flushed");  // loop() publishes the offline telemetry
    } else {
      LOG(kTag, "Flushing buffered measurement");
      sendTelemetry(g_lastTelemetry, g_lastRaw, g_lastRawLen);
    }
  }
}

void tryConnect() {
  const uint32_t now = millis();
  if (now - g_lastAttempt < cfg::kMqttReconnectIntervalMs) return;
  g_lastAttempt = now;
  const Settings& st = settings::get();
  LOG(kTag, "Connecting to %s:%u...", st.mqttHost, static_cast<unsigned>(st.mqttPort));
  // Last will: mark the gateway offline when the connection drops.
  const char* user = st.mqttUser[0] ? st.mqttUser : nullptr;
  const char* pass = st.mqttUser[0] ? st.mqttPass : nullptr;
  if (g_client.connect(g_clientId, user, pass, cfg::kMqttStatusTopic, 1, true, "offline")) {
    onConnected();
  } else {
    LOG(kTag, "Connect failed, state %d", g_client.state());
  }
}

}  // namespace

void begin() {
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(g_clientId, sizeof(g_clientId), "%s%02x%02x%02x", cfg::kMqttClientIdPrefix, mac[3], mac[4], mac[5]);
  const Settings& st = settings::get();
  // PubSubClient keeps the host pointer; settings::get() is static storage.
  g_client.setServer(st.mqttHost, st.mqttPort);
  g_client.setBufferSize(cfg::kMqttBufferSize);
  g_client.setKeepAlive(30);
  g_client.setSocketTimeout(2);  // seconds
  g_client.setCallback(onMessage);
  g_net.setTimeout(2000);        // milliseconds (TCP connect)
  if (st.mqttHost[0] == '\0') {
    LOG(kTag, "No MQTT broker configured, publishing disabled");
  } else {
    LOG(kTag, "Client id %s, broker %s:%u", g_clientId, st.mqttHost, static_cast<unsigned>(st.mqttPort));
  }
}

void loop() {
  if (settings::get().mqttHost[0] == '\0') return;
  const bool up = g_client.connected();
  if (g_wasConnected && !up) LOG(kTag, "Connection lost, state %d", g_client.state());
  g_wasConnected = up;
  if (up) {
    g_client.loop();
    if (g_resendAtMillis != 0 && static_cast<long>(millis() - g_resendAtMillis) >= 0) {
      g_resendAtMillis = 0;
      // Values older than the silence timeout are not repeated as live data.
      if (inverterSilent()) g_inverterOffline = true;
      LOG(kTag, "Resending %s telemetry after discovery", g_inverterOffline ? "offline" : "last");
      publishJson(g_lastTelemetry, g_inverterOffline);
    }
    if (!g_inverterOffline && inverterSilent()) {
      g_inverterOffline = true;
      LOG(kTag, "No packet from inverter %s for %lu min, publishing offline telemetry", g_lastTelemetry.serial_hex,
          static_cast<unsigned long>((millis() - g_state.lastPacketMillis) / 60000UL));
      publishJson(g_lastTelemetry, true);
    }
  } else if (wifi_manager::staConnected()) {
    tryConnect();
    g_wasConnected = g_client.connected();
  }
}

bool connected() { return g_client.connected(); }

const char* stateText() {
  if (settings::get().mqttHost[0] == '\0') return "not configured";
  if (!wifi_manager::staConnected()) return "waiting for WiFi";
  switch (g_client.state()) {
    case MQTT_CONNECTION_TIMEOUT: return "connection timeout";
    case MQTT_CONNECTION_LOST: return "connection lost";
    case MQTT_CONNECT_FAILED: return "connect failed (broker unreachable?)";
    case MQTT_DISCONNECTED: return "disconnected";
    case MQTT_CONNECTED: return "connected";
    case MQTT_CONNECT_BAD_PROTOCOL: return "bad protocol";
    case MQTT_CONNECT_BAD_CLIENT_ID: return "bad client id";
    case MQTT_CONNECT_UNAVAILABLE: return "broker unavailable";
    case MQTT_CONNECT_BAD_CREDENTIALS: return "bad credentials";
    case MQTT_CONNECT_UNAUTHORIZED: return "unauthorized (check user/password)";
    default: return "unknown";
  }
}

void publishTelemetry(const nep::Telemetry& t, const uint8_t* raw, size_t rawLen) {
  if (g_inverterOffline) LOG(kTag, "Inverter %s is back", t.serial_hex);
  g_inverterOffline = false;
  g_lastTelemetry = t;
  g_lastRawLen = rawLen > nep::kPacketSize ? nep::kPacketSize : rawLen;
  memcpy(g_lastRaw, raw, g_lastRawLen);
  if (!g_client.connected()) {
    g_pending = true;
    LOG(kTag, "Offline, measurement buffered");
    return;
  }
  sendTelemetry(t, raw, rawLen);
}

void publishInvalid(const uint8_t* raw, size_t rawLen) {
  if (!g_client.connected()) return;
  constexpr size_t kMaxBytes = 256;  // keeps the hex payload within the MQTT buffer
  char hex[2 * kMaxBytes + 1];
  bytesToHex(raw, rawLen > kMaxBytes ? kMaxBytes : rawLen, hex, sizeof(hex));
  publishRaw(cfg::kMqttRawInvalidTopic, hex, false);
}

}  // namespace mqtt_publisher
