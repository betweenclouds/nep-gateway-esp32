// Shared runtime state for the status page and logging.
#pragma once

#include <stdint.h>
#include <time.h>

#include "NepProtocol.h"

struct GatewayState {
  bool haveTelemetry = false;
  nep::Telemetry last;
  char lastRawHex[2 * nep::kPacketSize + 1] = {0};
  time_t lastPacketTime = 0;      // 0 = never
  uint32_t lastPacketMillis = 0;
  uint32_t validPackets = 0;
  uint32_t invalidPackets = 0;
  bool mqttConnected = false;
  char lastClientMac[18] = "-";   // last station that joined the AP
  char lastClientIp[16] = "-";
  uint32_t restartAtMillis = 0;   // non-zero = restart pending (after settings save)
};

extern GatewayState g_state;
