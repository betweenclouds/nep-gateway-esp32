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
  // The core's DNSServer answers from its own task, nothing to poll in loop().
  // It listens on all interfaces, which is harmless here.
  if (g_dns.start(cfg::kDnsPort, "*", apIp)) {
    LOG("dns", "Wildcard DNS started, all names -> %s", apIp.toString().c_str());
  } else {
    LOG("dns", "DNS server failed to start");
  }
}

}  // namespace dns_hijack
