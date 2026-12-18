#include "dns_hijack.h"

#include <DNSServer.h>

#include "config.h"
#include "log.h"

namespace dns_hijack {

namespace {
DNSServer g_dns;
}

void begin(const IPAddress& apIp) {
  g_dns.setTTL(60);
  // The core's DNSServer is UDP-socket based and answers from a background
  // task; it listens on all interfaces, which is harmless here.
  if (g_dns.start(cfg::kDnsPort, "*", apIp)) {
    LOG("dns", "Wildcard DNS started, all names -> %s", apIp.toString().c_str());
  } else {
    LOG("dns", "DNS server failed to start");
  }
}

void loop() {
  // No-op on Arduino core >= 3 (async); kept for older cores.
  g_dns.processNextRequest();
}

}  // namespace dns_hijack
