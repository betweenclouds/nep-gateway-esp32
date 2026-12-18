// Minimal serial logging with uptime prefix.
#pragma once

#include <Arduino.h>

#define LOG(tag, fmt, ...) \
  Serial.printf("[%8lu] %-5s " fmt "\n", static_cast<unsigned long>(millis()), tag, ##__VA_ARGS__)

// Writes `len` bytes as lowercase hex into `out` (needs 2*len+1 bytes).
inline void bytesToHex(const uint8_t* data, size_t len, char* out, size_t outSize) {
  static const char kDigits[] = "0123456789abcdef";
  size_t o = 0;
  for (size_t i = 0; i < len && o + 2 < outSize; ++i) {
    out[o++] = kDigits[data[i] >> 4];
    out[o++] = kDigits[data[i] & 0x0F];
  }
  if (outSize > 0) out[o] = '\0';
}
