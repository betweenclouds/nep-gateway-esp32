// WiFi in AP+STA mode: the inverter joins the AP, the gateway joins the
// home WiFi as a station for NTP and MQTT.
#pragma once

#include <IPAddress.h>

namespace wifi_manager {

void begin();
void loop();

IPAddress apIp();
bool staConnected();

struct ApClient {
  char mac[18];
  int8_t rssi;
};
// Fills `out` with the stations currently joined to the AP, returns the count.
size_t apClients(ApClient* out, size_t max);
// True once after each new STA connection; the caller restarts NTP.
bool takeStaGotIpFlag();

}  // namespace wifi_manager
