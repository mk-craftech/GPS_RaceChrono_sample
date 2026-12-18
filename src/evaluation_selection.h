#pragma once

#include "ubx_configurator.h"

class EvaluationSelection {
 public:
  enum class Action : uint8_t { None, Save, Restore, RestoreFailed };
  static uint8_t profile(uint8_t mode, Correction correction) {
    return uint8_t(mode | (uint8_t(correction) << 2));
  }
  static bool validProfile(uint8_t packed) { return packed < 12; }
  static uint8_t profileMode(uint8_t packed) { const uint8_t mode = packed & 3; return mode == 3 ? 2 : mode; }
  static Correction profileCorrection(uint8_t packed) { return Correction(packed >> 2); }
  void requested(bool saveOnSuccess = true) {
    pendingSave_ = saveOnSuccess; restoring_ = false;
  }
  Action completed(bool success, uint8_t mode, Correction correction) {
    if (success) {
      verifiedMode_ = mode; verifiedCorrection_ = correction;
      haveVerified_ = true; restoring_ = false;
      const Action action = pendingSave_ ? Action::Save : Action::None;
      pendingSave_ = false;
      return action;
    }
    pendingSave_ = false;
    if (restoring_) { restoring_ = false; return Action::RestoreFailed; }
    if (!haveVerified_) return Action::None;
    restoring_ = true;
    return Action::Restore;
  }
  uint8_t verifiedMode() const { return verifiedMode_; }
  Correction verifiedCorrection() const { return verifiedCorrection_; }
 private:
  bool pendingSave_ = false, restoring_ = false, haveVerified_ = false;
  uint8_t verifiedMode_ = 0;
  Correction verifiedCorrection_ = Correction::Off;
};
