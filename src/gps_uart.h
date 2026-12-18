#pragma once
#include <Arduino.h>
#include "../config.h"
#include "gps_data.h"
#include "nmea_parser.h"
#include "ubx_configurator.h"

class GpsUart {
 public:
  enum class State : uint8_t { Scanning, SwitchingBaud, Configuring, Running, RetryWait };
  explicit GpsUart(HardwareSerial& serial) : serial_(serial) {}
  void begin(uint32_t nowMs);
  void update(uint32_t nowMs);
  bool select(uint8_t mode, Correction correction, uint32_t nowMs);
  int available() const { return ready() ? serial_.available() : 0; }
  int read();
  void noteValidSentence(uint32_t nowMs) { lastNmeaMs_ = nowMs; }
  bool takeConfigReport(UbxConfigurator::Report& r) { return configurator_.takeReport(r); }
  bool configurationSucceeded() const { return configurator_.succeeded(); }
  unsigned configFailureCount() const { return configurator_.failures(); }
  const UbxConfigurator& configurator() const { return configurator_; }
  const char* version() const { return configurator_.version(); }
  bool highPerformanceKnown() const { return configurator_.highPerformanceKnown(); }
  bool highPerformance() const { return configurator_.highPerformance(); }
  uint8_t mode() const { return mode_; }
  Correction correction() const { return correction_; }
  uint16_t intervalMs() const { return UbxConfigurator::intervalMs(mode_); }
  State state() const { return state_; }
  bool ready() const { return state_ == State::Running; }
  bool error() const { return state_ == State::RetryWait; }
  uint32_t baud() const { return activeBaud_; }
  uint32_t receivedByteCount() const { return receivedByteCount_; }
  uint32_t probeChecksumErrorCount() const { return probeParser_.checksumErrorCount(); }
  uint32_t probeOverflowCount() const { return probeParser_.overflowCount(); }
  uint32_t binaryChecksumErrorCount() const { return binaryParser_.checksumErrorCount(); }
  uint32_t binaryOverflowCount() const { return binaryParser_.overflowCount(); }
  uint32_t correctionUsedCount() const { return correctionUsedCount_; }
  uint32_t correctionObservedCount() const { return correctionObservedCount_; }
  uint32_t correctionEpochMs() const { return correctionEpochMs_; }
  uint32_t correctionAgeMs(uint32_t nowMs) const { return correctionSeen_ ? nowMs - correctionSeenMs_ : UINT32_MAX; }
 private:
  HardwareSerial& serial_;
  NmeaParser probeParser_;
  GPSData probeData_;
  UbxParser binaryParser_;
  UbxConfigurator configurator_;
  State state_ = State::Scanning;
  uint8_t mode_ = 0;
  Correction correction_ = Correction::Off;
  size_t candidateIndex_ = 0;
  uint32_t activeBaud_ = 0, stateStartedMs_ = 0, lastNmeaMs_ = 0;
  uint32_t receivedByteCount_ = 0, correctionUsedCount_ = 0, correctionObservedCount_ = 0;
  uint32_t correctionEpochMs_ = 0, correctionSeenMs_ = 0;
  bool correctionSeen_ = false;
  bool nmeaLine_ = false;
  void scan(uint32_t nowMs);
  void openAt(uint32_t baud);
  void configure(uint32_t nowMs);
  void feed(uint8_t byte, uint32_t nowMs, bool probe);
  void send(const UbxMessage& message);
};
