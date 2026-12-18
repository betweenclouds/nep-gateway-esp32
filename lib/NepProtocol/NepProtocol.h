// NEP micro-inverter telemetry packet parser.
//
// Pure C++ (no Arduino dependency) so it can be unit tested on the host.
// Packet layout and scaling follow the nep-protocol crate of
// https://github.com/Nic0w/nep-local-gw (re-implemented, not ported) for the
// single-input BDM-400, and the BDM-800 calibration of the fork
// https://github.com/cronnelly/nep-local-gw for dual-input models
// (BDM-600 / BDM-800), which use the same 45-byte frame with different
// scaling and two per-input DC current bytes.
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
  BadPayloadLength,   // bytes 13-14 != 0x001C
  BadSyncMarker,      // bytes 15-18 neither 0xC3 * 4 nor 0xFF * 4 (seen after a reset)
  BadSumChecksum,     // byte 43 != sum(bytes 1..42) mod 256
  BadXorChecksum,     // byte 44 != xor(bytes 1..42)
};

// Inverter model family. The frame is identical, but scaling and the DC
// current field differ. Auto picks the family from the gateway-id bytes 5-12:
// 0xFF * 8 is sent by the BDM-400, 00 00 0f 0f 0f 0f 00 00 by BDM-600/800.
enum class Model : uint8_t {
  Auto = 0,
  SingleInput,  // BDM-400: one DC input
  DualInput,    // BDM-600 / BDM-800: two DC inputs
};

// Fully decoded packet including derived values.
struct Telemetry {
  // Model the packet was decoded as (never Auto after a successful parse).
  Model model = Model::SingleInput;
  const char* model_name = "";
  char gateway_id_hex[17] = {0};  // bytes 5-12 as hex

  // Raw fields
  uint32_t serial = 0;
  uint16_t status_code = 0;
  uint16_t flags = 0;
  uint16_t version_raw = 0;

  // Scaled measurements
  float ac_power_w = 0;
  // Bytes 27-28 / 25.6. Despite the original "AC grid voltage" label this is
  // an internal bus voltage of the inverter; it only coincides with the grid
  // RMS voltage in a narrow power band on the BDM-400. On a BDM-600 at 230 V
  // grid it reads around 350 V (the DC link behind the boost stage).
  float bus_voltage_v = 0;
  float ac_freq_hz = 0;
  float dc_current_a = 0;      // total; sum of both inputs on dual-input models
  float dc_current_ch1_a = 0;  // dual-input models only, else 0
  float dc_current_ch2_a = 0;  // dual-input models only, else 0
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
// success. On failure `out` is left in an unspecified state. `model` selects
// the scaling; Auto detects it from the gateway-id bytes.
ParseError parse(const uint8_t* data, size_t len, Telemetry& out, Model model = Model::Auto);

// Human readable names for logging.
const char* parseErrorName(ParseError err);
const char* modelName(Model model);
const char* errorStateName(uint16_t status_code);
const char* operatingModeName(uint16_t version_raw, Model model);

// Option lists for Home Assistant enum sensors (null-terminated arrays).
extern const char* const kErrorStateOptions[];
extern const char* const kOperatingModeOptions[];

}  // namespace nep
