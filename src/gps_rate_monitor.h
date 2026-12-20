#pragma once

#include <stdint.h>

class GpsRateMonitor {
 public:
  struct Stats {
    uint32_t durationMs = 0;
    uint32_t samples = 0;
    uint32_t totalSamples = 0;
    uint32_t invalidFixes = 0;
    uint32_t intervals = 0;
    uint32_t exactIntervals = 0;
    uint32_t lastUtcIntervalMs = 0;
    uint32_t missingEpochs = 0;
    uint32_t maxReceiveGapMs = 0;
    uint32_t discontinuities = 0;
    uint16_t intervalMs = 100;
    bool interrupted = false;
    float hz() const;
    float exactPercent() const;
    float fixPercent() const;
    bool passed() const;
  };
  void reset();
  void setInterval(uint16_t intervalMs) { intervalMs_ = intervalMs; reset(); }
  void onRmc(uint32_t epochMs, uint32_t nowMs, bool validFix);
  // Each instance monitors one stream, including GGA position epochs.
  void onSample(uint32_t epochMs, uint32_t nowMs, bool validFix);
  void update(uint32_t nowMs);
  void disconnect(uint32_t nowMs);
  const Stats& stats() const { return stats_; }
  bool measuring() const { return measuring_; }
  bool takeReport(Stats& report);

 private:
  Stats stats_;
  Stats report_;
  bool reportPending_ = false;
  bool warming_ = false;
  bool measuring_ = false;
  bool haveRmc_ = false;
  uint32_t warmupStartedMs_ = 0;
  uint32_t startedMs_ = 0;
  uint32_t lastRmcMs_ = 0;
  uint32_t lastEpochMs_ = 0;
  uint16_t intervalMs_ = 100;
  void finish(uint32_t nowMs, bool interrupted);
};
