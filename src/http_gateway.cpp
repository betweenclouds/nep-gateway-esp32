#include "http_gateway.h"

#include <string.h>
#include <strings.h>

#include "gateway_state.h"
#include "log.h"
#include "time_sync.h"
#include "wifi_manager.h"

namespace http_gateway {

namespace {

const char* kTag = "http";

enum class State { Idle, Headers, Body };

PacketHandler g_handler = nullptr;
WiFiServer g_server(cfg::kHttpPort);
WiFiClient g_client;
State g_conn = State::Idle;
uint32_t g_deadline = 0;

char g_header[cfg::kHttpMaxHeaderBytes + 1];
size_t g_headerLen = 0;
uint8_t g_body[cfg::kHttpMaxBodyBytes];
size_t g_bodyLen = 0;
long g_contentLength = -1;  // -1 = header absent
char g_method[8];
char g_path[64];
char g_peer[16];

void finish() {
  g_client.stop();
  g_conn = State::Idle;
}

void sendResponse(int code, const char* reason, const char* contentType, const char* body, size_t bodyLen) {
  char head[160];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %d %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %u\r\n"
                         "Connection: close\r\n"
                         "\r\n",
                         code, reason, contentType, static_cast<unsigned>(bodyLen));
  g_client.write(reinterpret_cast<const uint8_t*>(head), static_cast<size_t>(n));
  if (bodyLen > 0) g_client.write(reinterpret_cast<const uint8_t*>(body), bodyLen);
  g_client.flush();
  LOG(kTag, "-> %d %s (%u bytes)", code, reason, static_cast<unsigned>(bodyLen));
}

void sendText(int code, const char* reason, const char* body) {
  sendResponse(code, reason, "text/plain", body, strlen(body));
}

// Parses the request line and Content-Length from g_header.
bool parseHeaders() {
  g_header[g_headerLen] = '\0';
  if (sscanf(g_header, "%7s %63s", g_method, g_path) != 2) return false;

  g_contentLength = -1;
  const char* line = strstr(g_header, "\r\n");
  while (line != nullptr) {
    line += 2;
    if (strncasecmp(line, "content-length:", 15) == 0) {
      g_contentLength = strtol(line + 15, nullptr, 10);
      if (g_contentLength < 0) return false;
      break;
    }
    line = strstr(line, "\r\n");
  }
  return true;
}

void logRequest() {
  LOG(kTag, "Request from %s: %s %s, content-length %ld, body %u bytes", g_peer, g_method, g_path,
      g_contentLength, static_cast<unsigned>(g_bodyLen));
  // Header dump, one log line per header line.
  const char* p = g_header;
  while (*p != '\0') {
    const char* end = strstr(p, "\r\n");
    if (end == nullptr) end = p + strlen(p);
    if (end > p) LOG(kTag, "  | %.*s", static_cast<int>(end - p), p);
    if (*end == '\0') break;
    p = end + 2;
  }
  if (g_bodyLen > 0) {
    char hex[2 * cfg::kHttpMaxBodyBytes + 1];
    bytesToHex(g_body, g_bodyLen, hex, sizeof(hex));
    LOG(kTag, "  body hex: %s", hex);
  }
}

void sendStatusPage() {
  static char page[3072];
  char lastTime[24] = "never";
  if (g_state.lastPacketTime != 0) {
    time_sync::formatHuman(g_state.lastPacketTime, lastTime, sizeof(lastTime));
  }
  char now[24];
  time_sync::formatHuman(time(nullptr), now, sizeof(now));
  const GatewayState& s = g_state;
  const nep::Telemetry& t = s.last;
  const unsigned long ageS = s.haveTelemetry ? (millis() - s.lastPacketMillis) / 1000UL : 0;

  int n = snprintf(page, sizeof(page),
      "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta http-equiv=\"refresh\" content=\"10\">"
      "<title>NEP Gateway</title><style>body{font-family:sans-serif;margin:2em}"
      "table{border-collapse:collapse}td{padding:2px 12px;border-bottom:1px solid #ddd}</style></head><body>"
      "<h1>NEP Gateway</h1><h2>Gateway</h2><table>"
      "<tr><td>Uptime</td><td>%lu s</td></tr>"
      "<tr><td>Local time</td><td>%s (%s)</td></tr>"
      "<tr><td>STA</td><td>%s, IP %s, RSSI %d dBm</td></tr>"
      "<tr><td>AP</td><td>%s, IP %s, %d client(s)</td></tr>"
      "<tr><td>Last AP client</td><td>%s / %s</td></tr>"
      "<tr><td>MQTT</td><td>%s</td></tr>"
      "<tr><td>Packets</td><td>%lu valid, %lu invalid</td></tr>"
      "<tr><td>Last packet</td><td>%s</td></tr></table>",
      millis() / 1000UL, now, time_sync::isSynced() ? "NTP synced" : "NOT synced",
      wifi_manager::staConnected() ? "connected" : "disconnected", WiFi.localIP().toString().c_str(), WiFi.RSSI(),
      WiFi.softAPSSID().c_str(), WiFi.softAPIP().toString().c_str(), WiFi.softAPgetStationNum(),
      s.lastClientMac, s.lastClientIp, s.mqttConnected ? "connected" : "disconnected",
      static_cast<unsigned long>(s.validPackets), static_cast<unsigned long>(s.invalidPackets), lastTime);

  if (s.haveTelemetry && n > 0 && static_cast<size_t>(n) < sizeof(page)) {
    n += snprintf(page + n, sizeof(page) - n,
        "<h2>Inverter %s (%lu s ago)</h2><table>"
        "<tr><td>AC power</td><td>%.2f W</td></tr>"
        "<tr><td>AC voltage</td><td>%.2f V</td></tr>"
        "<tr><td>AC frequency</td><td>%.2f Hz</td></tr>"
        "<tr><td>DC voltage</td><td>%.2f V</td></tr>"
        "<tr><td>DC current</td><td>%.2f A</td></tr>"
        "<tr><td>DC power</td><td>%.2f W</td></tr>"
        "<tr><td>Efficiency</td><td>%.2f %%</td></tr>"
        "<tr><td>Temperature</td><td>%.2f &deg;C</td></tr>"
        "<tr><td>Daily energy</td><td>%.2f Wh</td></tr>"
        "<tr><td>Reactive power</td><td>%.2f var</td></tr>"
        "<tr><td>Status</td><td>%s / %s</td></tr>"
        "<tr><td>Operating mode</td><td>%s</td></tr>"
        "<tr><td>Version</td><td>%s (raw 0x%04x, flags 0x%04x)</td></tr>"
        "<tr><td>Raw</td><td><code>%s</code></td></tr></table>",
        t.serial_hex, ageS, t.ac_power_w, t.ac_voltage_v, t.ac_freq_hz, t.dc_voltage_v, t.dc_current_a,
        t.dc_power_w, t.efficiency_percent, t.temperature_c, t.daily_energy_wh, t.reactive_power_var,
        t.status, t.error_state, t.operating_mode, t.version, t.version_raw, t.flags, s.lastRawHex);
  }
  if (n > 0 && static_cast<size_t>(n) < sizeof(page)) {
    n += snprintf(page + n, sizeof(page) - n, "</body></html>");
  }
  if (n < 0) n = 0;
  if (static_cast<size_t>(n) >= sizeof(page)) n = sizeof(page) - 1;
  sendResponse(200, "OK", "text/html", page, static_cast<size_t>(n));
}

void handleRequest() {
  logRequest();

  if (strcmp(g_method, "POST") == 0 && strcmp(g_path, cfg::kHttpPacketPath) == 0) {
    const bool valid = (g_handler != nullptr) && g_handler(g_body, g_bodyLen);
    if (!valid) {
      sendText(400, "Bad Request", "invalid packet");
    } else {
      char ts[16];
      const bool synced = time_sync::formatNep(ts, sizeof(ts));
      if (!synced) {
        LOG(kTag, "WARNING: time not synced, %s with %s", cfg::kReplyWhenTimeUnsynced ? "answering" : "refusing", ts);
      }
      if (synced || cfg::kReplyWhenTimeUnsynced) {
        sendResponse(200, "OK", "text/html", ts, strlen(ts));
      } else {
        sendText(503, "Service Unavailable", "time not synced");
      }
    }
  } else if (strcmp(g_method, "GET") == 0 && strcmp(g_path, "/") == 0) {
    sendStatusPage();
  } else {
    sendText(404, "Not Found", "not found");
  }
  finish();
}

void acceptClient() {
  WiFiClient c = g_server.accept();
  if (!c) return;
  g_client = c;
  g_conn = State::Headers;
  g_headerLen = 0;
  g_bodyLen = 0;
  g_contentLength = -1;
  g_method[0] = '\0';
  g_path[0] = '\0';
  g_deadline = millis() + cfg::kHttpTimeoutMs;
  strlcpy(g_peer, g_client.remoteIP().toString().c_str(), sizeof(g_peer));
  LOG(kTag, "Connection from %s", g_peer);
}

// Called once the header block is complete. Decides whether a body follows.
void onHeadersComplete() {
  if (!parseHeaders()) {
    logRequest();
    sendText(400, "Bad Request", "malformed request");
    finish();
    return;
  }
  if (g_contentLength > static_cast<long>(cfg::kHttpMaxBodyBytes)) {
    logRequest();
    sendText(413, "Payload Too Large", "body too large");
    finish();
    return;
  }
  const bool noBodyExpected = (g_contentLength == 0) ||
                              (g_contentLength < 0 && strcmp(g_method, "POST") != 0 && strcmp(g_method, "PUT") != 0);
  if (noBodyExpected) {
    handleRequest();
    return;
  }
  g_conn = State::Body;
}

}  // namespace

