// MQTT publishing with Home Assistant discovery.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "NepProtocol.h"

namespace mqtt_publisher {

void begin();
void loop();
bool connected();
// Human readable connection state for the status page.
const char* stateText();

// Publishes telemetry + raw packet. When the broker is unreachable the
// latest measurement is kept and sent after the next reconnect.
void publishTelemetry(const nep::Telemetry& t, const uint8_t* raw, size_t rawLen);
// Publishes an invalid packet's raw bytes for debugging (dropped if offline).
void publishInvalid(const uint8_t* raw, size_t rawLen);

}  // namespace mqtt_publisher
