#include "http_gateway.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "gateway_state.h"
#include "log.h"
#include "mqtt_publisher.h"
#include "settings.h"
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
bool g_quiet = false;  // status page requests: serial only, keep the page log readable

void finish() {
  g_client.stop();
  g_conn = State::Idle;
}

// `extraHeader` is an optional complete header line including "\r\n".
void sendResponse(int code, const char* reason, const char* contentType, const char* body, size_t bodyLen,
                  const char* extraHeader = "") {
  char head[256];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %d %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %u\r\n"
                         "Connection: close\r\n"
                         "%s"
                         "\r\n",
                         code, reason, contentType, static_cast<unsigned>(bodyLen), extraHeader);
  g_client.write(reinterpret_cast<const uint8_t*>(head), static_cast<size_t>(n));
  if (bodyLen > 0) g_client.write(reinterpret_cast<const uint8_t*>(body), bodyLen);
  g_client.flush();
  if (g_quiet) {
    LOGV(kTag, "-> %d %s (%u bytes)", code, reason, static_cast<unsigned>(bodyLen));
  } else {
    LOG(kTag, "-> %d %s (%u bytes)", code, reason, static_cast<unsigned>(bodyLen));
  }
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
  g_quiet = (strcmp(g_method, "GET") == 0) &&
            (strcmp(g_path, "/") == 0 || strcmp(g_path, "/favicon.ico") == 0 || strcmp(g_path, cfg::kHttpConfigPath) == 0);
  if (g_quiet) {
    LOGV(kTag, "Request from %s: %s %s", g_peer, g_method, g_path);
  } else {
    LOG(kTag, "Request from %s: %s %s, content-length %ld, body %u bytes", g_peer, g_method, g_path,
        g_contentLength, static_cast<unsigned>(g_bodyLen));
  }
  // Header dump, one log line per header line.
  const char* p = g_header;
  while (*p != '\0') {
    const char* end = strstr(p, "\r\n");
    if (end == nullptr) end = p + strlen(p);
    if (end > p) LOGV(kTag, "  | %.*s", static_cast<int>(end - p), p);
    if (*end == '\0') break;
    p = end + 2;
  }
  if (g_bodyLen > 0) {
    char hex[2 * cfg::kHttpMaxBodyBytes + 1];
    bytesToHex(g_body, g_bodyLen, hex, sizeof(hex));
    LOG(kTag, "  body hex: %s", hex);
  }
}

void appendEscaped(char* out, size_t outSize, const char* src);
void appendText(char* out, size_t outSize, const char* text);

// Formats a duration as "3d 04:05:06"; days are omitted when zero.
void formatDuration(unsigned long seconds, char* out, size_t outSize) {
  const unsigned long days = seconds / 86400UL;
  const unsigned h = (seconds / 3600UL) % 24U;
  const unsigned m = (seconds / 60UL) % 60U;
  const unsigned sec = seconds % 60U;
  if (days > 0) {
    snprintf(out, outSize, "%lud %02u:%02u:%02u", days, h, m, sec);
  } else {
    snprintf(out, outSize, "%02u:%02u:%02u", h, m, sec);
  }
}

