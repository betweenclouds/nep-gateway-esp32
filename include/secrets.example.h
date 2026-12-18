// Copy this file to include/secrets.h and fill in your credentials.
// include/secrets.h is listed in .gitignore and must never be committed.
#pragma once

// Home WiFi (station mode) - used for NTP and MQTT
#define WIFI_STA_SSID "my-home-wifi"
#define WIFI_STA_PASS "my-home-wifi-password"

// Access point the inverter connects to (2.4 GHz, WPA2, min. 8 characters)
#define WIFI_AP_SSID "nep-gateway"
#define WIFI_AP_PASS "change-me-12345"

// MQTT broker (Home Assistant Mosquitto add-on requires user + password)
#define MQTT_HOST "homeassistant.local"
#define MQTT_PORT 1883
#define MQTT_USER "mqtt-user"
#define MQTT_PASS "mqtt-password"

// Optional: over-the-air updates. Comment out OTA_ENABLED to disable.
#define OTA_ENABLED 1
#define OTA_PASSWORD "change-me-ota"
