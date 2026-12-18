#include "gps_rate_monitor.h"

#include "../config.h"

float GpsRateMonitor::Stats::hz() const {
  return durationMs && samples > 1 ? (samples - 1) * 1000.0F / durationMs : 0;
}

float GpsRateMonitor::Stats::exactPercent() const {
  return intervals ? exactIntervals * 100.0F / intervals : 0;
}

float GpsRateMonitor::Stats::fixPercent() const {
  return totalSamples ? samples * 100.0F / totalSamples : 0;
}

bool GpsRateMonitor::Stats::passed() const {
  return !interrupted && durationMs >= config::kGpsRateWindowMs &&
      hz() >= (1000.0F / intervalMs) * 0.98F && intervals &&
      uint64_t(exactIntervals) * 100 >= uint64_t(intervals) * 99 &&
      maxReceiveGapMs <= intervalMs * 2.5F && discontinuities == 0 &&
      invalidFixes == 0;
}

void GpsRateMonitor::reset() {
  stats_ = Stats{};
  stats_.intervalMs = intervalMs_;
  warming_ = measuring_ = haveRmc_ = false;
  // Retain the last report until consumed, including across reconnects.
}

void GpsRateMonitor::finish(uint32_t nowMs, bool interrupted) {
  stats_.durationMs = nowMs - startedMs_;
  stats_.interrupted = interrupted;
  report_ = stats_;
  reportPending_ = true;
  measuring_ = false;
}

void GpsRateMonitor::onRmc(uint32_t epochMs, uint32_t nowMs, bool validFix) {
  onSample(epochMs, nowMs, validFix);
}

void GpsRateMonitor::onSample(uint32_t epochMs, uint32_t nowMs, bool validFix) {
  const uint32_t receiveGap = haveRmc_ ? nowMs - lastRmcMs_ : 0;
  if (!validFix) {
    if (measuring_) {
      if (receiveGap > stats_.maxReceiveGapMs) stats_.maxReceiveGapMs = receiveGap;
      ++stats_.totalSamples;
      ++stats_.invalidFixes;
    }
    else warming_ = false;
    haveRmc_ = true;
    lastRmcMs_ = nowMs;
    return;
  }
  if (!warming_ || (!measuring_ && receiveGap > 250)) {
    warming_ = true;
    warmupStartedMs_ = nowMs;
  }
  if (!measuring_ && nowMs - warmupStartedMs_ >= config::kGpsRateWarmupMs) {
    stats_ = Stats{};
    stats_.intervalMs = intervalMs_;
    measuring_ = true;
    startedMs_ = nowMs;
  }
  if (measuring_) {
    ++stats_.totalSamples;
    if (stats_.samples) {
      if (receiveGap > stats_.maxReceiveGapMs) stats_.maxReceiveGapMs = receiveGap;
      const uint32_t delta = (epochMs + 86400000U - lastEpochMs_) % 86400000U;
      stats_.lastUtcIntervalMs = delta;
      ++stats_.intervals;
      if (delta == intervalMs_) ++stats_.exactIntervals;
      if (delta > 43200000U || delta == 0) ++stats_.discontinuities;
      else if (delta > intervalMs_)
        stats_.missingEpochs += delta / intervalMs_ - 1;
    }
    ++stats_.samples;
    stats_.durationMs = nowMs - startedMs_;
  }
  haveRmc_ = true;
  lastRmcMs_ = nowMs;
  lastEpochMs_ = epochMs;
}

void GpsRateMonitor::update(uint32_t nowMs) {
  if (!measuring_) return;
  stats_.durationMs = nowMs - startedMs_;
  const uint32_t gap = nowMs - lastRmcMs_;
  if (gap > stats_.maxReceiveGapMs) stats_.maxReceiveGapMs = gap;
  if (stats_.durationMs >= config::kGpsRateWindowMs) finish(nowMs, false);
}

void GpsRateMonitor::disconnect(uint32_t nowMs) {
  update(nowMs);
  if (measuring_) finish(nowMs, true);
  reset();
}

bool GpsRateMonitor::takeReport(Stats& report) {
  if (!reportPending_) return false;
  report = report_;
  reportPending_ = false;
  return true;
}
