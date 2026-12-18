#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gps_data.h"

class NmeaParser {
 public:
  enum class SentenceType : uint8_t { None, Rmc, Gga, Gsa, Other };

  SentenceType encode(char c, GPSData& data, uint32_t nowMs);
  void reset();

  static bool checksumValid(const char* sentence);
  uint32_t checksumErrorCount() const { return checksumErrorCount_; }
  uint32_t overflowCount() const { return overflowCount_; }
  // Read immediately after encode() returns a validated sentence event.
  const char* lastSentence() const { return buffer_; }

 private:
  static constexpr size_t kMaxSentenceLength = 127;
  char buffer_[kMaxSentenceLength + 1] = {};
  size_t length_ = 0;
  bool receiving_ = false;
  bool overflow_ = false;
  uint32_t checksumErrorCount_ = 0;
  uint32_t overflowCount_ = 0;

  SentenceType parseSentence(GPSData& data, uint32_t nowMs);
  static bool parseTime(const char* field, int& hour, int& minute,
                        int& second, int& millisecond,
                        uint32_t& epochMs);
  static bool parseDate(const char* field, int& year, int& month, int& day);
  static bool parseCoordinate(const char* value, const char* hemisphere,
                              bool latitude, double& result);
  static bool parseFloat(const char* field, float& result);
  static bool parseUnsigned(const char* field, unsigned& result);
};
