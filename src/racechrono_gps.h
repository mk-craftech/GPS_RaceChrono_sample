#pragma once

#include <array>
#include <stdint.h>

#include "gps_data.h"

class RaceChronoGps {
 public:
  using MainPacket = std::array<uint8_t, 20>;
  using TimePacket = std::array<uint8_t, 3>;

  struct Packets {
    MainPacket main{};
    TimePacket time{};
    bool timeChanged = false;
  };

  Packets encode(const GPSData& data);
  uint8_t sync() const { return sync_; }

 private:
  uint8_t sync_ = 0;
  uint32_t lastTimeValue_ = 0;
  bool hasTimeValue_ = false;

  static void putU16(uint8_t* destination, uint16_t value);
  static void putU24(uint8_t* destination, uint32_t value);
  static void putU32(uint8_t* destination, uint32_t value);
  static uint16_t encodeAltitude(float meters);
  static uint16_t encodeSpeed(float kmh);
  static uint16_t encodeBearing(float degrees);
  static uint8_t encodeDop(float dop);
};

