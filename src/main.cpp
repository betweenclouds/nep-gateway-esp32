// NEP micro-inverter local gateway for Seeed XIAO ESP32-C6.
//
// The inverter joins the gateway's access point, resolves www.nepviewer.net
// to the gateway, POSTs its 45-byte telemetry packet to /i.php and gets the
// local time back. The gateway forwards the measurements via MQTT (with
// Home Assistant discovery) over the home WiFi.
//
// First boot (or after a reset) runs in setup mode: join the AP and open
// http://192.168.4.1/ to enter WiFi and MQTT credentials.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <esp_task_wdt.h>

#include "NepProtocol.h"
#include "config.h"
#include "dns_hijack.h"
#include "gateway_state.h"
#include "http_gateway.h"
#include "log.h"
#include "mqtt_publisher.h"
#include "settings.h"
#include "time_sync.h"
#include "wifi_manager.h"

GatewayState g_state;

namespace {

const char* kTag = "main";
bool g_otaActive = false;

// Handles the body of POST /i.php. Returns true for a valid packet.
bool onPacket(const uint8_t* body, size_t len) {
  nep::Telemetry t;
  const nep::ParseError err = nep::parse(body, len, t, cfg::kInverterModel);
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

  LOG(kTag, "Serial %s (%s): %.2f W AC, bus %.1f V, %.2f Hz, DC %.2f V / %.2f A (%.1f + %.1f A), %.2f C, "
            "%.1f Wh today, %.2f var, %s / %s / %s, fw %s",
      t.serial_hex, t.model_name, t.ac_power_w, t.bus_voltage_v, t.ac_freq_hz, t.dc_voltage_v, t.dc_current_a,
      t.dc_current_ch1_a, t.dc_current_ch2_a, t.temperature_c, t.daily_energy_wh, t.reactive_power_var, t.status,
      t.error_state, t.operating_mode, t.version);

  mqtt_publisher::publishTelemetry(t, body, len);
  return true;
}

// BOOT button held for kResetButtonHoldMs while the firmware runs -> wipe
// settings and restart in setup mode. (Holding it during power-up would put
// the chip into the ROM bootloader instead, GPIO9 is a strapping pin.)
void pollResetButton() {
  static bool held = false;
  static uint32_t heldSince = 0;
  const bool pressed = digitalRead(cfg::kResetButtonPin) == LOW;
  if (!pressed) {
    if (held) LOG(kTag, "BOOT released early, settings kept");
    held = false;
    return;
  }
  if (!held) {
    held = true;
    heldSince = millis();
    LOG(kTag, "BOOT pressed, keep holding %lu ms to erase settings...",
        static_cast<unsigned long>(cfg::kResetButtonHoldMs));
    return;
  }
  if (millis() - heldSince >= cfg::kResetButtonHoldMs) {
    settings::erase();
    LOG(kTag, "Settings erased, restarting in setup mode");
    delay(200);
    ESP.restart();
  }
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

void setupOta() {
  const Settings& st = settings::get();
  if (st.otaPass[0] == '\0') {
    LOG(kTag, "OTA disabled (no password set)");
    return;
  }
  ArduinoOTA.setHostname("nep-gateway");
  ArduinoOTA.setPassword(st.otaPass);
  ArduinoOTA.onStart([]() {
    LOG(kTag, "OTA update started");
    esp_task_wdt_delete(nullptr);
  });
  ArduinoOTA.onEnd([]() { LOG(kTag, "OTA update finished"); });
  ArduinoOTA.onError([](ota_error_t e) { LOG(kTag, "OTA error %u", static_cast<unsigned>(e)); });
  ArduinoOTA.begin();
  g_otaActive = true;
  LOG(kTag, "OTA enabled (hostname nep-gateway)");
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  LOG(kTag, "NEP gateway %s (built %s) on %s, Arduino core %s", FIRMWARE_VERSION, FIRMWARE_BUILD,
      ESP.getChipModel(), ESP_ARDUINO_VERSION_STR);

  settings::begin();
  pinMode(cfg::kResetButtonPin, INPUT_PULLUP);
  setupWatchdog();
  wifi_manager::begin();
  dns_hijack::begin(wifi_manager::apIp());
  http_gateway::begin(onPacket);
  if (settings::configured()) {
    mqtt_publisher::begin();
    setupOta();
  } else {
    LOG(kTag, "SETUP MODE: join AP '%s' and open http://%s/", settings::get().apSsid,
        wifi_manager::apIp().toString().c_str());
    LOGV(kTag, "AP password: %s", settings::get().apPass);
  }
  LOG(kTag, "Setup complete");
}

void loop() {
  esp_task_wdt_reset();
  pollResetButton();

  if (g_state.restartAtMillis != 0 && static_cast<int32_t>(millis() - g_state.restartAtMillis) >= 0) {
    LOG(kTag, "Restarting to apply new settings");
    delay(100);
    ESP.restart();
  }

  wifi_manager::loop();
  if (wifi_manager::takeStaGotIpFlag()) {
    // Without a broker the WiFi connection alone proves the settings.
    if (settings::get().mqttHost[0] == '\0') settings::markProvisioned();
    time_sync::start();
    if (g_otaActive) {
      ArduinoOTA.end();
      ArduinoOTA.begin();
    }
  }
  http_gateway::loop();
  mqtt_publisher::loop();
  g_state.mqttConnected = mqtt_publisher::connected();
  if (g_state.mqttConnected && settings::setupAllowed()) settings::markProvisioned();
  if (g_otaActive) ArduinoOTA.handle();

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
    wifi_manager::ApClient clients[cfg::kApMaxClients];
    const size_t nClients = wifi_manager::apClients(clients, cfg::kApMaxClients);
    char apInfo[64] = "0";
    if (nClients > 0) {
      snprintf(apInfo, sizeof(apInfo), "%u (first %s at %d dBm)", static_cast<unsigned>(nClients), clients[0].mac,
               clients[0].rssi);
    }
    LOG(kTag, "Heartbeat: %s, STA %s (%s, %d dBm), MQTT %s, time %s, AP clients %s, packets %lu ok / %lu bad, heap %u",
        settings::configured() ? "running" : "SETUP MODE", wifi_manager::staConnected() ? "up" : "down",
        WiFi.localIP().toString().c_str(), wifi_manager::staConnected() ? WiFi.RSSI() : 0,
        g_state.mqttConnected ? "up" : "down", time_sync::isSynced() ? "synced" : "unsynced",
        apInfo, static_cast<unsigned long>(g_state.validPackets),
        static_cast<unsigned long>(g_state.invalidPackets), static_cast<unsigned>(ESP.getFreeHeap()));
  }
  delay(1);
}
