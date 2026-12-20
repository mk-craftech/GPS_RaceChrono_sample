#pragma once
#include "ubx_protocol.h"

enum class Correction : uint8_t { Off, Sbas, Slas };

class UbxConfigurator {
 public:
  enum class Result : uint8_t { Verified, Nak, Timeout, Mismatch, Unsupported };
  struct Report { const char* name; uint32_t key; uint32_t requested; uint32_t actual; Result result; };
  static constexpr uint32_t kTimeoutMs = 1000;
  static constexpr uint8_t kMaxQueryAttempts = 3;
  void begin(uint8_t mode, Correction correction, uint32_t nowMs);
  const UbxMessage* pendingCommand() const { return pending_ ? &command_ : nullptr; }
  void markSent(uint32_t nowMs) {
    pending_ = false; awaiting_ = true; sentAtMs_ = nowMs; ++queryAttempts_;
  }
  void onMessage(const UbxMessage& message, uint32_t nowMs);
  void update(uint32_t nowMs);
  bool takeReport(Report& report);
  bool complete() const { return stage_ == Stage::Complete; }
  // OTP clock inspection is diagnostic only. Normal receiver configuration
  // can still be applied and verified when that private layer is unreadable.
  bool succeeded() const { return complete() && failures_ == 0 && compatible_; }
  unsigned failures() const { return failures_; }
  const char* lastFailureName() const { return lastFailureName_; }
  uint32_t lastFailureKey() const { return lastFailureKey_; }
  uint32_t lastFailureRequested() const { return lastFailureRequested_; }
  uint32_t lastFailureActual() const { return lastFailureActual_; }
  Result lastFailureResult() const { return lastFailureResult_; }
  bool compatible() const { return compatible_; }
  bool highPerformance() const { return highPerformance_; }
  bool highPerformanceKnown() const { return clockKnown_; }
  const char* version() const { return version_; }
  uint8_t mode() const { return mode_; }
  Correction correction() const { return correction_; }
  static uint16_t intervalMs(uint8_t mode) { return mode == 0 ? 40 : mode == 1 ? 50 : 100; }
 private:
  struct Item { const char* name; uint32_t key; uint32_t value; uint8_t width; };
  static constexpr size_t kMaxItems = 52;
  enum class Stage : uint8_t { Version, Clock, Set, Verify, Complete };
  Stage stage_ = Stage::Complete;
  Item items_[kMaxItems] = {};
  size_t count_ = 0, index_ = 0;
  UbxMessage command_;
  bool pending_ = false, awaiting_ = false, compatible_ = false;
  bool cooldown_ = false;
  bool clockKnown_ = false, highPerformance_ = false;
  uint32_t sentAtMs_ = 0;
  uint32_t cooldownUntilMs_ = 0;
  unsigned failures_ = 0;
  uint8_t mode_ = 0;
  uint8_t queryAttempts_ = 0;
  Correction correction_ = Correction::Off;
  char version_[80] = {};
  Report reports_[kMaxItems] = {};
  size_t reportCount_ = 0, reportRead_ = 0;
  const char* lastFailureName_ = "none";
  uint32_t lastFailureKey_ = 0;
  uint32_t lastFailureRequested_ = 0;
  uint32_t lastFailureActual_ = 0;
  Result lastFailureResult_ = Result::Verified;
  void add(const char* name, uint32_t key, uint32_t value);
  void makeCommand();
  void finishItem(Result result, uint32_t actual = 0);
  void nextItem();
};
