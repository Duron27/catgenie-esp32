#include "improv.h"

namespace improv {

static uint8_t sum(const uint8_t *d, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s += d[i];
  return s;
}

Request parse(const uint8_t *d, size_t n) {
  Request r;
  if (n < 3 || n != (size_t)d[1] + 3 || sum(d, n - 1) != d[n - 1]) { r.error = BAD_PACKET; return r; }
  r.command = d[0];
  const uint8_t *p = d + 2, *end = d + 2 + d[1];
  if (r.command == WIFI) {
    if (p >= end || p + 1 + *p >= end) { r.error = BAD_PACKET; return r; }
    r.ssid.assign((const char *)p + 1, *p);
    p += 1 + *p;
    if (p + 1 + *p != end) { r.error = BAD_PACKET; return r; }
    r.pass.assign((const char *)p + 1, *p);
    // A Wi-Fi network name has 1 to 32 bytes, a WPA password 8 to 63, or none for an open network.
    if (r.ssid.empty() || r.ssid.size() > 32 || (!r.pass.empty() && (r.pass.size() < 8 || r.pass.size() > 63)))
      r.error = NO_CONNECT;
  } else if (r.command != DEVICE_INFO) {
    r.error = UNKNOWN_COMMAND;
  }
  return r;
}

std::string result(uint8_t command, const std::vector<std::string> &strings) {
  std::string out{(char)command, 0};
  for (auto &s : strings) { out += (char)s.size(); out += s; }
  out[1] = (char)(out.size() - 2);
  out += (char)sum((const uint8_t *)out.data(), out.size());
  return out;
}

}  // namespace improv
