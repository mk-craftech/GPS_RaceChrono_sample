#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "nmea_parser.h"

// Fixed storage; the head remains owned until every byte has been written.
class UsbOutput {
 public:
  enum class Mode : uint8_t { Nmea, Debug };
  Mode mode() const { return mode_; }
  bool debug() const { return mode_ == Mode::Debug && requested_ == mode_; }
  void request(Mode mode) {
    requested_ = mode;
    if (requested_ == mode_) return;
    count_ = offset_ != 0 ? 1 : 0;
    if (!count_) mode_ = requested_;
  }
  bool pending() const { return mode_ != requested_; }
  uint32_t droppedNmea() const { return droppedNmea_; }
  bool nmea(const char* sentence) {
    if (mode_ != Mode::Nmea || pending()) return false;
    const size_t n = sentence ? strlen(sentence) : 0;
    if (n < 10 || n > 127 || !NmeaParser::checksumValid(sentence)) return false;
    for (size_t i = 0; i < n; ++i)
      if (static_cast<unsigned char>(sentence[i]) < 32 ||
          static_cast<unsigned char>(sentence[i]) > 126) return false;
    const char* comma = strchr(sentence, ',');
    if (!comma || comma - sentence != 6) return false;
    const char* type = sentence + 3;
    if (strncmp(type, "RMC", 3) && strncmp(type, "GGA", 3) &&
        strncmp(type, "GSA", 3) && strncmp(type, "GSV", 3) &&
        strncmp(type, "GST", 3)) return false;
    char line[130];
    memcpy(line, sentence, n);
    line[n] = '\r'; line[n + 1] = '\n';
    if (!enqueue(line, n + 2)) { ++droppedNmea_; return false; }
    return true;
  }
  bool diagnostic(const char* line, size_t n) {
    return debug() && enqueue(line, n);
  }
  const char* data() const { return count_ ? lines_[head_] + offset_ : nullptr; }
  size_t remaining() const { return count_ ? lengths_[head_] - offset_ : 0; }
  void consume(size_t n) {
    if (n > remaining()) n = remaining();
    offset_ += n;
    if (count_ && offset_ == lengths_[head_]) {
      head_ = (head_ + 1) % kCapacity; --count_; offset_ = 0;
      if (pending()) { count_ = 0; mode_ = requested_; }
    }
  }
 private:
  bool enqueue(const char* line, size_t n) {
    if (!line || !n || n > kLineSize || count_ == kCapacity) return false;
    const size_t tail = (head_ + count_) % kCapacity;
    memcpy(lines_[tail], line, n); lengths_[tail] = n; ++count_;
    return true;
  }
  static constexpr size_t kCapacity = 24, kLineSize = 768;
  char lines_[kCapacity][kLineSize] = {};
  size_t lengths_[kCapacity] = {}, head_ = 0, count_ = 0, offset_ = 0;
  Mode mode_ = Mode::Nmea, requested_ = Mode::Nmea;
  uint32_t droppedNmea_ = 0;
};
