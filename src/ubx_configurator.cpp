#include "ubx_configurator.h"
#include <cstring>

namespace {
constexpr uint32_t GPS = 0x1031001f, GPS_L1 = 0x10310001;
constexpr uint32_t SBAS = 0x10310020, SBAS_L1 = 0x10310005;
constexpr uint32_t GAL = 0x10310021, GAL_E1 = 0x10310007;
constexpr uint32_t BDS = 0x10310022, B1I = 0x1031000d, B1C = 0x1031000f;
constexpr uint32_t QZSS = 0x10310024, QZ_L1 = 0x10310012, QZ_L1S = 0x10310014;
constexpr uint32_t GLO = 0x10310025, GLO_L1 = 0x10310018;
constexpr uint32_t RATE = 0x30210001, NAV = 0x30210002;
constexpr uint32_t SBAS_DIFF = 0x10360004, SLAS_DIFF = 0x10370005;
constexpr uint32_t SBAS_TEST = 0x10360002, SLAS_TEST = 0x10370006, SLAS_RAIM = 0x10370007;
constexpr uint32_t DYNMODEL = 0x20110021, HOLD = 0x20250038;
constexpr uint32_t LPVEL = 0x10220003, LPCOG = 0x10220004, USECOG = 0x10220002;
constexpr uint32_t CPU_CLOCK = 0x40a40001;
constexpr uint32_t kClockKeys[] = {CPU_CLOCK, 0x40a40003, 0x40a40005, 0x40a4000a};
constexpr uint32_t kHighClock[] = {0x0b71b000, 0x0b71b000, 0x0b71b000, 0x05b8d800};
}

void UbxConfigurator::add(const char* name, uint32_t key, uint32_t value) {
  const uint8_t type = uint8_t(key >> 28);
  if (count_ < kMaxItems) items_[count_++] = {name, key, value, uint8_t(type <= 2 ? 1 : 1u << (type - 2))};
}

void UbxConfigurator::begin(uint8_t mode, Correction correction, uint32_t) {
  mode_ = mode < 3 ? mode : 0; correction_ = correction;
  count_ = index_ = reportCount_ = reportRead_ = failures_ = 0;
  lastFailureName_ = "none";
  lastFailureKey_ = lastFailureRequested_ = lastFailureActual_ = 0;
  lastFailureResult_ = Result::Verified;
  compatible_ = clockKnown_ = false; highPerformance_ = true;
  queryAttempts_ = 0;
  cooldown_ = false;
  version_[0] = 0;
  // Hold navigation at 10 Hz while constellation settings reset the GNSS
  // subsystem, then select the requested high rate after output is trimmed.
  add("rate_nav", NAV, 1); add("rate_setup", RATE, 100);
  add("gps", GPS, 1); add("gps_l1", GPS_L1, 1);
  add("qzss", QZSS, 1); add("qzss_l1", QZ_L1, 1);
  // Clear mutually exclusive BeiDou B1I/B1C and GLONASS before enabling the
  // next profile. GNSS resets after these changes; GPS remains available.
  add("b1i_clear", B1I, 0); add("b1c_clear", B1C, 0);
  add("glo_l1_clear", GLO_L1, 0); add("glo_clear", GLO, 0);
  add("galileo", GAL, mode_ >= 1); add("galileo_e1", GAL_E1, mode_ >= 1);
  add("beidou", BDS, mode_ >= 2); add("b1i", B1I, 0);
  add("b1c", B1C, mode_ == 2); add("glonass", GLO, mode_ == 2);
  add("glonass_l1", GLO_L1, mode_ == 2);
  add("sbas", SBAS, correction_ == Correction::Sbas);
  add("sbas_l1", SBAS_L1, correction_ == Correction::Sbas);
  add("qzss_l1s", QZ_L1S, correction_ == Correction::Slas);
  add("sbas_diff", SBAS_DIFF, correction_ == Correction::Sbas);
  add("slas_diff", SLAS_DIFF, correction_ == Correction::Slas);
  add("sbas_testmode", SBAS_TEST, 0);
  add("slas_testmode", SLAS_TEST, 0);
  add("slas_raim_uncorr", SLAS_RAIM, 0);
  add("automotive", DYNMODEL, 4);
  add("static_hold", HOLD, 0); add("velocity_filter", LPVEL, 0);
  add("heading_filter", LPCOG, 0); add("low_speed_cog", USECOG, 0);
  add("nmea_gga", 0x209100bb, 1); add("nmea_rmc", 0x209100ac, 1);
  const uint32_t oneHz = 1000U / intervalMs(mode_);
  add("nmea_gsa", 0x209100c0, oneHz);
  add("nmea_gsv", 0x209100c5, oneHz);
  add("nmea_gll", 0x209100ca, 0); add("nmea_vtg", 0x209100b1, 0);
  add("nmea_zda", 0x209100d9, 0); add("nmea_gst", 0x209100d4, oneHz);
  add("ubx_pvt", 0x20910007, 0);
  // One compact diagnostic message per second, with each report checked against UTC.
  add("ubx_sig", 0x20910346, mode_ < 2 ? 20 : 10);
  add("ubx_sbas", 0x2091006b, correction_ == Correction::Sbas ? (mode_ < 2 ? 20 : 10) : 0);
  add("ubx_slas", 0x20910337, correction_ == Correction::Slas ? (mode_ < 2 ? 20 : 10) : 0);
  add("rate_meas", RATE, intervalMs(mode_));
  stage_ = Stage::Version; awaiting_ = false; makeCommand();
}

