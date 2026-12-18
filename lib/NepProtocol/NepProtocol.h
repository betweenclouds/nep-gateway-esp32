// NEP micro-inverter telemetry packet parser.
//
// Pure C++ (no Arduino dependency) so it can be unit tested on the host.
// Packet layout and scaling follow the nep-protocol crate of
// https://github.com/Nic0w/nep-local-gw (re-implemented, not ported).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace nep {

// Exact size of a telemetry packet sent to POST /i.php.
constexpr size_t kPacketSize = 45;

enum class ParseError : uint8_t {
  None = 0,
  BadLength,          // not exactly kPacketSize bytes
  BadSignature,       // byte 0 != 0x79
  BadFrameLength,     // bytes 1-2 != 0x0026
  BadCommand,         // bytes 3-4 != 0x40 0x14
  BadGatewayId,       // bytes 5-12 != 0xFF * 8
  BadPayloadLength,   // bytes 13-14 != 0x001C
  BadSyncMarker,      // bytes 15-18 != 0xC3 * 4
  BadSumChecksum,     // byte 43 != sum(bytes 1..42) mod 256
  BadXorChecksum,     // byte 44 != xor(bytes 1..42)
};

// Fully decoded packet including derived values.
struct Telemetry {
  // Raw fields
  uint32_t serial = 0;
  uint16_t status_code = 0;
  uint16_t flags = 0;
  uint16_t version_raw = 0;

  // Scaled measurements
  float ac_power_w = 0;
  float ac_voltage_v = 0;
  float ac_freq_hz = 0;
  float dc_current_a = 0;
  float temperature_c = 0;
  float daily_energy_wh = 0;
  float reactive_power_var = 0;

  // Derived values
  float dc_voltage_v = 0;
  float dc_power_w = 0;
  float efficiency_percent = 0;

  // Textual state (pointers to static strings)
  const char* status = "";
  const char* error_state = "";
  const char* operating_mode = "";
  char version[12] = {0};     // "%u.%02u"
  char serial_hex[9] = {0};   // "%08x"
};

// Parses `len` bytes at `data`. Returns ParseError::None and fills `out` on
// success. On failure `out` is left in an unspecified state.
ParseError parse(const uint8_t* data, size_t len, Telemetry& out);

// Human readable names for logging.
const char* parseErrorName(ParseError err);
const char* errorStateName(uint16_t status_code);
const char* operatingModeName(uint16_t version_raw);

// Option lists for Home Assistant enum sensors (null-terminated arrays).
extern const char* const kErrorStateOptions[];
extern const char* const kOperatingModeOptions[];

}  // namespace nep
