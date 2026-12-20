#include "nmea_parser.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool sentenceEndsWith(const char* type, const char* suffix) {
  const size_t typeLength = std::strlen(type);
  const size_t suffixLength = std::strlen(suffix);
  return typeLength >= suffixLength &&
         std::strcmp(type + typeLength - suffixLength, suffix) == 0;
}

size_t splitFields(char* text, char** fields, size_t capacity) {
  if (capacity == 0) return 0;
  size_t count = 0;
  fields[count++] = text;
  for (char* p = text; *p != '\0' && count < capacity; ++p) {
    if (*p == ',') {
      *p = '\0';
      fields[count++] = p + 1;
    }
  }
  return count;
}

}  // namespace

void NmeaParser::reset() {
  length_ = 0;
  receiving_ = false;
  overflow_ = false;
  buffer_[0] = '\0';
}

NmeaParser::SentenceType NmeaParser::encode(char c, GPSData& data,
                                            uint32_t nowMs) {
  if (c == '$') {
    length_ = 0;
    receiving_ = true;
    overflow_ = false;
    buffer_[length_++] = c;
    return SentenceType::None;
  }

  if (!receiving_) return SentenceType::None;
  if (c == '\r') return SentenceType::None;

  if (c == '\n') {
    receiving_ = false;
    if (overflow_ || length_ == 0) {
      if (overflow_) ++overflowCount_;
      length_ = 0;
      return SentenceType::None;
    }
    buffer_[length_] = '\0';
    const SentenceType result = parseSentence(data, nowMs);
    length_ = 0;
    return result;
  }

  if (length_ >= kMaxSentenceLength) {
    overflow_ = true;
    return SentenceType::None;
  }
  buffer_[length_++] = c;
  return SentenceType::None;
}

bool NmeaParser::checksumValid(const char* sentence) {
  if (sentence == nullptr || sentence[0] != '$') return false;
  const char* star = std::strchr(sentence, '*');
  if (star == nullptr || star[1] == '\0' || star[2] == '\0') return false;
  if (star[3] != '\0') return false;

  uint8_t checksum = 0;
  for (const char* p = sentence + 1; p < star; ++p) {
    checksum ^= static_cast<uint8_t>(*p);
  }
  const int high = hexValue(star[1]);
  const int low = hexValue(star[2]);
  return high >= 0 && low >= 0 && checksum == ((high << 4) | low);
}

NmeaParser::SentenceType NmeaParser::parseSentence(GPSData& data,
                                                    uint32_t nowMs) {
  if (!checksumValid(buffer_)) {
    ++checksumErrorCount_;
    return SentenceType::None;
  }

  char work[kMaxSentenceLength + 1];
  std::strncpy(work, buffer_, sizeof(work));
  work[sizeof(work) - 1] = '\0';
  char* star = std::strchr(work, '*');
  if (star != nullptr) *star = '\0';

  char* fields[24] = {};
  const size_t fieldCount = splitFields(work, fields, 24);
  if (fieldCount == 0) return SentenceType::Other;

  if (sentenceEndsWith(fields[0], "RMC")) {
    if (fieldCount < 10) return SentenceType::None;

    int hour = 0;
    int minute = 0;
    int second = 0;
    int millisecond = 0;
    uint32_t epochMs = 0;
    data.hasRmcEpoch = false;
    if (parseTime(fields[1], hour, minute, second, millisecond, epochMs)) {
      data.hour = hour;
      data.minute = minute;
      data.second = second;
      data.millisecond = millisecond;
      data.rmcEpochMs = epochMs;
      data.hasRmcEpoch = true;
      data.hasTime = true;
    }

    int year = 0;
    int month = 0;
    int day = 0;
    if (parseDate(fields[9], year, month, day)) {
      data.year = year;
      data.month = month;
      data.day = day;
      data.hasDate = true;
    }

    data.hasRmcStatus = fields[2][0] != '\0';
    data.rmcActive = fields[2][0] == 'A';

    double latitude = 0.0;
    double longitude = 0.0;
    const bool positionOkay =
        data.rmcActive && parseCoordinate(fields[3], fields[4], true, latitude) &&
        parseCoordinate(fields[5], fields[6], false, longitude);
    if (positionOkay) {
      data.latitude = latitude;
      data.longitude = longitude;
      data.hasPosition = true;
    } else {
      data.hasPosition = false;
    }

    float value = 0.0F;
    data.hasSpeed = data.rmcActive && parseFloat(fields[7], value);
    if (data.hasSpeed) data.speed_kmh = value * 1.852F;
    data.hasBearing = data.rmcActive && parseFloat(fields[8], value);
    if (data.hasBearing) data.bearing_deg = value;

    data.lastUpdateMs = nowMs;
    data.recomputeValidity();
    return SentenceType::Rmc;
  }

  if (sentenceEndsWith(fields[0], "GGA")) {
    if (fieldCount < 10) return SentenceType::None;

    int hour = 0;
    int minute = 0;
    int second = 0;
    int millisecond = 0;
    uint32_t epochMs = 0;
    data.hasGgaEpoch = false;
    if (parseTime(fields[1], hour, minute, second, millisecond, epochMs)) {
      data.hour = hour;
      data.minute = minute;
      data.second = second;
      data.millisecond = millisecond;
      data.ggaEpochMs = epochMs;
      data.hasGgaEpoch = true;
      data.hasTime = true;
    }

    unsigned value = 0;
    data.hasFixQuality = parseUnsigned(fields[6], value);
    if (data.hasFixQuality) data.fixQuality = static_cast<uint8_t>(value > 255 ? 255 : value);

    data.hasSatellites = parseUnsigned(fields[7], value);
    if (data.hasSatellites) data.satellites = static_cast<uint8_t>(value > 255 ? 255 : value);

    float floatValue = 0.0F;
    data.hasHdop = parseFloat(fields[8], floatValue);
    if (data.hasHdop) data.hdop = floatValue;
    data.hasAltitude = parseFloat(fields[9], floatValue);
    if (data.hasAltitude) data.altitude_m = floatValue;

    double latitude = 0.0;
    double longitude = 0.0;
    if (data.fixQuality != 0 &&
        parseCoordinate(fields[2], fields[3], true, latitude) &&
        parseCoordinate(fields[4], fields[5], false, longitude)) {
      data.latitude = latitude;
      data.longitude = longitude;
      data.hasPosition = true;
    } else if (data.hasFixQuality && data.fixQuality == 0) {
      data.hasPosition = false;
    }

    data.lastUpdateMs = nowMs;
    data.recomputeValidity();
    return SentenceType::Gga;
  }

  if (sentenceEndsWith(fields[0], "GSA")) {
    if (fieldCount < 18) return SentenceType::None;
    float value = 0.0F;
    data.hasVdop = parseFloat(fields[17], value);
    if (data.hasVdop) data.vdop = value;
    data.lastUpdateMs = nowMs;
    return SentenceType::Gsa;
  }

  data.lastUpdateMs = nowMs;
  return SentenceType::Other;
}

