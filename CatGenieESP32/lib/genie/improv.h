// Improv Wi-Fi over Bluetooth: the packets only. See https://www.improv-wifi.com/ble/
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace improv {

enum State : uint8_t { AUTH_REQUIRED = 1, AUTHORIZED = 2, PROVISIONING = 3, PROVISIONED = 4 };
enum Error : uint8_t { NONE = 0, BAD_PACKET = 1, UNKNOWN_COMMAND = 2, NO_CONNECT = 3, NOT_AUTHORIZED = 4, UNKNOWN = 0xFF };
enum Command : uint8_t { WIFI = 1, IDENTIFY = 2, DEVICE_INFO = 3 };

struct Request {
  uint8_t command = 0;
  Error error = NONE;            // when not NONE, nothing else is valid
  std::string ssid, pass;        // WIFI only
};

// Reads one RPC packet: command, length, data, checksum.
Request parse(const uint8_t *data, size_t size);
// Builds an RPC result: command, length, then each string with its length, checksum.
std::string result(uint8_t command, const std::vector<std::string> &strings);

}  // namespace improv