void sendStatusPage() {
  static char page[12288];
  char lastTime[24] = "never";
  if (g_state.lastPacketTime != 0) {
    time_sync::formatHuman(g_state.lastPacketTime, lastTime, sizeof(lastTime));
  }
  char now[24];
  time_sync::formatHuman(time(nullptr), now, sizeof(now));
  const GatewayState& s = g_state;
  const nep::Telemetry& t = s.last;
  char uptime[32];
  formatDuration(millis() / 1000UL, uptime, sizeof(uptime));
  char age[32] = "";
  if (s.haveTelemetry) formatDuration((millis() - s.lastPacketMillis) / 1000UL, age, sizeof(age));

  char apSsid[100] = "";  // user supplied, must be escaped
  appendEscaped(apSsid, sizeof(apSsid), WiFi.softAPSSID().c_str());

  // Joined stations with their signal strength as seen by the gateway.
  char clients[160] = "none";
  wifi_manager::ApClient list[cfg::kApMaxClients];
  const size_t nClients = wifi_manager::apClients(list, cfg::kApMaxClients);
  if (nClients > 0) {
    clients[0] = '\0';
    for (size_t i = 0; i < nClients; ++i) {
      char one[48];
      snprintf(one, sizeof(one), "%s%.17s (%d dBm)", i ? ", " : "", list[i].mac, static_cast<int>(list[i].rssi));
      strlcat(clients, one, sizeof(clients));
    }
  }

  int n = snprintf(page, sizeof(page),
      "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta http-equiv=\"refresh\" content=\"10\">"
      "<title>NEP Gateway</title><style>body{font-family:sans-serif;margin:2em}"
      "table{border-collapse:collapse}td{padding:2px 12px;border-bottom:1px solid #ddd}</style></head><body>"
      "<h1>NEP Gateway</h1>%s<h2>Gateway</h2><table>"
      "<tr><td>Firmware</td><td>%s (built %s)</td></tr>"
      "<tr><td>Uptime</td><td>%s</td></tr>"
      "<tr><td>Local time</td><td>%s (%s)</td></tr>"
      "<tr><td>STA</td><td>%s, IP %s, RSSI %d dBm</td></tr>"
      "<tr><td>AP</td><td>%s, IP %s, %d client(s)</td></tr>"
      "<tr><td>AP clients</td><td>%s</td></tr>"
      "<tr><td>Last AP client</td><td>%s / %s</td></tr>"
      "<tr><td>MQTT</td><td>%s (%s)</td></tr>"
      "<tr><td>Packets</td><td>%lu valid, %lu invalid</td></tr>"
      "<tr><td>Last packet</td><td>%s</td></tr></table>",
      settings::setupAllowed()
          ? "<p><b>Not yet verified:</b> home WiFi or MQTT login has not succeeded so far. <a href=\"/config\">Edit setup</a></p>"
          : "",
      FIRMWARE_VERSION, FIRMWARE_BUILD, uptime, now, time_sync::isSynced() ? "NTP synced" : "NOT synced",
      wifi_manager::staConnected() ? "connected" : "disconnected", WiFi.localIP().toString().c_str(), WiFi.RSSI(),
      apSsid, WiFi.softAPIP().toString().c_str(), WiFi.softAPgetStationNum(),
      clients, s.lastClientMac, s.lastClientIp, s.mqttConnected ? "connected" : "disconnected",
      mqtt_publisher::stateText(),
      static_cast<unsigned long>(s.validPackets), static_cast<unsigned long>(s.invalidPackets), lastTime);

  if (s.haveTelemetry && n > 0 && static_cast<size_t>(n) < sizeof(page)) {
    n += snprintf(page + n, sizeof(page) - n,
        "<h2>Inverter %s (last packet %s ago)</h2><table>"
        "<tr><td>Model</td><td>%s (gateway id %s)</td></tr>"
        "<tr><td>AC power</td><td>%.2f W</td></tr>"
        "<tr><td>Internal bus voltage</td><td>%.2f V (not the grid voltage)</td></tr>"
        "<tr><td>AC frequency</td><td>%.2f Hz</td></tr>"
        "<tr><td>DC voltage (derived)</td><td>%.2f V</td></tr>"
        "<tr><td>DC current</td><td>%.2f A (input 1: %.1f A, input 2: %.1f A)</td></tr>"
        "<tr><td>DC power</td><td>%.2f W</td></tr>"
        "<tr><td>Efficiency</td><td>%.2f %%</td></tr>"
        "<tr><td>Temperature</td><td>%.2f &deg;C</td></tr>"
        "<tr><td>Daily energy</td><td>%.2f Wh</td></tr>"
        "<tr><td>Reactive power</td><td>%.2f var</td></tr>"
        "<tr><td>Status</td><td>%s / %s</td></tr>"
        "<tr><td>Operating mode</td><td>%s</td></tr>"
        "<tr><td>Version</td><td>%s (raw 0x%04x, flags 0x%04x)</td></tr>"
        "<tr><td>Raw</td><td><code>%s</code></td></tr></table>",
        t.serial_hex, age, t.model_name, t.gateway_id_hex, t.ac_power_w, t.bus_voltage_v, t.ac_freq_hz,
        t.dc_voltage_v, t.dc_current_a, t.dc_current_ch1_a, t.dc_current_ch2_a, t.dc_power_w, t.efficiency_percent, t.temperature_c, t.daily_energy_wh, t.reactive_power_var,
        t.status, t.error_state, t.operating_mode, t.version, t.version_raw, t.flags, s.lastRawHex);
  }
  if (n > 0 && static_cast<size_t>(n) < sizeof(page)) {
    n += snprintf(page + n, sizeof(page) - n, "<h2>Recent log</h2><pre style=\"font-size:.8em;overflow-x:auto\">");
    for (size_t i = 0; i < logCount() && static_cast<size_t>(n) < sizeof(page); ++i) {
      appendEscaped(page, sizeof(page), logLine(i));
      appendText(page, sizeof(page), "\n");
      n = static_cast<int>(strlen(page));
    }
    appendText(page, sizeof(page), "</pre></body></html>");
    n = static_cast<int>(strlen(page));
  }
  if (n < 0) n = 0;
  if (static_cast<size_t>(n) >= sizeof(page)) n = sizeof(page) - 1;
  sendResponse(200, "OK", "text/html", page, static_cast<size_t>(n));
}

