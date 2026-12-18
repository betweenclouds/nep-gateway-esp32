#include "NepProtocol.h"

#include <stdio.h>

namespace nep {

namespace {

constexpr uint8_t kSignature = 0x79;
constexpr uint16_t kFrameLength = 0x0026;
constexpr uint8_t kCommand[2] = {0x40, 0x14};
constexpr uint16_t kPayloadLength = 0x001C;
constexpr uint8_t kSyncByte = 0xC3;

inline uint16_t rdU16LE(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
inline uint16_t rdU16BE(const uint8_t* p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
inline uint32_t rdU32LE(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

ParseError validate(const uint8_t* d, size_t len) {
  if (len != kPacketSize) return ParseError::BadLength;
  if (d[0] != kSignature) return ParseError::BadSignature;
  if (rdU16LE(d + 1) != kFrameLength) return ParseError::BadFrameLength;
  if (d[3] != kCommand[0] || d[4] != kCommand[1]) return ParseError::BadCommand;
  for (size_t i = 5; i <= 12; ++i) {
    if (d[i] != 0xFF) return ParseError::BadGatewayId;
  }
  if (rdU16LE(d + 13) != kPayloadLength) return ParseError::BadPayloadLength;
  for (size_t i = 15; i <= 18; ++i) {
    if (d[i] != kSyncByte) return ParseError::BadSyncMarker;
  }

  uint8_t sum = 0;
  uint8_t x = 0;
  for (size_t i = 1; i <= 42; ++i) {
    sum = static_cast<uint8_t>(sum + d[i]);
    x ^= d[i];
  }
  if (sum != d[43]) return ParseError::BadSumChecksum;
  if (x != d[44]) return ParseError::BadXorChecksum;
  return ParseError::None;
}

}  // namespace

const char* const kErrorStateOptions[] = {
    "OK", "Grid Loss / Islanding", "Anti-Islanding Reconnection Sync Timer",
    "Unknown Error", nullptr};

const char* const kOperatingModeOptions[] = {
    "Deep Sleep", "Awake Standby", "Active Standby", "Generating",
    "Unknown State", nullptr};

const char* errorStateName(uint16_t status_code) {
  switch (status_code) {
    case 0x0000: return kErrorStateOptions[0];
    case 0x0020: return kErrorStateOptions[1];
    case 0x0004: return kErrorStateOptions[2];
    default: return kErrorStateOptions[3];
  }
}

const char* operatingModeName(uint16_t version_raw) {
  switch (version_raw & 0xFF) {
    case 0x01: return kOperatingModeOptions[0];
    case 0x04: return kOperatingModeOptions[1];
    case 0x05: return kOperatingModeOptions[2];
    case 0x06: return kOperatingModeOptions[3];
    default: return kOperatingModeOptions[4];
  }
}

const char* parseErrorName(ParseError err) {
  switch (err) {
    case ParseError::None: return "ok";
    case ParseError::BadLength: return "bad length";
    case ParseError::BadSignature: return "bad signature";
    case ParseError::BadFrameLength: return "bad frame length";
    case ParseError::BadCommand: return "bad command";
    case ParseError::BadGatewayId: return "bad gateway id";
    case ParseError::BadPayloadLength: return "bad payload length";
    case ParseError::BadSyncMarker: return "bad sync marker";
    case ParseError::BadSumChecksum: return "bad sum checksum";
    case ParseError::BadXorChecksum: return "bad xor checksum";
  }
  return "unknown";
}

ParseError parse(const uint8_t* d, size_t len, Telemetry& out) {
  const ParseError err = validate(d, len);
  if (err != ParseError::None) return err;

  out = Telemetry{};
  out.serial = rdU32LE(d + 19);
  out.status_code = rdU16LE(d + 23);
  out.ac_power_w = rdU16LE(d + 25) / 100.0f;
  out.ac_voltage_v = rdU16LE(d + 27) / 25.6f;
  out.flags = rdU16LE(d + 29);
  out.dc_current_a = rdU16BE(d + 31) / 10.0f;
  out.ac_freq_hz = rdU16LE(d + 33) / 256.0f;
  out.temperature_c = rdU16LE(d + 35) / 100.0f;
  out.daily_energy_wh = rdU16LE(d + 37) / 5.0f;
  out.version_raw = rdU16LE(d + 39);
  out.reactive_power_var = static_cast<int16_t>(rdU16LE(d + 41)) / 100.0f;

  // Derived values
  if (out.dc_current_a <= 0.05f) {
    out.dc_voltage_v = 0.0f;
  } else {
    out.dc_voltage_v = out.ac_power_w / (0.96f * out.dc_current_a);
    if (out.dc_voltage_v > 60.0f) out.dc_voltage_v = 60.0f;
  }
  out.dc_power_w = out.dc_voltage_v * out.dc_current_a;
  if (out.dc_power_w <= 0.0f) {
    out.efficiency_percent = 0.0f;
  } else {
    out.efficiency_percent = out.ac_power_w / out.dc_power_w * 100.0f;
    if (out.efficiency_percent > 100.0f) out.efficiency_percent = 100.0f;
  }

  out.status = (out.status_code == 0) ? "OK" : "Error";
  out.error_state = errorStateName(out.status_code);
  out.operating_mode = operatingModeName(out.version_raw);
  snprintf(out.version, sizeof(out.version), "%u.%02u",
           static_cast<unsigned>(out.version_raw / 100),
           static_cast<unsigned>(out.version_raw % 100));
  snprintf(out.serial_hex, sizeof(out.serial_hex), "%08x",
           static_cast<unsigned>(out.serial));
  return ParseError::None;
}

}  // namespace nep