void UbxConfigurator::makeCommand() {
  command_ = UbxMessage{};
  if (stage_ == Stage::Complete) { pending_ = false; return; }
  if (stage_ == Stage::Version) { command_.cls = 0x0a; command_.id = 0x04; }
  else if (stage_ == Stage::Clock) {
    // Match the documented M10 OTP inspection request: all four clock keys
    // must be queried together from layer 4.
    command_.cls = 0x06; command_.id = 0x8b;
    command_.length = 4 + sizeof(kClockKeys);
    command_.payload[1] = 4;
    for (size_t i = 0; i < 4; ++i)
      ubxPutU32(command_.payload + 4 + i * 4, kClockKeys[i]);
  } else if (stage_ == Stage::Set) {
    const Item& item = items_[index_];
    command_.cls = 0x06; command_.id = 0x8a;
    command_.length = 8 + item.width; command_.payload[1] = 1;
    ubxPutU32(command_.payload + 4, item.key);
    for (unsigned i = 0; i < item.width; ++i) command_.payload[8 + i] = uint8_t(item.value >> (8 * i));
  } else {
    command_.cls = 0x06; command_.id = 0x8b; command_.length = 8;
    ubxPutU32(command_.payload + 4, items_[index_].key);
  }
  pending_ = true;
}

void UbxConfigurator::nextItem() {
  ++index_; stage_ = index_ == count_ ? Stage::Complete : Stage::Set; makeCommand();
}

void UbxConfigurator::finishItem(Result result, uint32_t actual) {
  const Item& item = items_[index_];
  reports_[reportCount_++] = {item.name, item.key, item.value, actual, result};
  if (result != Result::Verified) {
    ++failures_;
    lastFailureName_ = item.name;
    lastFailureKey_ = item.key;
    lastFailureRequested_ = item.value;
    lastFailureActual_ = actual;
    lastFailureResult_ = result;
  }
  awaiting_ = false; nextItem();
}

