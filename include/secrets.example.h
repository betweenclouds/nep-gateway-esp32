// OPTIONAL factory defaults. The normal way to configure the gateway is the
// web form in setup mode (see README), which stores everything in NVS.
//
// If you prefer to bake credentials into the firmware, copy this file to
// include/secrets.h and fill it in: with a non-empty WIFI_STA_SSID the
// gateway skips setup mode. include/secrets.h is in .gitignore.
#pragma once

// Home WiFi (station mode) - used for NTP and MQTT
#define WIFI_STA_SSID ""
#define WIFI_STA_PASS ""

// Access point the inverter connects to (WPA2, min. 8 characters).
// Empty = "nep-gateway-<mac>" / "nepgateway" (see include/config.h).
#define WIFI_AP_SSID ""
#define WIFI_AP_PASS ""

// MQTT broker (Home Assistant Mosquitto add-on requires user + password)
#define MQTT_HOST ""
#define MQTT_PORT 1883
#define MQTT_USER ""
#define MQTT_PASS ""

// Over-the-air update password, empty = OTA disabled
#define OTA_PASSWORD ""
