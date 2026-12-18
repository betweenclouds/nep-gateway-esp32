#include "log.h"

#include <stdarg.h>
#include <stdio.h>

namespace {

char g_lines[kLogLines][kLogLineLen];
size_t g_next = 0;   // index of the slot to write next
size_t g_count = 0;  // number of valid slots

}  // namespace

void logPrintf(bool keep, const char* tag, const char* fmt, ...) {
  char line[512];
  int n = snprintf(line, sizeof(line), "[%8lu] %-5s ", static_cast<unsigned long>(millis()), tag);
  if (n < 0) n = 0;
  if (static_cast<size_t>(n) < sizeof(line)) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(line + n, sizeof(line) - n, fmt, args);
    va_end(args);
  }
  Serial.println(line);
  if (!keep) return;
  strlcpy(g_lines[g_next], line, kLogLineLen);
  g_next = (g_next + 1) % kLogLines;
  if (g_count < kLogLines) ++g_count;
}

size_t logCount() { return g_count; }

const char* logLine(size_t i) {
  if (i >= g_count) return "";
  const size_t oldest = (g_next + kLogLines - g_count) % kLogLines;
  return g_lines[(oldest + i) % kLogLines];
}
