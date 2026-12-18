// NEP micro-inverter local gateway for Seeed XIAO ESP32-C6.
//
// The inverter joins the gateway's access point, resolves www.nepviewer.net
// to the gateway, POSTs its 45-byte telemetry packet to /i.php and gets the
// local time back. The gateway forwards the measurements via MQTT (with
// Home Assistant discovery) over the home WiFi.
#include <Arduino.h>
#include <esp_task_wdt.h>

#include "secrets.h"  // defines OTA_ENABLED, must precede the conditional include

#ifdef OTA_ENABLED
#include <ArduinoOTA.h>
#endif

#include "NepProtocol.h"
#include "config.h"
#include "dns_hijack.h"
#include "gateway_state.h"
#include "http_gateway.h"
#include "log.h"
#include "mqtt_publisher.h"
#include "time_sync.h"
#include "wifi_manager.h"

GatewayState g_state;

namespace {

const char* kTag = "main";

// Handles the body of POST /i.php. Returns true for a valid packet.
bool onPacket(const uint8_t* body, size_t len) {
  nep::Telemetry t;
  const nep::ParseError err = nep::parse(body, len, t);
  if (err != nep::ParseError::None) {
    ++g_state.invalidPackets;
    LOG(kTag, "Invalid packet (%u bytes): %s", static_cast<unsigned>(len), nep::parseErrorName(err));
    mqtt_publisher::publishInvalid(body, len);
    return false;
  }

  ++g_state.validPackets;
  g_state.haveTelemetry = true;
  g_state.last = t;
  g_state.lastPacketTime = time(nullptr);
  g_state.lastPacketMillis = millis();
  bytesToHex(body, len, g_state.lastRawHex, sizeof(g_state.lastRawHex));

  LOG(kTag, "Serial %s: %.2f W AC, %.2f V, %.2f Hz, DC %.2f V / %.2f A (%.2f W), eff %.1f %%, %.2f C, "
            "%.1f Wh today, %.2f var, %s / %s / %s, fw %s",
      t.serial_hex, t.ac_power_w, t.ac_voltage_v, t.ac_freq_hz, t.dc_voltage_v, t.dc_current_a, t.dc_power_w,
      t.efficiency_percent, t.temperature_c, t.daily_energy_wh, t.reactive_power_var, t.status, t.error_state,
      t.operating_mode, t.version);

  mqtt_publisher::publishTelemetry(t, body, len);
  return true;
}

void setupWatchdog() {
  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = cfg::kWatchdogTimeoutS * 1000;
  wdt.idle_core_mask = 0;
  wdt.trigger_panic = true;
  // Arduino core initialises the TWDT at boot; reconfigure it, or init if not.
  esp_err_t err = esp_task_wdt_reconfigure(&wdt);
  if (err != ESP_OK) err = esp_task_wdt_init(&wdt);
  if (err != ESP_OK) {
    LOG(kTag, "Task watchdog setup failed: %d", static_cast<int>(err));
    return;
  }
  esp_task_wdt_add(nullptr);  // watch the Arduino loop task
  LOG(kTag, "Task watchdog armed (%lu s)", static_cast<unsigned long>(cfg::kWatchdogTimeoutS));
}

#ifdef OTA_ENABLED
void setupOta() {
  ArduinoOTA.setHostname("nep-gateway");
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() {
    LOG(kTag, "OTA update started");
    esp_task_wdt_delete(nullptr);
  });
  ArduinoOTA.onEnd([]() { LOG(kTag, "OTA update finished"); });
  ArduinoOTA.onError([](ota_error_t e) { LOG(kTag, "OTA error %u", static_cast<unsigned>(e)); });
  ArduinoOTA.begin();
  LOG(kTag, "OTA enabled (hostname nep-gateway)");
}
#endif

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  LOG(kTag, "NEP gateway starting on %s, Arduino core %s", ESP.getChipModel(), ESP_ARDUINO_VERSION_STR);

  setupWatchdog();
  wifi_manager::begin();
  dns_hijack::begin(wifi_manager::apIp());
  http_gateway::begin(onPacket);
  mqtt_publisher::begin();
#ifdef OTA_ENABLED
  setupOta();
#endif
  LOG(kTag, "Setup complete");
}

void loop() {
  esp_task_wdt_reset();

  wifi_manager::loop();
  if (wifi_manager::takeStaGotIpFlag()) {
    time_sync::start();
#ifdef OTA_ENABLED
    ArduinoOTA.end();
    ArduinoOTA.begin();
#endif
  }
  dns_hijack::loop();
  http_gateway::loop();
  mqtt_publisher::loop();
  g_state.mqttConnected = mqtt_publisher::connected();
#ifdef OTA_ENABLED
  ArduinoOTA.handle();
#endif

  static uint32_t lastTimeLog = 0;
  static bool timeWasSynced = false;
  if (!timeWasSynced && time_sync::isSynced()) {
    timeWasSynced = true;
    char now[24];
    time_sync::formatHuman(time(nullptr), now, sizeof(now));
    LOG(kTag, "Time synced: %s", now);
  }
  if (millis() - lastTimeLog > 60000UL) {
    lastTimeLog = millis();
    LOG(kTag, "Heartbeat: STA %s, MQTT %s, time %s, AP clients %d, packets %lu ok / %lu bad, heap %u",
        wifi_manager::staConnected() ? "up" : "down", g_state.mqttConnected ? "up" : "down",
        time_sync::isSynced() ? "synced" : "unsynced", WiFi.softAPgetStationNum(),
        static_cast<unsigned long>(g_state.validPackets), static_cast<unsigned long>(g_state.invalidPackets),
        static_cast<unsigned>(ESP.getFreeHeap()));
  }
  delay(1);
}