// ---- Setup form (only served while not provisioned) ----

// Appends HTML-escaped `src` to `out`.
void appendEscaped(char* out, size_t outSize, const char* src) {
  size_t o = strlen(out);
  for (const char* p = src; *p != '\0' && o + 7 < outSize; ++p) {
    const char* rep = nullptr;
    switch (*p) {
      case '&': rep = "&amp;"; break;
      case '<': rep = "&lt;"; break;
      case '>': rep = "&gt;"; break;
      case '"': rep = "&quot;"; break;
      case '\'': rep = "&#39;"; break;
      default: break;
    }
    if (rep != nullptr) {
      const size_t n = strlen(rep);
      memcpy(out + o, rep, n);
      o += n;
    } else {
      out[o++] = *p;
    }
  }
  out[o] = '\0';
}

void appendText(char* out, size_t outSize, const char* text) {
  strlcat(out, text, outSize);
}

void appendField(char* out, size_t outSize, const char* label, const char* name, const char* value, bool password,
                 const char* hint) {
  appendText(out, outSize, "<label>");
  appendText(out, outSize, label);
  appendText(out, outSize, "<input name=\"");
  appendText(out, outSize, name);
  appendText(out, outSize, password ? "\" type=\"password\" placeholder=\"" : "\" value=\"");
  if (password) {
    appendText(out, outSize, value[0] ? "(unchanged)" : "");
  } else {
    appendEscaped(out, outSize, value);
  }
  appendText(out, outSize, "\" maxlength=\"64\">");
  if (hint != nullptr) {
    appendText(out, outSize, "<small>");
    appendText(out, outSize, hint);
    appendText(out, outSize, "</small>");
  }
  appendText(out, outSize, "</label>");
}

