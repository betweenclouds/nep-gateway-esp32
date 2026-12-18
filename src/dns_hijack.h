// Wildcard DNS: every query (notably www.nepviewer.net) resolves to the AP IP.
#pragma once

#include <IPAddress.h>

namespace dns_hijack {

void begin(const IPAddress& apIp);
void loop();

}  // namespace dns_hijack
