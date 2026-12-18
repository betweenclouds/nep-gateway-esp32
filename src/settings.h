// Persistent configuration in NVS (Preferences), set via the web form.
#pragma once

#include <stdint.h>

struct Settings {
  char staSsid[33] = "";
  char staPass[65] = "";
  char apSsid[33] = "";
  char apPass[65] = "";
  char mqttHost[65] = "";
  uint16_t mqttPort = 1883;
  char mqttUser[33] = "";
  char mqttPass[65] = "";
  char otaPass[33] = "";   // empty = OTA disabled
  // Set once the station joined the home WiFi and (if configured) the MQTT
  // broker accepted the login. Until then the setup form stays reachable so
  // typos can be corrected.
  bool provisioned = false;
};

namespace settings {

// Loads the stored values, falling back to factory defaults (config.h and,
// if present, secrets.h).
void begin();
const Settings& get();
// True when a home WiFi SSID is set, i.e. the gateway can run normally.
bool configured();
// True while the setup form must still be served (not yet provisioned).
bool setupAllowed();
bool save(const Settings& s);
void markProvisioned();
// Wipes everything, the next boot starts in setup mode.
void erase();

}  // namespace settings
