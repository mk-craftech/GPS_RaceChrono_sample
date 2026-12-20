#include "gps_uart.h"

void GpsUart::begin(uint32_t nowMs) {
  serial_.setRxBufferSize(4096); scan(nowMs);
}

void GpsUart::openAt(uint32_t baud) {
  serial_.end(); serial_.begin(baud, SERIAL_8N1, config::kGpsRxPin, config::kGpsTxPin);
  activeBaud_ = baud;
  while (serial_.available()) serial_.read();
}

void GpsUart::scan(uint32_t nowMs) {
  state_ = State::Scanning; candidateIndex_ = 0; stateStartedMs_ = nowMs;
  probeParser_.reset(); binaryParser_.reset(); nmeaLine_ = false;
  probeData_ = GPSData{}; lastNmeaMs_ = 0;
  correctionObservedCount_ = correctionUsedCount_ = 0;
  correctionSeen_ = false;
  openAt(config::kBaudCandidates[candidateIndex_]);
}

void GpsUart::configure(uint32_t nowMs) {
  state_ = State::Configuring; stateStartedMs_ = nowMs;
  configurator_.begin(mode_, correction_, nowMs);
}

bool GpsUart::select(uint8_t mode, Correction correction, uint32_t nowMs) {
  if (mode > 2) return false;
  mode_ = mode; correction_ = correction;
  correctionUsedCount_ = correctionObservedCount_ = 0;
  correctionSeen_ = false;
  if (state_ != State::Scanning && state_ != State::RetryWait && activeBaud_) configure(nowMs);
  return true;
}

void GpsUart::feed(uint8_t byte, uint32_t nowMs, bool probe) {
  if (!binaryParser_.inFrame() && byte == '$') nmeaLine_ = true;
  if (nmeaLine_) {
    const auto type = probeParser_.encode(char(byte), probeData_, nowMs);
    if (type == NmeaParser::SentenceType::Rmc || type == NmeaParser::SentenceType::Gga)
      lastNmeaMs_ = nowMs;
    if (byte == '\n') nmeaLine_ = false;
    return;
  }
  UbxMessage message;
  if (binaryParser_.encode(byte, message)) {
    if (probe) { lastNmeaMs_ = nowMs; }
    else configurator_.onMessage(message, nowMs);
  }
}

void GpsUart::update(uint32_t nowMs) {
  if (state_ == State::SwitchingBaud) {
    if (uint32_t(nowMs - stateStartedMs_) >= config::kBaudSwitchSettleMs) {
      openAt(config::kTargetBaud); binaryParser_.reset(); probeParser_.reset();
      configure(nowMs);
    }
    return;
  }
  if (state_ == State::Running) {
    if (uint32_t(nowMs - lastNmeaMs_) > config::kGpsTimeoutMs) scan(nowMs);
    return;
  }
  if (state_ == State::RetryWait) {
    if (uint32_t(nowMs - stateStartedMs_) >= config::kGpsRetryMs) scan(nowMs);
    return;
  }
  size_t budget = 1024;
  while (budget-- && serial_.available()) {
    const int c = serial_.read(); if (c < 0) break;
    ++receivedByteCount_; feed(uint8_t(c), nowMs, state_ == State::Scanning);
  }
  if (state_ == State::Scanning) {
    if (lastNmeaMs_ != 0) {
      if (activeBaud_ == config::kTargetBaud) configure(nowMs);
      else {
        UbxMessage baud;
        baud.cls = 6; baud.id = 0x8a; baud.length = 12;
        baud.payload[1] = 1; ubxPutU32(baud.payload + 4, 0x40520001);
        ubxPutU32(baud.payload + 8, config::kTargetBaud);
        send(baud); serial_.flush();
        state_ = State::SwitchingBaud; stateStartedMs_ = nowMs;
      }
    }
    else if (uint32_t(nowMs - stateStartedMs_) > config::kBaudProbeMs) {
      if (++candidateIndex_ < sizeof(config::kBaudCandidates) / sizeof(uint32_t)) {
        openAt(config::kBaudCandidates[candidateIndex_]); stateStartedMs_ = nowMs;
      } else { state_ = State::RetryWait; stateStartedMs_ = nowMs; activeBaud_ = 0; }
    }
  }
  if (state_ != State::Configuring) return;
  configurator_.update(nowMs);
  if (const UbxMessage* cmd = configurator_.pendingCommand()) {
    send(*cmd); configurator_.markSent(nowMs);
  }
  if (configurator_.complete()) {
    state_ = State::Running; lastNmeaMs_ = nowMs;
  }
}

int GpsUart::read() {
  size_t budget = 1024;
  while (budget-- && serial_.available()) {
    const int c = serial_.read(); if (c < 0) return -1;
    ++receivedByteCount_;
    if (!binaryParser_.inFrame() && c == '$') nmeaLine_ = true;
    if (nmeaLine_) {
      if (c == '\n') nmeaLine_ = false;
      return c;
    }
    UbxMessage message;
    if (binaryParser_.encode(uint8_t(c), message) && correction_ != Correction::Off) {
      const auto stats = ubxNavSigCorrections(message, correction_ == Correction::Sbas ? 1 : 6);
      if (stats.valid) {
        correctionEpochMs_ = stats.epochMs;
        correctionSeenMs_ = millis(); correctionSeen_ = true;
        correctionObservedCount_ += stats.observed;
        correctionUsedCount_ += stats.used;
      }
    }
  }
  return -1;
}

void GpsUart::send(const UbxMessage& m) {
  uint8_t bytes[UbxMessage::kMaxPayload + 8];
  const size_t n = encodeUbx(m, bytes, sizeof(bytes));
  if (n) serial_.write(bytes, n);
}