void sendSetupForm(const char* message) {
  static char page[4096];
  const Settings& st = settings::get();
  page[0] = '\0';
  appendText(page, sizeof(page),
             "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" "
             "content=\"width=device-width,initial-scale=1\"><title>NEP Gateway Setup</title><style>"
             "body{font-family:sans-serif;margin:2em;max-width:30em}label{display:block;margin:.8em 0}"
             "input{display:block;width:100%;padding:.4em;box-sizing:border-box}small{color:#666}"
             "h2{margin-top:1.5em;font-size:1.1em}button{padding:.6em 1.5em;margin-top:1em}"
             ".msg{background:#fee;border:1px solid #c66;padding:.6em}</style></head><body>"
             "<h1>NEP Gateway Setup</h1>");
  if (message != nullptr) {
    appendText(page, sizeof(page), "<p class=\"msg\">");
    appendEscaped(page, sizeof(page), message);
    appendText(page, sizeof(page), "</p>");
  }
  appendText(page, sizeof(page), "<form method=\"post\" action=\"/config\"><h2>Home WiFi</h2>");
  appendField(page, sizeof(page), "SSID", "sta_ssid", st.staSsid, false, "2.4 GHz network with internet access");
  appendField(page, sizeof(page), "Password", "sta_pass", st.staPass, true, nullptr);
  appendText(page, sizeof(page), "<h2>Access point for the inverter</h2>");
  appendField(page, sizeof(page), "SSID", "ap_ssid", st.apSsid, false, "Enter this in the inverter's WiFi setup");
  appendField(page, sizeof(page), "Password", "ap_pass", st.apPass, true, "At least 8 characters");
  appendText(page, sizeof(page), "<h2>MQTT broker</h2>");
  appendField(page, sizeof(page), "Host", "mqtt_host", st.mqttHost, false, "Home Assistant IP or hostname, empty = MQTT off");
  char port[8];
  snprintf(port, sizeof(port), "%u", static_cast<unsigned>(st.mqttPort));
  appendField(page, sizeof(page), "Port", "mqtt_port", port, false, nullptr);
  appendField(page, sizeof(page), "User", "mqtt_user", st.mqttUser, false, nullptr);
  appendField(page, sizeof(page), "Password", "mqtt_pass", st.mqttPass, true, nullptr);
  appendText(page, sizeof(page), "<h2>Over-the-air updates</h2>");
  appendField(page, sizeof(page), "OTA password", "ota_pass", st.otaPass, true, "Empty = OTA disabled");
  appendText(page, sizeof(page),
             "<button type=\"submit\">Save and restart</button></form>"
             "<p><small>This page disappears once the gateway has joined the home WiFi and the MQTT broker accepted the login. "
             "Hold BOOT while powering on to return to setup.</small></p></body></html>");
  sendResponse(200, "OK", "text/html", page, strlen(page));
}

// Decodes a URL-encoded value in place.
void urlDecode(char* s) {
  char* w = s;
  for (char* r = s; *r != '\0'; ++r) {
    if (*r == '+') {
      *w++ = ' ';
    } else if (*r == '%' && isxdigit(static_cast<unsigned char>(r[1])) && isxdigit(static_cast<unsigned char>(r[2]))) {
      char hex[3] = {r[1], r[2], '\0'};
      *w++ = static_cast<char>(strtol(hex, nullptr, 16));
      r += 2;
    } else {
      *w++ = *r;
    }
  }
  *w = '\0';
}

// Extracts form field `name` from the x-www-form-urlencoded body. Returns
// false if the field is absent. An empty value yields "".
bool formField(const char* body, const char* name, char* out, size_t outSize) {
  const size_t nameLen = strlen(name);
  const char* p = body;
  while (p != nullptr && *p != '\0') {
    const char* end = strchr(p, '&');
    const size_t pairLen = end ? static_cast<size_t>(end - p) : strlen(p);
    if (pairLen > nameLen && strncmp(p, name, nameLen) == 0 && p[nameLen] == '=') {
      const size_t valLen = pairLen - nameLen - 1;
      const size_t n = valLen < outSize - 1 ? valLen : outSize - 1;
      memcpy(out, p + nameLen + 1, n);
      out[n] = '\0';
      urlDecode(out);
      return true;
    }
    p = end ? end + 1 : nullptr;
  }
  return false;
}

// Copies a field into `dst`; for password fields an empty value keeps `dst`.
void takeField(const char* body, const char* name, char* dst, size_t dstSize, bool keepIfEmpty) {
  char tmp[128];
  if (!formField(body, name, tmp, sizeof(tmp))) return;
  if (tmp[0] == '\0' && keepIfEmpty) return;
  strlcpy(dst, tmp, dstSize);
}

