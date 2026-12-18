// Unity tests for the NepProtocol parser (run with `pio test -e native`).
#include <string.h>

#include <unity.h>

#include "NepProtocol.h"

namespace {

// Decodes a hex string into `out`, returns number of bytes.
size_t hexToBytes(const char* hex, uint8_t* out, size_t max) {
  size_t n = 0;
  const size_t len = strlen(hex);
  for (size_t i = 0; i + 1 < len && n < max; i += 2) {
    unsigned v = 0;
    for (int k = 0; k < 2; ++k) {
      const char c = hex[i + k];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
    }
    out[n++] = static_cast<uint8_t>(v);
  }
  return n;
}

const char* kVector1 =
    "7926004014ffffffffffffffff1c00c3c3c3c3785634120000755752172010002bfe31cf145c1a0684bb2e395f";
const char* kVector2 =
    "7926004014ffffffffffffffff1c00c3c3c3c3785634120000443552183010001af8312f136a21068402026f5b";
// Real BDM-600 packet (serial replaced by 0x12345678, checksums recomputed):
// gateway id 00000f0f0f0f0000, two DC inputs, 125.4 W on a December noon.
const char* kVectorBdm600 =
    "792600401400000f0f0f0f00001c00c3c3c3c37856341200007b26ea2200101613aa31700b8800058a02f037f3";
// BDM-800 packet captured right after a reset (sync marker ff * 4), from the
// test suite of cronnelly/nep-local-gw.
const char* kVectorBdm800Reset =
    "792600401400000f0f0f0f00001c00ffffffffefbeadde0000b8ae581650104a55a631cf149104058c94cd1a42";

uint8_t buf[64];
nep::Telemetry t;

// Recomputes both checksums after a test modified the payload.
void fixChecksums() {
  uint8_t sum = 0;
  uint8_t x = 0;
  for (size_t i = 1; i <= 42; ++i) {
    sum = static_cast<uint8_t>(sum + buf[i]);
    x ^= buf[i];
  }
  buf[43] = sum;
  buf[44] = x;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_vector1_parses() {
  const size_t n = hexToBytes(kVector1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT(45, n);
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, t.serial);
  TEST_ASSERT_EQUAL_STRING("12345678", t.serial_hex);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 223.89f, t.ac_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 233.203125f, t.bus_voltage_v);
  TEST_ASSERT_EQUAL(nep::Model::SingleInput, t.model);
  TEST_ASSERT_EQUAL_STRING("ffffffffffffffff", t.gateway_id_hex);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.dc_current_ch1_a);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 49.9921875f, t.ac_freq_hz);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 53.27f, t.temperature_c);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1349.6f, t.daily_energy_wh);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.3f, t.dc_current_a);
  TEST_ASSERT_EQUAL_HEX16(0x0000, t.status_code);
  TEST_ASSERT_EQUAL_STRING("OK", t.status);
  TEST_ASSERT_EQUAL_STRING("OK", t.error_state);
  TEST_ASSERT_EQUAL_STRING("Generating", t.operating_mode);
  TEST_ASSERT_EQUAL_STRING("337.98", t.version);
}

void test_vector2_parses() {
  const size_t n = hexToBytes(kVector2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, t.serial);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 136.36f, t.ac_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.6f, t.dc_current_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.14f, t.reactive_power_var);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 49.11f, t.temperature_c);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1710.8f, t.daily_energy_wh);
}

void test_derived_values() {
  const size_t n = hexToBytes(kVector2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t));
  // dc_voltage = 136.36 / (0.96 * 2.6) = 54.63
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 54.6314f, t.dc_voltage_v);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 54.6314f * 2.6f, t.dc_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 96.0f, t.efficiency_percent);
}

void test_dc_voltage_clamped_and_zero_current() {
  // Vector 1: 223.89 / (0.96 * 4.3) = 54.24 -> below clamp
  hexToBytes(kVector1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 54.237f, t.dc_voltage_v);

  // Lower DC current to 0.1 A -> voltage would be 2332 V, must clamp to 60.
  buf[31] = 0x00;
  buf[32] = 0x01;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 60.0f, t.dc_voltage_v);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.0f, t.dc_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 100.0f, t.efficiency_percent);

  // Zero DC current -> all derived values zero.
  buf[32] = 0x00;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.dc_voltage_v);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.dc_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.efficiency_percent);
}

void test_negative_reactive_power() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[41] = 0x18;  // -1000 = 0xFC18 -> -10.00 var
  buf[42] = 0xFC;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -10.0f, t.reactive_power_var);
}

void test_status_and_mode_mapping() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[23] = 0x20;  // status 0x0020
  buf[39] = 0x01;  // mode deep sleep
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_EQUAL_STRING("Error", t.status);
  TEST_ASSERT_EQUAL_STRING("Grid Loss / Islanding", t.error_state);
  TEST_ASSERT_EQUAL_STRING("Deep Sleep", t.operating_mode);

  buf[23] = 0x04;
  buf[39] = 0x99;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_EQUAL_STRING("Anti-Islanding Reconnection Sync Timer", t.error_state);
  TEST_ASSERT_EQUAL_STRING("Unknown State", t.operating_mode);

  buf[23] = 0xFF;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_EQUAL_STRING("Unknown Error", t.error_state);
}

