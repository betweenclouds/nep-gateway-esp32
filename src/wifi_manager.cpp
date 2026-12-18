#include "wifi_manager.h"

#include <WiFi.h>
#include <dhcpserver/dhcpserver.h>
#include <esp_netif.h>
#include <esp_wifi.h>

#include "config.h"
#include "gateway_state.h"
#include "log.h"
#include "settings.h"

namespace wifi_manager {

namespace {

const char* kTag = "wifi";
volatile bool g_staGotIp = false;
uint32_t g_lastReconnectAttempt = 0;

IPAddress ipFrom(const uint8_t (&o)[4]) { return IPAddress(o[0], o[1], o[2], o[3]); }

void macToStr(const uint8_t* mac, char* out, size_t n) {
  snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// Belt and braces: make sure the SoftAP DHCP server advertises the AP IP
// as DNS server, so the inverter resolves www.nepviewer.net through us.
void ensureApDhcpAdvertisesDns(const IPAddress& dns) {
  esp_netif_t* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (ap == nullptr) {
    LOG(kTag, "AP netif not found, cannot set DHCP DNS option");
    return;
  }
  esp_netif_dhcps_stop(ap);

  esp_netif_dns_info_t info = {};
  info.ip.type = ESP_IPADDR_TYPE_V4;
  info.ip.u_addr.ip4.addr = static_cast<uint32_t>(dns);
  esp_err_t err = esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &info);
  if (err != ESP_OK) LOG(kTag, "esp_netif_set_dns_info failed: %d", static_cast<int>(err));

  dhcps_offer_t offer = OFFER_DNS;
  err = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof(offer));
  if (err != ESP_OK) LOG(kTag, "esp_netif_dhcps_option(DNS) failed: %d", static_cast<int>(err));

  esp_netif_dhcps_start(ap);

  esp_netif_dns_info_t check = {};
  if (esp_netif_get_dns_info(ap, ESP_NETIF_DNS_MAIN, &check) == ESP_OK) {
    LOG(kTag, "AP DHCP advertises DNS server %s", IPAddress(check.ip.u_addr.ip4.addr).toString().c_str());
  }
}

void onWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  char mac[18];
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_START:
      LOG(kTag, "STA started");
      break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      LOG(kTag, "STA connected to '%s' on channel %d", settings::get().staSsid, static_cast<int>(WiFi.channel()));
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      LOG(kTag, "STA got IP %s (RSSI %d dBm)", WiFi.localIP().toString().c_str(), WiFi.RSSI());
      g_staGotIp = true;
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      LOG(kTag, "STA disconnected, reason %d", static_cast<int>(info.wifi_sta_disconnected.reason));
      break;
    case ARDUINO_EVENT_WIFI_AP_START:
      LOG(kTag, "AP started: SSID '%s', IP %s", settings::get().apSsid, WiFi.softAPIP().toString().c_str());
      break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      macToStr(info.wifi_ap_staconnected.mac, mac, sizeof(mac));
      LOG(kTag, "AP client joined: MAC %s (aid %d)", mac, static_cast<int>(info.wifi_ap_staconnected.aid));
      strlcpy(g_state.lastClientMac, mac, sizeof(g_state.lastClientMac));
      strlcpy(g_state.lastClientIp, "-", sizeof(g_state.lastClientIp));
      break;
    case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED: {
      const IPAddress ip(info.wifi_ap_staipassigned.ip.addr);
      macToStr(info.wifi_ap_staipassigned.mac, mac, sizeof(mac));
      LOG(kTag, "AP DHCP lease: MAC %s -> IP %s", mac, ip.toString().c_str());
      strlcpy(g_state.lastClientMac, mac, sizeof(g_state.lastClientMac));
      strlcpy(g_state.lastClientIp, ip.toString().c_str(), sizeof(g_state.lastClientIp));
      break;
    }
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
      macToStr(info.wifi_ap_stadisconnected.mac, mac, sizeof(mac));
      LOG(kTag, "AP client left: MAC %s", mac);
      break;
    default:
      break;
  }
}

}  // namespace

void begin() {
#ifdef WIFI_ANT_CONFIG
  // XIAO ESP32-C6 antenna switch (the variant already enabled the RF path).
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, cfg::kUseExternalAntenna ? HIGH : LOW);
  LOG(kTag, "Using %s antenna", cfg::kUseExternalAntenna ? "external" : "on-board");
#endif

  WiFi.onEvent(onWifiEvent);
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);

  // --- Access point for the inverter ---
  const IPAddress ap = ipFrom(cfg::kApIp);
  const IPAddress mask = ipFrom(cfg::kApNetmask);
  const IPAddress lease = ipFrom(cfg::kApLeaseStart);
  // Channel 1 is only the initial value: in AP+STA mode the AP always
  // follows the channel of the station connection.
  const Settings& st = settings::get();
  if (!WiFi.softAP(st.apSsid, st.apPass, 1, 0, cfg::kApMaxClients)) {
    LOG(kTag, "softAP() failed");
  }
  // Core 3.x+/4.x: the 5th argument is the DNS server handed out via DHCP.
  if (!WiFi.softAPConfig(ap, ap, mask, lease, ap)) {
    LOG(kTag, "softAPConfig() failed");
  }
  ensureApDhcpAdvertisesDns(ap);
  LOG(kTag, "AP IP %s, DHCP leases from %s, max %u clients", WiFi.softAPIP().toString().c_str(),
      lease.toString().c_str(), static_cast<unsigned>(cfg::kApMaxClients));

  if (!WiFi.setTxPower(static_cast<wifi_power_t>(cfg::kWifiTxPower))) {
    LOG(kTag, "setTxPower(%d) failed", cfg::kWifiTxPower);
  }
  LOG(kTag, "TX power %.1f dBm", static_cast<int>(WiFi.getTxPower()) / 4.0f);

  // --- Station in the home WiFi ---
  if (!settings::configured()) {
    LOG(kTag, "No home WiFi configured: setup mode, open http://%s/ from the AP", ap.toString().c_str());
    return;
  }
  WiFi.setAutoReconnect(true);
  WiFi.begin(st.staSsid, st.staPass);
  LOG(kTag, "Connecting STA to '%s'...", st.staSsid);
}

void loop() {
  if (!settings::configured() || WiFi.status() == WL_CONNECTED) return;
  const uint32_t now = millis();
  if (now - g_lastReconnectAttempt < cfg::kStaReconnectIntervalMs) return;
  g_lastReconnectAttempt = now;
  LOG(kTag, "STA not connected, retrying...");
  WiFi.reconnect();
}

IPAddress apIp() { return WiFi.softAPIP(); }

size_t apClients(ApClient* out, size_t max) {
  wifi_sta_list_t list = {};
  if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) return 0;
  size_t n = 0;
  for (int i = 0; i < list.num && n < max; ++i) {
    macToStr(list.sta[i].mac, out[n].mac, sizeof(out[n].mac));
    out[n].rssi = list.sta[i].rssi;
    ++n;
  }
  return n;
}
bool staConnected() { return WiFi.status() == WL_CONNECTED; }

bool takeStaGotIpFlag() {
  if (!g_staGotIp) return false;
  g_staGotIp = false;
  return true;
}

}  // namespace wifi_manager
