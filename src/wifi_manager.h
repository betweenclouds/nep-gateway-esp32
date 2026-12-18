// WiFi in AP+STA mode: the inverter joins the AP, the gateway joins the
// home WiFi as a station for NTP and MQTT.
#pragma once

#include <IPAddress.h>

namespace wifi_manager {

void begin();
void loop();

IPAddress apIp();
bool staConnected();
// True once after each new STA connection; the caller restarts NTP.
bool takeStaGotIpFlag();

}  // namespace wifi_manager