void begin(PacketHandler handler) {
  g_handler = handler;
  g_server.begin();
  g_server.setNoDelay(true);
  LOG(kTag, "HTTP server listening on port %u", static_cast<unsigned>(cfg::kHttpPort));
}

void loop() {
  if (g_conn == State::Idle) {
    acceptClient();
    if (g_conn == State::Idle) return;
  }

  // Drain whatever has arrived without blocking.
  while (g_client.available() > 0) {
    const int b = g_client.read();
    if (b < 0) break;
    if (g_conn == State::Headers) {
      if (g_headerLen >= cfg::kHttpMaxHeaderBytes) {
        LOG(kTag, "Header block too large, dropping");
        sendText(431, "Request Header Fields Too Large", "headers too large");
        finish();
        return;
      }
      g_header[g_headerLen++] = static_cast<char>(b);
      if (g_headerLen >= 4 && memcmp(g_header + g_headerLen - 4, "\r\n\r\n", 4) == 0) {
        onHeadersComplete();
        if (g_conn != State::Body) return;
      }
    } else {
      if (g_bodyLen >= cfg::kHttpMaxBodyBytes) {
        logRequest();
        sendText(413, "Payload Too Large", "body too large");
        finish();
        return;
      }
      g_body[g_bodyLen++] = static_cast<uint8_t>(b);
      if (g_contentLength >= 0 && g_bodyLen >= static_cast<size_t>(g_contentLength)) {
        handleRequest();
        return;
      }
    }
  }

  if (!g_client.connected()) {
    if (g_conn == State::Body && g_contentLength < 0) {
      // No Content-Length: the peer closing the connection ends the body.
      handleRequest();
    } else {
      LOG(kTag, "Peer %s closed the connection before the request was complete", g_peer);
      finish();
    }
    return;
  }

  if (static_cast<int32_t>(millis() - g_deadline) >= 0) {
    if (g_conn == State::Body && g_contentLength < 0 && g_bodyLen > 0) {
      handleRequest();
    } else {
      LOG(kTag, "Timeout waiting for request from %s", g_peer);
      if (g_conn == State::Headers || g_bodyLen > 0) logRequest();
      sendText(408, "Request Timeout", "timeout");
      finish();
    }
  }
}

}  // namespace http_gateway
