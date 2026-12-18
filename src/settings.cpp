#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>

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
    const uint64_t mac = ESP.getEfuseMac();
    snprintf(s.apSsid, sizeof(s.apSsid), "%s%06x", cfg::kDefaultApSsidPrefix,
             static_cast<unsigned>((mac >> 24) & 0xFFFFFF));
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
    LOG(kTag, "Loaded settings from NVS (provisioned: %s)", g_settings.provisioned ? "yes" : "no");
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
  LOG(kTag, "Home WiFi verified, setup page is now disabled");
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
