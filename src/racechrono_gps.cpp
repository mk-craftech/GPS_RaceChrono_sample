#include "../config.h"

#if ENABLE_RACECHRONO_DIY

#include "racechrono_gps.h"

#include <cmath>

namespace {

constexpr uint32_t kInvalidPosition = 0x7FFFFFFFUL;
constexpr uint16_t kInvalid16 = 0xFFFFU;
constexpr uint8_t kInvalid8 = 0xFFU;

long roundedLong(double value) {
  return value >= 0.0 ? static_cast<long>(value + 0.5)
                      : static_cast<long>(value - 0.5);
}

template <typename T>
T clampValue(T value, T low, T high) {
  if (value < low) return low;
  if (value > high) return high;
  return value;
}

}  // namespace

RaceChronoGps::Packets RaceChronoGps::encode(const GPSData& data) {
  Packets packets;

  uint32_t timeValue = 0;
  const bool dateTimeValid = data.hasDate && data.hasTime && data.year >= 2000 &&
                             data.year <= 2234 && data.month >= 1 &&
                             data.month <= 12 && data.day >= 1 && data.day <= 31 &&
                             data.hour >= 0 && data.hour <= 23;
  if (dateTimeValid) {
    timeValue = static_cast<uint32_t>((data.year - 2000) * 8928 +
                                      (data.month - 1) * 744 +
                                      (data.day - 1) * 24 + data.hour);
    if (timeValue <= 0x1FFFFFUL &&
        (!hasTimeValue_ || timeValue != lastTimeValue_)) {
      sync_ = static_cast<uint8_t>((sync_ + 1U) & 0x07U);
      lastTimeValue_ = timeValue;
      hasTimeValue_ = true;
      packets.timeChanged = true;
    }
  }

  const uint32_t packedDateTime = (static_cast<uint32_t>(sync_) << 21U) |
                                  (hasTimeValue_ ? lastTimeValue_ : 0U);
  putU24(packets.time.data(), packedDateTime);

  uint32_t hourTime = 0;
  if (data.hasTime) {
    const int minute = clampValue(data.minute, 0, 59);
    const int second = clampValue(data.second, 0, 59);
    const int millisecond = clampValue(data.millisecond, 0, 999);
    hourTime = static_cast<uint32_t>(minute * 30000 + second * 500 +
                                     millisecond / 2);
  }
  putU24(packets.main.data(), (static_cast<uint32_t>(sync_) << 21U) | hourTime);

  const uint8_t fixQuality = data.valid && data.hasFixQuality
                                 ? static_cast<uint8_t>(std::min<unsigned>(data.fixQuality, 3U))
                                 : 0U;
  const uint8_t satellites = data.hasSatellites
                                 ? static_cast<uint8_t>(std::min<unsigned>(data.satellites, 62U))
                                 : 0x3FU;
  packets.main[3] = static_cast<uint8_t>((fixQuality << 6U) | satellites);

  if (data.valid && data.hasPosition && std::isfinite(data.latitude) &&
      std::isfinite(data.longitude) && std::fabs(data.latitude) <= 90.0 &&
      std::fabs(data.longitude) <= 180.0) {
    putU32(&packets.main[4],
           static_cast<uint32_t>(static_cast<int32_t>(roundedLong(data.latitude * 10000000.0))));
    putU32(&packets.main[8],
           static_cast<uint32_t>(static_cast<int32_t>(roundedLong(data.longitude * 10000000.0))));
  } else {
    putU32(&packets.main[4], kInvalidPosition);
    putU32(&packets.main[8], kInvalidPosition);
  }

  putU16(&packets.main[12], data.valid && data.hasAltitude
                                      ? encodeAltitude(data.altitude_m)
                                      : kInvalid16);
  putU16(&packets.main[14], data.valid && data.hasSpeed
                                      ? encodeSpeed(data.speed_kmh)
                                      : kInvalid16);
  putU16(&packets.main[16], data.valid && data.hasBearing
                                      ? encodeBearing(data.bearing_deg)
                                      : kInvalid16);
  packets.main[18] = data.valid && data.hasHdop ? encodeDop(data.hdop) : kInvalid8;
  packets.main[19] = data.valid && data.hasVdop ? encodeDop(data.vdop) : kInvalid8;

  return packets;
}

void RaceChronoGps::putU16(uint8_t* destination, uint16_t value) {
  destination[0] = static_cast<uint8_t>(value >> 8U);
  destination[1] = static_cast<uint8_t>(value);
}

void RaceChronoGps::putU24(uint8_t* destination, uint32_t value) {
  destination[0] = static_cast<uint8_t>(value >> 16U);
  destination[1] = static_cast<uint8_t>(value >> 8U);
  destination[2] = static_cast<uint8_t>(value);
}

void RaceChronoGps::putU32(uint8_t* destination, uint32_t value) {
  destination[0] = static_cast<uint8_t>(value >> 24U);
  destination[1] = static_cast<uint8_t>(value >> 16U);
  destination[2] = static_cast<uint8_t>(value >> 8U);
  destination[3] = static_cast<uint8_t>(value);
}

uint16_t RaceChronoGps::encodeAltitude(float meters) {
  if (!std::isfinite(meters) || meters < -500.0F || meters > 32266.0F) {
    return kInvalid16;
  }
  if (meters >= -500.0F && meters <= 2776.7F) {
    const long encoded = roundedLong((static_cast<double>(meters) + 500.0) * 10.0);
    return static_cast<uint16_t>(clampValue<long>(encoded, 0, 0x7FFF));
  }
  const long encoded = roundedLong(static_cast<double>(meters) + 500.0);
  return static_cast<uint16_t>(0x8000U | static_cast<uint16_t>(encoded));
}

uint16_t RaceChronoGps::encodeSpeed(float kmh) {
  if (!std::isfinite(kmh) || kmh < 0.0F || kmh > 3276.6F) return kInvalid16;
  if (kmh <= 327.67F) {
    return static_cast<uint16_t>(clampValue<long>(
        roundedLong(static_cast<double>(kmh) * 100.0), 0, 0x7FFF));
  }
  const long encoded = roundedLong(static_cast<double>(kmh) * 10.0);
  return static_cast<uint16_t>(0x8000U | static_cast<uint16_t>(encoded));
}

uint16_t RaceChronoGps::encodeBearing(float degrees) {
  if (!std::isfinite(degrees)) return kInvalid16;
  double normalized = std::fmod(static_cast<double>(degrees), 360.0);
  if (normalized < 0.0) normalized += 360.0;
  return static_cast<uint16_t>(roundedLong(normalized * 100.0) % 36000L);
}

uint8_t RaceChronoGps::encodeDop(float dop) {
  if (!std::isfinite(dop) || dop < 0.0F) return kInvalid8;
  return static_cast<uint8_t>(clampValue<long>(
      roundedLong(static_cast<double>(dop) * 10.0), 0, 0xFE));
}

#endif
