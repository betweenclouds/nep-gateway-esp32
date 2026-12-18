// Non-secret configuration constants. Credentials are entered via the setup form and stored in NVS.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "NepProtocol.h"

// Set by tools/version_flags.py via platformio.ini; fallbacks for other builds.
#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "unknown"
#endif
#ifndef FIRMWARE_BUILD
#define FIRMWARE_BUILD "unknown"
#endif

namespace cfg {

// ---- Access point (inverter side) ----
constexpr uint8_t kApIp[4] = {192, 168, 4, 1};
constexpr uint8_t kApNetmask[4] = {255, 255, 255, 0};
constexpr uint8_t kApLeaseStart[4] = {192, 168, 4, 2};
constexpr uint8_t kApMaxClients = 4;
// Factory defaults used in setup mode (before the web form was filled in).
// The AP SSID gets the last 3 bytes of the MAC appended.
constexpr const char* kDefaultApSsidPrefix = "nep-gateway-";
constexpr const char* kDefaultApPass = "nepgateway";
// XIAO ESP32-C6 only: set to true when an external antenna is attached
// to the U.FL connector. The on-board ceramic antenna is used otherwise.
constexpr bool kUseExternalAntenna = false;

// WiFi transmit power in quarter dBm, shared by AP and station (one radio).
// Values of wifi_power_t: 80 = 20 dBm (max), 68 = 17 dBm, 60 = 15 dBm,
// 44 = 11 dBm, 20 = 5 dBm, 8 = 2 dBm. Lower it only to shrink the AP's
// footprint or if a weak USB supply causes resets; it also weakens the
// uplink to the router and does nothing for how well the inverter is heard.
constexpr int kWifiTxPower = 80;

// ---- Station (home WiFi) ----
constexpr uint32_t kStaReconnectIntervalMs = 30000;

// ---- DNS hijack ----
constexpr uint16_t kDnsPort = 53;

// ---- HTTP gateway ----
constexpr uint16_t kHttpPort = 80;
constexpr uint32_t kHttpTimeoutMs = 3000;      // per request, headers + body
constexpr size_t kHttpMaxHeaderBytes = 1024;
constexpr size_t kHttpMaxBodyBytes = 1024;    // setup form needs ~500 bytes
constexpr const char* kHttpPacketPath = "/i.php";
constexpr const char* kHttpConfigPath = "/config";
// When NTP has not synced yet: true = still answer 200 with the (wrong)
// RTC time and log a warning, false = answer 503 so the inverter retries.
constexpr bool kReplyWhenTimeUnsynced = true;
// Inverter model family for decoding. Auto reads it from the packet
// (gateway-id bytes): BDM-400 sends ff*8, BDM-600/800 send 00000f0f0f0f0000.
// Force SingleInput or DualInput if a model sends an unknown pattern.
constexpr nep::Model kInverterModel = nep::Model::Auto;
// The inverter posts about every 5 min while the sun is up and is completely
// off at night (it is powered from the PV side). After this silence the
// gateway publishes an "offline" telemetry: power and currents 0, voltages,
// frequency and temperature unknown, daily energy kept, operating_mode
// "Offline", and the "Inverter Online" binary sensor turns off. Two missed
// packets plus margin.
constexpr uint32_t kInverterSilentAfterMs = 12UL * 60UL * 1000UL;

// ---- Time ----
constexpr const char* kTimezone = "CET-1CEST,M3.5.0,M10.5.0/3";  // Europe/Zurich
constexpr const char* kNtpServer1 = "pool.ntp.org";
constexpr const char* kNtpServer2 = "time.google.com";
constexpr int kMinPlausibleYear = 2024;

// ---- MQTT ----
constexpr size_t kMqttBufferSize = 1024;
constexpr uint32_t kMqttReconnectIntervalMs = 5000;
constexpr const char* kMqttClientIdPrefix = "nep-gw-";
constexpr const char* kMqttStatusTopic = "nep/gateway/status";
constexpr const char* kMqttVersionTopic = "nep/gateway/version";
constexpr const char* kMqttTelemetryPrefix = "nep/telemetry/";
constexpr const char* kMqttRawPrefix = "nep/raw/";
constexpr const char* kMqttRawInvalidTopic = "nep/raw/invalid";
constexpr const char* kHaDiscoveryPrefix = "homeassistant";
constexpr const char* kHaStatusTopic = "homeassistant/status";
constexpr size_t kMaxKnownSerials = 4;

// ---- Robustness ----
constexpr uint32_t kWatchdogTimeoutS = 30;
// Hold the BOOT button (GPIO9 on the XIAO ESP32-C6) during power-up for this
// long to erase the stored settings and return to setup mode.
constexpr int kResetButtonPin = 9;
constexpr uint32_t kResetButtonHoldMs = 3000;

}  // namespace cfg
