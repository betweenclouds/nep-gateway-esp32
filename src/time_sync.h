// NTP time with local timezone, plus the inverter's YYYYMMDDHHMMSS format.
#pragma once

#include <stddef.h>
#include <time.h>

namespace time_sync {

// (Re)starts SNTP with the configured timezone and servers.
void start();
// True when the clock holds a plausible wall-clock time.
bool isSynced();
// Writes local time as "YYYYMMDDHHMMSS" (15 bytes incl. NUL). Returns isSynced().
bool formatNep(char* out, size_t outSize);
// Writes local time as "YYYY-MM-DD HH:MM:SS" for logs/status page.
void formatHuman(time_t t, char* out, size_t outSize);

}  // namespace time_sync
