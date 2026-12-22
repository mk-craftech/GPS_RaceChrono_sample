#pragma once

#include <stdint.h>

// Add -DENABLE_RACECHRONO_DIY=1 to build_opt.h to enable RaceChrono DIY.
#ifndef ENABLE_RACECHRONO_DIY
#define ENABLE_RACECHRONO_DIY 0
#endif

#if ENABLE_RACECHRONO_DIY != 0 && ENABLE_RACECHRONO_DIY != 1
#error "ENABLE_RACECHRONO_DIY must be 0 or 1"
#endif

// Enable SoftAP, NMEA TCP and HTTP settings together.
#ifndef ENABLE_RACECHRONO_NMEA0183
#define ENABLE_RACECHRONO_NMEA0183 0
#endif

#if ENABLE_RACECHRONO_NMEA0183 != 0 && ENABLE_RACECHRONO_NMEA0183 != 1
#error "ENABLE_RACECHRONO_NMEA0183 must be 0 or 1"
#endif

#if ENABLE_RACECHRONO_DIY && ENABLE_RACECHRONO_NMEA0183
#error "Select only one RaceChrono output: ENABLE_RACECHRONO_DIY (BLE) or ENABLE_RACECHRONO_NMEA0183 (Wi-Fi)"
#endif

namespace config {

#if ENABLE_RACECHRONO_NMEA0183
constexpr bool kNmeaForceGp = false;
#endif

// Used when no mode is saved; subsequent startups use the last saved mode.
constexpr uint8_t kDefaultMode = 0;  // GPS + QZSS, 25 Hz.
// constexpr uint8_t kDefaultMode = 1;  // GPS + QZSS + Galileo, 20 Hz.
// constexpr uint8_t kDefaultMode = 2;  // GPS + QZSS + Galileo + BeiDou + GLONASS, 10 Hz.

// XIAO ESP32-C6 defaults. Override these build flags when using other
constexpr int kGpsRxPin = 20; // XIAO D9 ← GPS側TX
constexpr int kGpsTxPin = 19; // XIAO D8 → GPS側RX
constexpr int kModeButtonPin = 9;  // XIAO ESP32-C6 BOOT button, active-low.
constexpr int kLedPin = 15;  // Active-Low user LED.

constexpr uint32_t kModeButtonDebounceMs = 40;
constexpr char kBleDeviceNamePrefix[] = "RC_GPS_";
constexpr uint32_t kTargetBaud = 115200;
constexpr bool kGpsDiagnosticNmea = false;
constexpr uint32_t kGpsRateWarmupMs = 5000;
constexpr uint32_t kGpsRateWindowMs = 60000;
// Prefer the configured high-rate UART, then probe the receiver's 38400 bps
// default. If detected at 38400 bps, switch it to kTargetBaud.
constexpr uint32_t kBaudCandidates[] = {115200, 38400};
constexpr uint32_t kBaudProbeMs = 1400;
// Allow the receiver to finish applying the UART change before the first
// UBX query. Some M10 firmware revisions need more than 150 ms here.
constexpr uint32_t kBaudSwitchSettleMs = 500;
constexpr uint32_t kGpsRetryMs = 3000;
constexpr uint32_t kGpsTimeoutMs = 2500;

constexpr uint32_t kUsbSerialBaud = 115200;
constexpr uint32_t kUsbStatusPeriodMs = 1000;
// Runtime task-watchdog timeout. The Arduino loop task is explicitly enrolled
// during setup().
constexpr uint32_t kWatchdogTimeoutSeconds = 2;

}  // namespace config
