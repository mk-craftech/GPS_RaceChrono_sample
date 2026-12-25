#pragma once

#include <cstdio>
#include <esp_mac.h>

constexpr size_t kDeviceIdLength = 6;

inline void formatDeviceName(char* name, size_t size, const char* prefix) {
  // Use the factory MAC-48. ESP.getEfuseMac() returns EUI-64 on ESP32-C6.
  uint8_t mac[6];
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_EFUSE_FACTORY));
  std::snprintf(name, size, "%s%02X%02X%02X", prefix,
                static_cast<unsigned>(mac[3]), static_cast<unsigned>(mac[4]),
                static_cast<unsigned>(mac[5]));
}
