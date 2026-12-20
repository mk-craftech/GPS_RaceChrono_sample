#include "../config.h"

#if ENABLE_RACECHRONO_DIY

#include "racechrono_diy.h"

#include <NimBLEDevice.h>
#include <Arduino.h>
#include <esp_mac.h>
#include <cstdio>

#include "../config.h"

namespace {

constexpr uint16_t kRaceChronoServiceUuid = 0x1FF8;
constexpr uint16_t kGpsMainUuid = 0x0003;
constexpr uint16_t kGpsTimeUuid = 0x0004;
// Experimental multi-device profile. Notifications remain at the GNSS rate.
// Connection interval units are 1.25 ms; the central chooses the actual value.
constexpr uint16_t kConnIntervalMin = 6;   // 7.5 ms
constexpr uint16_t kConnIntervalMax = 18;  // 22.5 ms
constexpr uint16_t kConnLatency = 0;
constexpr uint16_t kConnTimeout = 400;  // 4 s, in 10 ms units
constexpr uint32_t kConnRequestDelayMs = 1000;

BleRaceChrono* gOwner = nullptr;

class ServerCallbacks final : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    if (gOwner != nullptr) gOwner->handleConnect(info);
  }

  void onConnParamsUpdate(NimBLEConnInfo& info) override {
    if (gOwner != nullptr) gOwner->handleConnectionUpdate(info);
  }

  void onMTUChange(uint16_t, NimBLEConnInfo& info) override {
    if (gOwner != nullptr) gOwner->handleConnectionUpdate(info);
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    if (gOwner != nullptr) gOwner->handleDisconnect();
  }
};

class CharacteristicCallbacks final : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic* characteristic, NimBLEConnInfo&,
                   uint16_t value) override {
    if (gOwner != nullptr) gOwner->handleSubscription(characteristic, value);
  }
};

ServerCallbacks gServerCallbacks;
CharacteristicCallbacks gCharacteristicCallbacks;

}  // namespace

void BleRaceChrono::begin() {
  gOwner = this;
  // Read MAC-48 explicitly: ESP.getEfuseMac() returns EUI-64 on ESP32-C6,
  // where bytes 3 and 4 are the fixed FF:FE extension, not the device ID.
  uint8_t mac[6];
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_EFUSE_FACTORY));
  std::snprintf(deviceName_, sizeof(deviceName_), "%s%02X%02X%02X",
                config::kBleDeviceNamePrefix,
                static_cast<unsigned>(mac[3]),
                static_cast<unsigned>(mac[4]),
                static_cast<unsigned>(mac[5]));
  NimBLEDevice::init(deviceName_);
  server_ = NimBLEDevice::createServer();
  server_->setCallbacks(&gServerCallbacks);
  server_->advertiseOnDisconnect(true);

  NimBLEService* service = server_->createService(kRaceChronoServiceUuid);
  mainCharacteristic_ = service->createCharacteristic(
      kGpsMainUuid, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY, 20);
  timeCharacteristic_ = service->createCharacteristic(
      kGpsTimeUuid, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY, 3);
  mainCharacteristic_->setCallbacks(&gCharacteristicCallbacks);
  timeCharacteristic_->setCallbacks(&gCharacteristicCallbacks);

  const RaceChronoGps::MainPacket initialMain = {
      0, 0, 0, 0x3F, 0x7F, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF,
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  const RaceChronoGps::TimePacket initialTime = {0, 0, 0};
  mainCharacteristic_->setValue(initialMain.data(), initialMain.size());
  timeCharacteristic_->setValue(initialTime.data(), initialTime.size());
  NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
  advertising->setName(deviceName_);
  advertising->addServiceUUID(service->getUUID());
  advertising->setPreferredParams(kConnIntervalMin, kConnIntervalMax);
  advertising->enableScanResponse(true);
  advertising->start();
}

void BleRaceChrono::publish(const RaceChronoGps::Packets& packets) {
  if (mainCharacteristic_ == nullptr || timeCharacteristic_ == nullptr) return;

  // Update readable values before notifying so both characteristics expose the
  // same sync bits during an hour/date transition.
  timeCharacteristic_->setValue(packets.time.data(), packets.time.size());
  mainCharacteristic_->setValue(packets.main.data(), packets.main.size());

  if (connected_ && packets.timeChanged && timeNotifyEnabled_) {
    timeCharacteristic_->notify();
  }
  if (connected_ && mainNotifyEnabled_) {
    mainCharacteristic_->notify();
  }
}

void BleRaceChrono::handleConnect(NimBLEConnInfo& info) {
  connectionHandle_ = info.getConnHandle();
  connectedAtMs_ = millis();
  requestResult_ = -1;  // Request not submitted yet.
  requestAttempts_ = 0;
  handleConnectionUpdate(info);
  connected_ = true;
  requestPending_ = true;
}

void BleRaceChrono::handleConnectionUpdate(NimBLEConnInfo& info) {
  if (info.getConnHandle() != connectionHandle_.load()) return;
  intervalUs_ = static_cast<uint32_t>(info.getConnInterval()) * 1250U;
  latency_ = info.getConnLatency();
  timeoutMs_ = info.getConnTimeout() * 10U;
  mtu_ = info.getMTU();
  ++revision_;
}

void BleRaceChrono::service(uint32_t nowMs) {
  if (!connected_ || !mainNotifyEnabled_ || !requestPending_.load() ||
      static_cast<uint32_t>(nowMs - connectedAtMs_.load()) < kConnRequestDelayMs) return;
  if (!requestPending_.exchange(false)) return;

  // Run after discovery/subscription rather than submitting another procedure
  // directly from the connect callback. Match NimBLEServer::updateConnParams,
  // but retain the result so a queued request is not mistaken for acceptance.
  ble_gap_upd_params params = {};
  params.itvl_min = kConnIntervalMin;
  params.itvl_max = kConnIntervalMax;
  params.latency = kConnLatency;
  params.supervision_timeout = kConnTimeout;
  params.min_ce_len = BLE_GAP_INITIAL_CONN_MIN_CE_LEN;
  params.max_ce_len = BLE_GAP_INITIAL_CONN_MAX_CE_LEN;
  const int result = ble_gap_update_params(connectionHandle_.load(), &params);
  requestResult_ = result;
  const uint32_t attempts = ++requestAttempts_;
  // Busy means no request was submitted. Retry at most twice, one second apart.
  if (result == BLE_HS_EBUSY && attempts < 3 && connected_) {
    connectedAtMs_ = nowMs;
    requestPending_ = true;
  }
  ++revision_;
}

BleRaceChrono::ConnectionDiagnostics BleRaceChrono::connectionDiagnostics() const {
  return {revision_.load(), intervalUs_.load(), latency_.load(), timeoutMs_.load(),
          mtu_.load(), requestResult_.load(), requestAttempts_.load()};
}

void BleRaceChrono::handleDisconnect() {
  connected_ = false;
  requestPending_ = false;
  connectionHandle_ = UINT16_MAX;
  intervalUs_ = 0;
  latency_ = timeoutMs_ = mtu_ = 0;
  ++revision_;
  mainNotifyEnabled_ = false;
  timeNotifyEnabled_ = false;
}

void BleRaceChrono::handleSubscription(NimBLECharacteristic* characteristic,
                                       uint16_t value) {
  const bool notifications = (value & 0x01U) != 0;
  if (characteristic == mainCharacteristic_) {
    mainNotifyEnabled_ = notifications;
  } else if (characteristic == timeCharacteristic_) {
    timeNotifyEnabled_ = notifications;
  }
}

#endif