bool NmeaParser::parseTime(const char* field, int& hour, int& minute,
                           int& second, int& millisecond,
                           uint32_t& epochMs) {
  if (field == nullptr || std::strlen(field) < 6) return false;
  for (size_t i = 0; i < 6; ++i) {
    if (field[i] < '0' || field[i] > '9') return false;
  }
  hour = (field[0] - '0') * 10 + (field[1] - '0');
  minute = (field[2] - '0') * 10 + (field[3] - '0');
  second = (field[4] - '0') * 10 + (field[5] - '0');
  if (hour > 23 || minute > 59 || second > 60) return false;

  millisecond = 0;
  const char* fraction = field + 6;
  if (*fraction == '.') {
    ++fraction;
    int scale = 100;
    while (*fraction >= '0' && *fraction <= '9' && scale > 0) {
      millisecond += (*fraction - '0') * scale;
      scale /= 10;
      ++fraction;
    }
  }
  epochMs = static_cast<uint32_t>(hour * 3600000UL + minute * 60000UL +
                                  second * 1000UL + millisecond);
  return true;
}

bool NmeaParser::parseDate(const char* field, int& year, int& month, int& day) {
  if (field == nullptr || std::strlen(field) < 6) return false;
  for (size_t i = 0; i < 6; ++i) {
    if (field[i] < '0' || field[i] > '9') return false;
  }
  day = (field[0] - '0') * 10 + (field[1] - '0');
  month = (field[2] - '0') * 10 + (field[3] - '0');
  const int shortYear = (field[4] - '0') * 10 + (field[5] - '0');
  year = shortYear >= 80 ? 1900 + shortYear : 2000 + shortYear;
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

bool NmeaParser::parseCoordinate(const char* value, const char* hemisphere,
                                 bool latitude, double& result) {
  if (value == nullptr || value[0] == '\0' || hemisphere == nullptr ||
      hemisphere[0] == '\0') {
    return false;
  }
  char* end = nullptr;
  const double raw = std::strtod(value, &end);
  if (end == value || *end != '\0' || !std::isfinite(raw)) return false;
  const double degrees = std::floor(raw / 100.0);
  const double minutes = raw - degrees * 100.0;
  if (minutes < 0.0 || minutes >= 60.0) return false;
  result = degrees + minutes / 60.0;
  const char hemi = hemisphere[0];
  if (hemi == 'S' || hemi == 'W') {
    result = -result;
  } else if (hemi != 'N' && hemi != 'E') {
    return false;
  }
  const double limit = latitude ? 90.0 : 180.0;
  return std::fabs(result) <= limit;
}

bool NmeaParser::parseFloat(const char* field, float& result) {
  if (field == nullptr || field[0] == '\0') return false;
  char* end = nullptr;
  const float parsed = std::strtof(field, &end);
  if (end == field || *end != '\0' || !std::isfinite(parsed)) return false;
  result = parsed;
  return true;
}

bool NmeaParser::parseUnsigned(const char* field, unsigned& result) {
  if (field == nullptr || field[0] == '\0') return false;
  char* end = nullptr;
  const unsigned long parsed = std::strtoul(field, &end, 10);
  if (end == field || *end != '\0') return false;
  result = static_cast<unsigned>(parsed);
  return true;
}
