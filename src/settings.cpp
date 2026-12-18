#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_mac.h>

#include "config.h"
#include "log.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif
// Optional factory defaults from secrets.h; empty when the file is absent.
#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASS
#define WIFI_STA_PASS ""
#endif
#ifndef WIFI_AP_SSID
#define WIFI_AP_SSID ""
#endif
#ifndef WIFI_AP_PASS
#define WIFI_AP_PASS ""
#endif
#ifndef MQTT_HOST
#define MQTT_HOST ""
#endif
#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif
#ifndef MQTT_USER
#define MQTT_USER ""
#endif
#ifndef MQTT_PASS
#define MQTT_PASS ""
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif

namespace settings {

namespace {

const char* kTag = "cfg";
const char* kNamespace = "nepgw";
// Bump when the meaning of stored keys changes. v2: "provisioned" also
// requires a successful MQTT connection, so v1 flags are cleared on load.
constexpr uint16_t kSchemaVersion = 2;
Settings g_settings;

void applyDefaults(Settings& s) {
  s = Settings{};
  strlcpy(s.staSsid, WIFI_STA_SSID, sizeof(s.staSsid));
  strlcpy(s.staPass, WIFI_STA_PASS, sizeof(s.staPass));
  strlcpy(s.apSsid, WIFI_AP_SSID, sizeof(s.apSsid));
  strlcpy(s.apPass, WIFI_AP_PASS, sizeof(s.apPass));
  strlcpy(s.mqttHost, MQTT_HOST, sizeof(s.mqttHost));
  s.mqttPort = MQTT_PORT;
  strlcpy(s.mqttUser, MQTT_USER, sizeof(s.mqttUser));
  strlcpy(s.mqttPass, MQTT_PASS, sizeof(s.mqttPass));
  strlcpy(s.otaPass, OTA_PASSWORD, sizeof(s.otaPass));
  if (s.apSsid[0] == '\0') {
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s.apSsid, sizeof(s.apSsid), "%s%02x%02x%02x", cfg::kDefaultApSsidPrefix, mac[3], mac[4], mac[5]);
  }
  if (strlen(s.apPass) < 8) strlcpy(s.apPass, cfg::kDefaultApPass, sizeof(s.apPass));
}

}  // namespace

void begin() {
  applyDefaults(g_settings);
  Preferences prefs;
  if (!prefs.begin(kNamespace, true)) {
    LOG(kTag, "No stored settings, using factory defaults");
    return;
  }
  if (prefs.isKey("sta_ssid")) {
    prefs.getString("sta_ssid", g_settings.staSsid, sizeof(g_settings.staSsid));
    prefs.getString("sta_pass", g_settings.staPass, sizeof(g_settings.staPass));
    prefs.getString("ap_ssid", g_settings.apSsid, sizeof(g_settings.apSsid));
    prefs.getString("ap_pass", g_settings.apPass, sizeof(g_settings.apPass));
    prefs.getString("mqtt_host", g_settings.mqttHost, sizeof(g_settings.mqttHost));
    g_settings.mqttPort = prefs.getUShort("mqtt_port", 1883);
    prefs.getString("mqtt_user", g_settings.mqttUser, sizeof(g_settings.mqttUser));
    prefs.getString("mqtt_pass", g_settings.mqttPass, sizeof(g_settings.mqttPass));
    prefs.getString("ota_pass", g_settings.otaPass, sizeof(g_settings.otaPass));
    g_settings.provisioned = prefs.getBool("provisioned", false);
    const uint16_t ver = prefs.getUShort("ver", 1);
    LOG(kTag, "Loaded settings from NVS v%u (provisioned: %s)", static_cast<unsigned>(ver),
        g_settings.provisioned ? "yes" : "no");
    if (ver < kSchemaVersion) {
      g_settings.provisioned = false;
      prefs.end();
      if (prefs.begin(kNamespace, false)) {
        prefs.putBool("provisioned", false);
        prefs.putUShort("ver", kSchemaVersion);
      }
      LOG(kTag, "Migrated settings to v%u, setup page re-enabled until MQTT is verified",
          static_cast<unsigned>(kSchemaVersion));
    }
  } else {
    LOG(kTag, "NVS empty, using factory defaults");
  }
  prefs.end();
  LOG(kTag, "STA '%s', AP '%s', MQTT %s:%u, OTA %s", g_settings.staSsid, g_settings.apSsid, g_settings.mqttHost,
      static_cast<unsigned>(g_settings.mqttPort), g_settings.otaPass[0] ? "on" : "off");
}

const Settings& get() { return g_settings; }
bool configured() { return g_settings.staSsid[0] != '\0'; }
bool setupAllowed() { return !g_settings.provisioned; }

bool save(const Settings& s) {
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) {
    LOG(kTag, "Cannot open NVS for writing");
    return false;
  }
  prefs.putString("sta_ssid", s.staSsid);
  prefs.putString("sta_pass", s.staPass);
  prefs.putString("ap_ssid", s.apSsid);
  prefs.putString("ap_pass", s.apPass);
  prefs.putString("mqtt_host", s.mqttHost);
  prefs.putUShort("mqtt_port", s.mqttPort);
  prefs.putString("mqtt_user", s.mqttUser);
  prefs.putString("mqtt_pass", s.mqttPass);
  prefs.putString("ota_pass", s.otaPass);
  prefs.putBool("provisioned", s.provisioned);
  prefs.putUShort("ver", kSchemaVersion);
  prefs.end();
  g_settings = s;
  LOG(kTag, "Settings saved");
  return true;
}

void markProvisioned() {
  if (g_settings.provisioned) return;
  g_settings.provisioned = true;
  Preferences prefs;
  if (prefs.begin(kNamespace, false)) {
    prefs.putBool("provisioned", true);
    prefs.end();
  }
  LOG(kTag, "Home WiFi%s verified, setup page is now disabled", g_settings.mqttHost[0] ? " and MQTT" : "");
}

void erase() {
  Preferences prefs;
  if (prefs.begin(kNamespace, false)) {
    prefs.clear();
    prefs.end();
  }
  applyDefaults(g_settings);
  LOG(kTag, "Settings erased");
}

}  // namespace settings
