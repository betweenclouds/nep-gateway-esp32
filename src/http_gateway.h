// Raw TCP HTTP server for the inverter's POST /i.php (binary body) and a
// small status page on GET /. The Arduino WebServer is avoided on purpose:
// it stores the body in a String and truncates at NUL bytes.
#pragma once

#include <WiFi.h>

#include "config.h"

namespace http_gateway {

// Called with the body of POST /i.php. Return true if the packet was valid
// (-> HTTP 200 with time), false for an invalid packet (-> HTTP 400).
using PacketHandler = bool (*)(const uint8_t* body, size_t len);

void begin(PacketHandler handler);
void loop();

}  // namespace http_gateway
