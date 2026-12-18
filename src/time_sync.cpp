#include "time_sync.h"

#include <Arduino.h>

#include "config.h"
#include "log.h"

namespace time_sync {

void start() {
  configTzTime(cfg::kTimezone, cfg::kNtpServer1, cfg::kNtpServer2);
  LOG("time", "SNTP started (%s, %s), TZ=%s", cfg::kNtpServer1, cfg::kNtpServer2, cfg::kTimezone);
}

bool isSynced() {
  const time_t now = time(nullptr);
  struct tm tmv;
  localtime_r(&now, &tmv);
  return (tmv.tm_year + 1900) >= cfg::kMinPlausibleYear;
}

bool formatNep(char* out, size_t outSize) {
  const time_t now = time(nullptr);
  struct tm tmv;
  localtime_r(&now, &tmv);
  strftime(out, outSize, "%Y%m%d%H%M%S", &tmv);
  return isSynced();
}

void formatHuman(time_t t, char* out, size_t outSize) {
  struct tm tmv;
  localtime_r(&t, &tmv);
  strftime(out, outSize, "%Y-%m-%d %H:%M:%S", &tmv);
}

}  // namespace time_sync
