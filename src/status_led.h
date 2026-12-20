#pragma once
#include <stdint.h>

class StatusLed {
 public:
  void notify(uint8_t number, uint32_t now) {
    if (number < 1 || number > 3) return;
    number_ = number; started_ = now;
  }
  bool on(uint32_t now, bool fixed) {
    if (number_) {
      const uint32_t dt = now - started_;
      if (dt < 1000) return false;
      if (dt < 1000U + number_ * 1000U) return (dt - 1000) % 1000 < 500;
      number_ = 0; normalStarted_ = now;
    }
    // Leave two full seconds dark after the last 100 ms pulse.
    const uint32_t period = fixed ? 2100U : 2300U;
    const uint32_t phase = (now - normalStarted_) % period;
    return phase < 100 || (!fixed && phase >= 200 && phase < 300);
  }
 private:
  uint8_t number_ = 0;
  uint32_t started_ = 0, normalStarted_ = 0;
};
