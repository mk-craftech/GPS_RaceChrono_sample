#pragma once

#include <array>
#include <atomic>
#include <stdint.h>

#include "../config.h"
#include "device_name.h"
#include "racechrono_gps.h"

class NimBLECharacteristic;
class NimBLEConnInfo;
class NimBLEServer;

class BleRaceChrono {
 public:
  struct ConnectionDiagnostics {
    uint32_t revision;
    uint32_t intervalUs;
    uint16_t latency;
    uint16_t timeoutMs;
    uint16_t mtu;
    int requestResult;
    uint32_t requestAttempts;
  };

  void begin();
  void publish(const RaceChronoGps::Packets& packets);
  void service(uint32_t nowMs);
  ConnectionDiagnostics connectionDiagnostics() const;

  const char* deviceName() const { return deviceName_; }

  bool connected() const { return connected_; }
  bool mainNotifyEnabled() const { return mainNotifyEnabled_; }

  void handleConnect(NimBLEConnInfo& info);
  void handleConnectionUpdate(NimBLEConnInfo& info);
  void handleDisconnect();
  void handleSubscription(NimBLECharacteristic* characteristic, uint16_t value);

 private:
  char deviceName_[sizeof(config::kBleDeviceNamePrefix) + kDeviceIdLength] = {};
  NimBLEServer* server_ = nullptr;
  NimBLECharacteristic* mainCharacteristic_ = nullptr;
  NimBLECharacteristic* timeCharacteristic_ = nullptr;
  volatile bool connected_ = false;
  volatile bool mainNotifyEnabled_ = false;
  volatile bool timeNotifyEnabled_ = false;
  std::atomic<uint16_t> connectionHandle_{UINT16_MAX};
  std::atomic<uint32_t> connectedAtMs_{0};
  std::atomic<bool> requestPending_{false};
  std::atomic<uint32_t> revision_{0};
  std::atomic<uint32_t> intervalUs_{0};
  std::atomic<uint16_t> latency_{0};
  std::atomic<uint16_t> timeoutMs_{0};
  std::atomic<uint16_t> mtu_{0};
  std::atomic<int> requestResult_{-1};
  std::atomic<uint32_t> requestAttempts_{0};
};