void UbxConfigurator::onMessage(const UbxMessage& m, uint32_t nowMs) {
  if (!awaiting_) return;
  if (m.cls == 5 && m.length == 2 && m.payload[0] == command_.cls && m.payload[1] == command_.id) {
    if (m.id == 0) {
      if (stage_ == Stage::Set || stage_ == Stage::Verify) finishItem(Result::Nak);
      else if (stage_ == Stage::Clock) {
        // OTP clock inspection is optional and this firmware returns NAK for
        // layer 4. Continue with the normal, read-back-verified settings.
        awaiting_ = false;
        highPerformance_ = false;
        clockKnown_ = false;
        queryAttempts_ = 0;
        stage_ = Stage::Set;
        makeCommand();
      }
      else { ++failures_; awaiting_ = false; stage_ = Stage::Complete; makeCommand(); }
    } else if (m.id == 1 && stage_ == Stage::Set) {
      const bool signalChange = (items_[index_].key & 0x0fff0000) == 0x00310000;
      awaiting_ = false; stage_ = Stage::Verify; makeCommand();
      if (signalChange) { pending_ = false; cooldown_ = true; cooldownUntilMs_ = nowMs + 500; }
    }
    return;
  }
  if (stage_ == Stage::Version && m.cls == 0x0a && m.id == 4 && m.length >= 40) {
    // MON-VER includes NUL-terminated SW and HW strings followed by extensions.
    const size_t n = m.length < sizeof(version_) - 1 ? m.length : sizeof(version_) - 1;
    std::memcpy(version_, m.payload, n); version_[n] = 0;
    compatible_ = std::strstr(version_, "SPG 5.10") != nullptr;
    queryAttempts_ = 0;
    awaiting_ = false; stage_ = compatible_ ? Stage::Clock : Stage::Complete;
    if (!compatible_) ++failures_;
    makeCommand(); return;
  }
  if (m.cls != 6 || m.id != 0x8b || m.length < 8 || m.payload[0] != 1) return;
  const uint32_t key = ubxGetU32(m.payload + 4);
  if (stage_ == Stage::Clock && m.payload[1] == 4 && m.length >= 12) {
    uint8_t found = 0;
    highPerformance_ = true;
    for (size_t offset = 4; offset + 8 <= m.length; offset += 8) {
      const uint32_t responseKey = ubxGetU32(m.payload + offset);
      for (size_t i = 0; i < 4; ++i) {
        if (responseKey != kClockKeys[i]) continue;
        found |= uint8_t(1u << i);
        highPerformance_ &= ubxGetU32(m.payload + offset + 4) == kHighClock[i];
      }
    }
    queryAttempts_ = 0;
    awaiting_ = false;
    clockKnown_ = found == 0x0F;
    // The OTP clock keys are diagnostic and may be hidden by a firmware
    // revision. Do not let that prevent the independently verified GNSS,
    // NMEA, and measurement-rate settings from being applied.
    stage_ = Stage::Set;
    makeCommand(); return;
  }
  if (stage_ != Stage::Verify || key != items_[index_].key) return;
  const Item& item = items_[index_];
  if (m.length < 8 + item.width) return;
  uint32_t actual = 0;
  for (unsigned i = 0; i < item.width; ++i) actual |= uint32_t(m.payload[8 + i]) << (8 * i);
  finishItem(actual == item.value ? Result::Verified : Result::Mismatch, actual);
}

void UbxConfigurator::update(uint32_t nowMs) {
  if (cooldown_ && int32_t(nowMs - cooldownUntilMs_) >= 0) {
    cooldown_ = false; pending_ = true;
  }
  if (!awaiting_ || uint32_t(nowMs - sentAtMs_) < kTimeoutMs) return;
  awaiting_ = false;
  if ((stage_ == Stage::Version || stage_ == Stage::Clock) &&
      queryAttempts_ < kMaxQueryAttempts) {
    pending_ = true;
    return;
  }
  if (stage_ == Stage::Set || stage_ == Stage::Verify) finishItem(Result::Timeout);
  else if (stage_ == Stage::Clock) {
    highPerformance_ = false;
    clockKnown_ = false;
    queryAttempts_ = 0;
    stage_ = Stage::Set;
    makeCommand();
  }
  else { ++failures_; stage_ = Stage::Complete; makeCommand(); }
}

bool UbxConfigurator::takeReport(Report& out) {
  if (reportRead_ == reportCount_) return false;
  out = reports_[reportRead_++]; return true;
}