void test_bdm600_dual_input_auto_detected() {
  const size_t n = hexToBytes(kVectorBdm600, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t));
  TEST_ASSERT_EQUAL(nep::Model::DualInput, t.model);
  TEST_ASSERT_EQUAL_STRING("BDM-600/800 (dual input)", t.model_name);
  TEST_ASSERT_EQUAL_STRING("00000f0f0f0f0000", t.gateway_id_hex);
  TEST_ASSERT_EQUAL_HEX32(0x12345678, t.serial);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 125.43f, t.ac_power_w);     // 9851 / (25 pi)
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 349.14f, t.bus_voltage_v);  // 8938 / 25.6
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.2f, t.dc_current_ch1_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.9f, t.dc_current_ch2_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.1f, t.dc_current_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 49.664f, t.ac_freq_hz);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 29.28f, t.temperature_c);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 31.39f, t.daily_energy_wh);  // 136 * 0.2308
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -40.94f, t.reactive_power_var);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 31.87f, t.dc_voltage_v);     // 125.43 / (0.96 * 4.1)
  TEST_ASSERT_EQUAL_STRING("OK", t.error_state);
  TEST_ASSERT_EQUAL_STRING("Generating", t.operating_mode);   // mode byte 0x05 on dual input
  TEST_ASSERT_EQUAL_HEX16(0x8a05, t.version_raw);
}

void test_model_override() {
  const size_t n = hexToBytes(kVectorBdm600, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t, nep::Model::SingleInput));
  TEST_ASSERT_EQUAL(nep::Model::SingleInput, t.model);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 98.51f, t.ac_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 565.1f, t.dc_current_a);
  TEST_ASSERT_EQUAL_STRING("Active Standby", t.operating_mode);

  hexToBytes(kVector1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t, nep::Model::DualInput));
  TEST_ASSERT_EQUAL(nep::Model::DualInput, t.model);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.dc_current_ch1_a);  // byte 31 = 0x00
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.3f, t.dc_current_ch2_a);  // byte 32 = 0x2b
}

void test_bdm800_reset_sync_marker_accepted() {
  const size_t n = hexToBytes(kVectorBdm800Reset, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, n, t));
  TEST_ASSERT_EQUAL(nep::Model::DualInput, t.model);
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeef, t.serial);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 569.49f, t.ac_power_w);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.4f, t.dc_current_ch1_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 8.5f, t.dc_current_ch2_a);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 269.81f, t.daily_energy_wh);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 53.27f, t.temperature_c);
}

void test_unknown_gateway_id_falls_back_to_single() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[8] = 0x00;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
  TEST_ASSERT_EQUAL(nep::Model::SingleInput, t.model);
  TEST_ASSERT_EQUAL_STRING("ffffff00ffffffff", t.gateway_id_hex);
}

void test_bad_sum_checksum() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[43] ^= 0x01;
  TEST_ASSERT_EQUAL(nep::ParseError::BadSumChecksum, nep::parse(buf, 45, t));
}

void test_bad_xor_checksum() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[44] ^= 0x01;
  TEST_ASSERT_EQUAL(nep::ParseError::BadXorChecksum, nep::parse(buf, 45, t));
}

void test_corrupted_payload_fails_checksum() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[25] ^= 0x10;  // flip a bit in ac power
  TEST_ASSERT_NOT_EQUAL(nep::ParseError::None, nep::parse(buf, 45, t));
}

void test_too_short() {
  hexToBytes(kVector1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(nep::ParseError::BadLength, nep::parse(buf, 44, t));
  TEST_ASSERT_EQUAL(nep::ParseError::BadLength, nep::parse(buf, 0, t));
}

void test_too_long() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[45] = 0;
  TEST_ASSERT_EQUAL(nep::ParseError::BadLength, nep::parse(buf, 46, t));
}

void test_bad_signature() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[0] = 0x78;
  TEST_ASSERT_EQUAL(nep::ParseError::BadSignature, nep::parse(buf, 45, t));
}

void test_bad_constants() {
  hexToBytes(kVector1, buf, sizeof(buf));
  buf[1] = 0x27;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::BadFrameLength, nep::parse(buf, 45, t));

  hexToBytes(kVector1, buf, sizeof(buf));
  buf[4] = 0x15;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::BadCommand, nep::parse(buf, 45, t));

  hexToBytes(kVector1, buf, sizeof(buf));
  buf[13] = 0x1D;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::BadPayloadLength, nep::parse(buf, 45, t));

  hexToBytes(kVector1, buf, sizeof(buf));
  buf[17] = 0xC4;
  fixChecksums();
  TEST_ASSERT_EQUAL(nep::ParseError::BadSyncMarker, nep::parse(buf, 45, t));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_vector1_parses);
  RUN_TEST(test_vector2_parses);
  RUN_TEST(test_derived_values);
  RUN_TEST(test_dc_voltage_clamped_and_zero_current);
  RUN_TEST(test_negative_reactive_power);
  RUN_TEST(test_status_and_mode_mapping);
  RUN_TEST(test_bdm600_dual_input_auto_detected);
  RUN_TEST(test_model_override);
  RUN_TEST(test_bdm800_reset_sync_marker_accepted);
  RUN_TEST(test_unknown_gateway_id_falls_back_to_single);
  RUN_TEST(test_bad_sum_checksum);
  RUN_TEST(test_bad_xor_checksum);
  RUN_TEST(test_corrupted_payload_fails_checksum);
  RUN_TEST(test_too_short);
  RUN_TEST(test_too_long);
  RUN_TEST(test_bad_signature);
  RUN_TEST(test_bad_constants);
  return UNITY_END();
}
