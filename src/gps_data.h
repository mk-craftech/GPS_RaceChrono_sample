#pragma once

#include <stdint.h>

struct GPSData {
  bool valid = false;

  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  int millisecond = 0;

  double latitude = 0.0;
  double longitude = 0.0;

  float altitude_m = 0.0F;
  float speed_kmh = 0.0F;
  float bearing_deg = 0.0F;

  uint8_t fixQuality = 0;
  uint8_t satellites = 0;

  float hdop = 0.0F;
  float vdop = 0.0F;

  bool hasDate = false;
  bool hasTime = false;
  bool hasPosition = false;
  bool hasAltitude = false;
  bool hasSpeed = false;
  bool hasBearing = false;
  bool hasFixQuality = false;
  bool hasSatellites = false;
  bool hasHdop = false;
  bool hasVdop = false;
  bool hasRmcStatus = false;
  bool rmcActive = false;

  uint32_t rmcEpochMs = 0;
  uint32_t ggaEpochMs = 0;
  bool hasRmcEpoch = false;
  bool hasGgaEpoch = false;

  uint32_t lastUpdateMs = 0;

  void recomputeValidity() {
    const bool rmcOkay = !hasRmcStatus || rmcActive;
    const bool ggaOkay = !hasFixQuality || fixQuality != 0;
    valid = hasPosition && rmcOkay && ggaOkay;
  }

  void invalidateFix() {
    valid = false;
    hasPosition = false;
    hasAltitude = false;
    hasSpeed = false;
    hasBearing = false;
    hasHdop = false;
    hasVdop = false;
    fixQuality = 0;
    satellites = 0;
  }
};