void handleConfigPost() {
  char body[cfg::kHttpMaxBodyBytes + 1];
  memcpy(body, g_body, g_bodyLen);
  body[g_bodyLen] = '\0';

  Settings s = settings::get();
  takeField(body, "sta_ssid", s.staSsid, sizeof(s.staSsid), false);
  takeField(body, "sta_pass", s.staPass, sizeof(s.staPass), true);
  takeField(body, "ap_ssid", s.apSsid, sizeof(s.apSsid), false);
  takeField(body, "ap_pass", s.apPass, sizeof(s.apPass), true);
  takeField(body, "mqtt_host", s.mqttHost, sizeof(s.mqttHost), false);
  takeField(body, "mqtt_user", s.mqttUser, sizeof(s.mqttUser), false);
  takeField(body, "mqtt_pass", s.mqttPass, sizeof(s.mqttPass), true);
  takeField(body, "ota_pass", s.otaPass, sizeof(s.otaPass), true);
  char port[8];
  if (formField(body, "mqtt_port", port, sizeof(port))) {
    const long v = strtol(port, nullptr, 10);
    s.mqttPort = (v >= 1 && v <= 65535) ? static_cast<uint16_t>(v) : 0;
  }

  const char* error = nullptr;
  if (s.staSsid[0] == '\0') error = "Home WiFi SSID is required.";
  else if (s.apSsid[0] == '\0') error = "Access point SSID is required.";
  else if (strlen(s.apPass) < 8) error = "Access point password needs at least 8 characters.";
  else if (s.mqttPort == 0) error = "MQTT port must be between 1 and 65535.";
  if (error != nullptr) {
    LOG(kTag, "Setup form rejected: %s", error);
    sendSetupForm(error);
    return;
  }

  s.provisioned = false;  // verified again on the next successful STA connect
  if (!settings::save(s)) {
    sendSetupForm("Saving to flash failed.");
    return;
  }
  LOG(kTag, "Setup form accepted: STA '%s', AP '%s', MQTT %s:%u", s.staSsid, s.apSsid, s.mqttHost,
      static_cast<unsigned>(s.mqttPort));
  static char page[1024];
  page[0] = '\0';
  appendText(page, sizeof(page),
             "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>NEP Gateway Setup</title>"
             "<style>body{font-family:sans-serif;margin:2em;max-width:30em}</style></head><body>"
             "<h1>Saved</h1><p>The gateway restarts now and joins <b>");
  appendEscaped(page, sizeof(page), s.staSsid);
  appendText(page, sizeof(page), "</b>. Configure the inverter to use the access point <b>");
  appendEscaped(page, sizeof(page), s.apSsid);
  appendText(page, sizeof(page),
             "</b>.</p><p>If the WiFi or MQTT password was wrong, this setup page stays available at "
             "/config until both connections succeeded once.</p></body></html>");
  sendResponse(200, "OK", "text/html", page, strlen(page));
  g_state.restartAtMillis = millis() + 1500;
}

void handleRequest() {
  logRequest();
  const bool isGet = strcmp(g_method, "GET") == 0;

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
  } else if (strcmp(g_path, cfg::kHttpConfigPath) == 0 && (isGet || strcmp(g_method, "POST") == 0)) {
    if (!settings::setupAllowed()) {
      sendText(404, "Not Found", "setup is locked, hold BOOT for 3 s to reset");
    } else if (isGet) {
      sendSetupForm(nullptr);
    } else {
      handleConfigPost();
    }
  } else if (isGet && strcmp(g_path, "/") == 0) {
    if (!settings::configured()) {
      sendSetupForm(nullptr);
    } else {
      sendStatusPage();
    }
  } else if (isGet && strcmp(g_path, "/favicon.ico") == 0) {
    sendText(404, "Not Found", "");
  } else if (isGet && !settings::configured()) {
    // Setup mode: steer stray requests (captive-portal probes etc.) to the form.
    char location[64];
    snprintf(location, sizeof(location), "Location: http://%s/\r\n", wifi_manager::apIp().toString().c_str());
    sendResponse(302, "Found", "text/html", "", 0, location);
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
  g_quiet = false;
  strlcpy(g_peer, g_client.remoteIP().toString().c_str(), sizeof(g_peer));
  LOGV(kTag, "Connection from %s", g_peer);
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
