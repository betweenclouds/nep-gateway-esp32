// Serial logging with uptime prefix. Every line is also kept in a small ring
// buffer so the status page can show recent events.
#pragma once

#include <Arduino.h>

#define LOG(tag, fmt, ...) logPrintf(true, tag, fmt, ##__VA_ARGS__)
// Verbose: serial only, not kept for the status page (header dumps etc.).
#define LOGV(tag, fmt, ...) logPrintf(false, tag, fmt, ##__VA_ARGS__)

void logPrintf(bool keep, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

// Number of lines kept and max length of one line (including NUL).
constexpr size_t kLogLines = 40;
constexpr size_t kLogLineLen = 200;

// Number of lines currently stored (<= kLogLines).
size_t logCount();
// Line `i` with 0 = oldest stored line.
const char* logLine(size_t i);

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
