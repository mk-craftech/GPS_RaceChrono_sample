#include <Arduino.h>
#include <Preferences.h>
#include <esp_idf_version.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include "config.h"
#if ENABLE_RACECHRONO_NMEA0183
#include "src/racechrono_nmea.h"
#endif
#if ENABLE_RACECHRONO_DIY
#include "src/racechrono_diy.h"
#include "src/racechrono_gps.h"
#endif
#include "src/evaluation_selection.h"
#include "src/gps_data.h"
#include "src/gps_rate_monitor.h"
#include "src/gps_uart.h"
#include "src/nmea_parser.h"
#include "src/usb_log.h"
#include "src/usb_command.h"
#include "src/status_led.h"

#ifndef PIO_UNIT_TESTING

namespace {

HardwareSerial gGpsSerial(1);
GpsUart gGpsUart(gGpsSerial);
Preferences gPreferences;
NmeaParser gNmeaParser;
GPSData gGpsData;
#if ENABLE_RACECHRONO_DIY
RaceChronoGps gRaceChronoGps;
BleRaceChrono gBle;
#endif
UsbLogger gUsbLog;
GpsRateMonitor gRateMonitor;
GpsRateMonitor gGgaRateMonitor;

bool gWasGpsReady = false;
#if ENABLE_RACECHRONO_DIY
uint32_t gLastPublishedGgaEpoch = 0;
bool gHasPublishedGgaEpoch = false;
#endif

uint32_t gRateWindowStartedMs = 0;
uint32_t gRateCount = 0;
float gMeasuredHz = 0.0F;

uint32_t gRmcCount = 0;
uint32_t gGgaCount = 0;
#if ENABLE_RACECHRONO_DIY
uint32_t gBlePublishCount = 0;
#endif
uint32_t gGsaCount = 0;
uint32_t gOtherCount = 0;
uint32_t gLastUsbStatusMs = 0;
uint8_t gPrecisionMode = config::kDefaultMode;
constexpr Correction kDefaultCorrection = Correction::Slas;
Correction gCorrection = kDefaultCorrection;
UsbCommandParser gUsbCommandParser;
uint8_t gSavedMode = config::kDefaultMode;
Correction gSavedCorrection = kDefaultCorrection;
EvaluationSelection gSelection;
GpsUart::State gLastLoggedUartState = GpsUart::State::RetryWait;
uint32_t gLastLoggedBaud = UINT32_MAX;
#if ENABLE_RACECHRONO_DIY
bool gLastLoggedBleConnected = false;
bool gLastLoggedBleNotify = false;
uint32_t gLastLoggedBleRevision = UINT32_MAX;
#endif
volatile uint32_t gGpsRxEdgeCount = 0;
const esp_reset_reason_t gBootResetReason = esp_reset_reason();
bool gWatchdogConfigured = false;
StatusLed gStatusLed;
bool gWasDebug = false;
int gModeButtonRawState = HIGH;
int gModeButtonStableState = HIGH;
uint32_t gModeButtonRawChangedMs = 0;
bool gModeButtonArmed = false;
#if ENABLE_RACECHRONO_NMEA0183
bool gButtonHeld = false;
uint32_t gButtonPressedMs = 0;
bool gWifiReady = false;
#endif

void setStatusLed(bool on) {
  digitalWrite(config::kLedPin, on ? LOW : HIGH);
}

void updateStatusLed(uint32_t nowMs, bool fixed) {
  setStatusLed(gStatusLed.on(nowMs, fixed));
}

void notifyMode(uint8_t mode) {
  gStatusLed.notify(usbModeNumber(mode), millis());
  // Apply the initial dark phase immediately, including after an NVS write.
  setStatusLed(false);
}

void ARDUINO_ISR_ATTR onGpsRxEdge() {
  ++gGpsRxEdgeCount;
}

bool elapsed(uint32_t nowMs, uint32_t sinceMs, uint32_t durationMs) {
  return static_cast<uint32_t>(nowMs - sinceMs) >= durationMs;
}

#if ENABLE_RACECHRONO_DIY
void publishGps(const GPSData& data) {
  gBle.publish(gRaceChronoGps.encode(data));
  ++gBlePublishCount;
}
#endif

void countRmc(uint32_t nowMs) {
  if (gRateWindowStartedMs == 0) gRateWindowStartedMs = nowMs;
  ++gRateCount;
  const uint32_t windowMs = nowMs - gRateWindowStartedMs;
  if (windowMs >= 1000) {
    gMeasuredHz = static_cast<float>(gRateCount - 1U) * 1000.0F /
                  static_cast<float>(windowMs);
    gRateCount = 1;
    gRateWindowStartedMs = nowMs;
  }
}

void handleSentence(NmeaParser::SentenceType type, uint32_t nowMs) {
  if (type == NmeaParser::SentenceType::None) return;
  gGpsUart.noteValidSentence(nowMs);
  gUsbLog.nmea(gNmeaParser.lastSentence());
#if ENABLE_RACECHRONO_NMEA0183
  if (type == NmeaParser::SentenceType::Rmc) {
    racechronoNmea::publish(gNmeaParser.lastSentence(), type,
                           gGpsData.hasRmcEpoch, gGpsData.rmcEpochMs);
  } else if (type == NmeaParser::SentenceType::Gga) {
    racechronoNmea::publish(gNmeaParser.lastSentence(), type,
                           gGpsData.hasGgaEpoch, gGpsData.ggaEpochMs);
  }
#endif
  if (config::kGpsDiagnosticNmea && gUsbLog.connected()) {
    static uint32_t lastRmcLogMs = 0, lastGgaLogMs = 0;
    const char* sentence = gNmeaParser.lastSentence();
    if (type == NmeaParser::SentenceType::Other ||
        (type == NmeaParser::SentenceType::Rmc && elapsed(nowMs, lastRmcLogMs, 1000)) ||
        (type == NmeaParser::SentenceType::Gga && elapsed(nowMs, lastGgaLogMs, 1000))) {
      gUsbLog.printf("[NMEA] %s\r\n", sentence);
      if (type == NmeaParser::SentenceType::Rmc) lastRmcLogMs = nowMs;
      if (type == NmeaParser::SentenceType::Gga) lastGgaLogMs = nowMs;
    }
  }

  switch (type) {
    case NmeaParser::SentenceType::Rmc:
      ++gRmcCount;
      break;
    case NmeaParser::SentenceType::Gga:
      ++gGgaCount;
      break;
    case NmeaParser::SentenceType::Gsa:
      ++gGsaCount;
      break;
    case NmeaParser::SentenceType::Other:
      ++gOtherCount;
      break;
    case NmeaParser::SentenceType::None:
      break;
  }

  if (type == NmeaParser::SentenceType::Rmc) {
    countRmc(nowMs);
    gRateMonitor.onRmc(gGpsData.rmcEpochMs, nowMs,
                       gGpsData.hasRmcEpoch && gGpsData.valid);
  }
  if (type == NmeaParser::SentenceType::Gga) {
    // Monitor before duplicate suppression, so repeated epochs cannot pass.
    gGgaRateMonitor.onSample(gGpsData.ggaEpochMs, nowMs,
                            gGpsData.hasGgaEpoch && gGpsData.valid);
  }

#if ENABLE_RACECHRONO_DIY
  if (type == NmeaParser::SentenceType::Gga && gGpsData.valid &&
      gGpsData.hasGgaEpoch &&
      (!gHasPublishedGgaEpoch || gGpsData.ggaEpochMs != gLastPublishedGgaEpoch)) {
    // GGA is the authoritative position/altitude/time sample. RMC fields
    // (speed/course/date) remain whatever was received most recently.
    publishGps(gGpsData);
    gLastPublishedGgaEpoch = gGpsData.ggaEpochMs;
    gHasPublishedGgaEpoch = true;
  }
#endif
}

const char* uartStateName(GpsUart::State state) {
  switch (state) {
    case GpsUart::State::Scanning:
      return "SCANNING";
    case GpsUart::State::SwitchingBaud:
      return "SWITCHING_BAUD";
    case GpsUart::State::Configuring:
      return "CONFIGURING";
    case GpsUart::State::Running:
      return "RUNNING";
    case GpsUart::State::RetryWait:
      return "RETRY_WAIT";
  }
  return "UNKNOWN";
}

const char* configResultName(UbxConfigurator::Result result) {
  switch (result) {
    case UbxConfigurator::Result::Verified: return "verified";
    case UbxConfigurator::Result::Nak: return "nak";
    case UbxConfigurator::Result::Timeout: return "timeout";
    case UbxConfigurator::Result::Mismatch: return "mismatch";
    case UbxConfigurator::Result::Unsupported: return "unsupported";
  }
  return "unknown";
}

void logConfigSummary() {
  const UbxConfigurator& configResult = gGpsUart.configurator();
  gUsbLog.printf(
      "[GPS] mode=%u interval_ms=%u corr=%u config=%s failures=%u "
      "cpu_high=%s version=%s last_failure=%s key=%08lX requested=%lu "
      "actual=%lu result=%s\r\n",
      usbModeNumber(gGpsUart.mode()), gGpsUart.intervalMs(),
      unsigned(gGpsUart.correction()),
      gGpsUart.configurationSucceeded() ? "verified" : "unverified",
      gGpsUart.configFailureCount(),
      !gGpsUart.highPerformanceKnown() ? "unknown" :
          (gGpsUart.highPerformance() ? "yes" : "no"), gGpsUart.version(),
      configResult.lastFailureName(),
      static_cast<unsigned long>(configResult.lastFailureKey()),
      static_cast<unsigned long>(configResult.lastFailureRequested()),
      static_cast<unsigned long>(configResult.lastFailureActual()),
      configResultName(configResult.lastFailureResult()));
}

const char* resetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "power_on";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt_watchdog";
    case ESP_RST_TASK_WDT: return "task_watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
#if ESP_IDF_VERSION_MAJOR >= 5
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    case ESP_RST_EFUSE: return "efuse";
    case ESP_RST_PWR_GLITCH: return "power_glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu_lockup";
#endif
    case ESP_RST_UNKNOWN: return "unknown";
  }
  return "other";
}

void configureWatchdog() {
#if ESP_IDF_VERSION_MAJOR >= 5
  esp_task_wdt_config_t watchdogConfig{};
  watchdogConfig.timeout_ms = config::kWatchdogTimeoutSeconds * 1000U;
  watchdogConfig.idle_core_mask = (1U << portNUM_PROCESSORS) - 1U;
  watchdogConfig.trigger_panic = true;
  esp_err_t result = esp_task_wdt_reconfigure(&watchdogConfig);
  if (result == ESP_ERR_INVALID_STATE) {
    result = esp_task_wdt_init(&watchdogConfig);
  }
  if (result == ESP_OK) {
    enableLoopWDT();
    gWatchdogConfigured = true;
  }
#else
  // Arduino-ESP32 starts the task watchdog with its compiled-in timeout and
  // enrolls the CPU0 idle task. Temporarily remove that task so the watchdog
  // can be re-created with this application's shorter timeout.
  disableCore0WDT();
  if (esp_task_wdt_deinit() == ESP_OK &&
      esp_task_wdt_init(config::kWatchdogTimeoutSeconds, true) == ESP_OK) {
    enableCore0WDT();
    enableLoopWDT();
    gWatchdogConfigured = true;
    return;
  }

  // Preserve watchdog protection if reconfiguration ever fails.
  esp_task_wdt_init(5, true);
  enableCore0WDT();
  enableLoopWDT();
#endif
}

void selectEvaluation(uint8_t mode, Correction correction, uint32_t nowMs) {
  if (!gGpsUart.select(mode, correction, nowMs)) return;
  gRateMonitor.disconnect(nowMs); gGgaRateMonitor.disconnect(nowMs);
  gRateMonitor.setInterval(gGpsUart.intervalMs());
  gGgaRateMonitor.setInterval(gGpsUart.intervalMs());
  gGpsData.invalidateFix(); gNmeaParser.reset();
#if ENABLE_RACECHRONO_DIY
  gHasPublishedGgaEpoch = false;
#endif
  gMeasuredHz = 0; gRateCount = 0; gRateWindowStartedMs = nowMs;
}

void selectMode(uint8_t mode) {
  if (gPreferences.putUChar("profile", EvaluationSelection::profile(
          mode, gSavedCorrection)) != 1) {
    gUsbLog.printf("[GPS] mode could not be saved; selection rejected\r\n");
    return;
  }
  gSavedMode = mode;
  gUsbLog.printf("[MODE] saved=%u\r\n", usbModeNumber(mode));
  notifyMode(mode);
  selectEvaluation(mode, gGpsUart.correction(), millis());
  gSelection.requested(false);
}

void updateModeButton(uint32_t nowMs) {
  const int reading = digitalRead(config::kModeButtonPin);
  if (reading != gModeButtonRawState) {
    gModeButtonRawState = reading;
    gModeButtonRawChangedMs = nowMs;
  }
  if (reading == gModeButtonStableState ||
      !elapsed(nowMs, gModeButtonRawChangedMs, config::kModeButtonDebounceMs)) {
    return;
  }

  gModeButtonStableState = reading;
  if (reading == HIGH) {
    gModeButtonArmed = true;
#if ENABLE_RACECHRONO_NMEA0183
    if (gButtonHeld) {
      gButtonHeld = false;
      if (elapsed(nowMs, gButtonPressedMs, 10000)) {
        if (!racechronoNmea::resetCredentials()) gUsbLog.printf("[WiFi] reset failed\r\n");
      } else {
        selectMode(static_cast<uint8_t>((gSavedMode + 1U) % 3U));
      }
    }
#endif
  } else if (gModeButtonArmed) {
    gModeButtonArmed = false;
#if ENABLE_RACECHRONO_NMEA0183
    gButtonHeld = true;
    gButtonPressedMs = nowMs;
#else
    selectMode(static_cast<uint8_t>((gSavedMode + 1U) % 3U));
#endif
  }
}

void logConfigReports() {
  UbxConfigurator::Report report;
  while (gGpsUart.takeConfigReport(report)) {
    gUsbLog.printf("[GPS] setting=%s key=%08lX requested=%lu readback=%lu result=%s\r\n",
                  report.name, static_cast<unsigned long>(report.key),
                  static_cast<unsigned long>(report.requested),
                  static_cast<unsigned long>(report.actual), configResultName(report.result));
  }
  static bool summaryLogged = false;
  if (!gGpsUart.ready()) summaryLogged = false;
  else if (!summaryLogged) {
    logConfigSummary();
    const auto action = gSelection.completed(gGpsUart.configurationSucceeded(),
                                             gGpsUart.mode(), gGpsUart.correction());
    switch (action) {
      case EvaluationSelection::Action::Save:
        if (gPreferences.putUChar("profile", EvaluationSelection::profile(gSavedMode, gGpsUart.correction())) == 1) {
          gSavedCorrection = gGpsUart.correction();
        } else gUsbLog.printf("[GPS] verified selection could not be saved\r\n");
        break;
      case EvaluationSelection::Action::Restore:
        gUsbLog.printf("[GPS] configuration failed; restoring last verified selection\r\n");
        selectEvaluation(gSelection.verifiedMode(), gSelection.verifiedCorrection(), millis());
        break;
      case EvaluationSelection::Action::RestoreFailed:
        gUsbLog.printf("[GPS] restore failed; receiver configuration is unverified\r\n");
        break;
      case EvaluationSelection::Action::None:
        break;
    }
    summaryLogged = gGpsUart.ready();
  }
}

void logStreamRate(GpsRateMonitor& monitor, const char* stream, uint32_t nowMs) {
  monitor.update(nowMs);
  GpsRateMonitor::Stats report;
  if (monitor.takeReport(report)) {
    gUsbLog.printf(
        "[RATE60] result=%s duration_ms=%lu rate=%.3fHz interval_ms=%u exact=%.2f%% "
        "samples=%lu total=%lu invalid_fix=%lu fix=%.2f%% missing=%lu max_rx_gap_ms=%lu discontinuities=%lu stream=%s\r\n",
        report.interrupted ? "aborted" : (report.passed() ? "pass" : "fail"),
        static_cast<unsigned long>(report.durationMs), report.hz(), report.intervalMs, report.exactPercent(),
        static_cast<unsigned long>(report.samples),
        static_cast<unsigned long>(report.totalSamples),
        static_cast<unsigned long>(report.invalidFixes), report.fixPercent(),
        static_cast<unsigned long>(report.missingEpochs),
        static_cast<unsigned long>(report.maxReceiveGapMs),
        static_cast<unsigned long>(report.discontinuities), stream);
  }
}

void logPowerState() {
  gUsbLog.printf("[PWR] source=external gps_supply=3V3 board=ESP32-C6\r\n");
}

void logUartState(bool force) {
  const GpsUart::State state = gGpsUart.state();
  const uint32_t baud = gGpsUart.baud();
  if (!force && state == gLastLoggedUartState && baud == gLastLoggedBaud) return;
  gUsbLog.printf("[UART] state=%s baud=%lu\r\n", uartStateName(state),
                 static_cast<unsigned long>(baud));
  gLastLoggedUartState = state;
  gLastLoggedBaud = baud;
}

#if ENABLE_RACECHRONO_DIY
void logBleState(bool force) {
  const bool connected = gBle.connected();
  const bool notify = gBle.mainNotifyEnabled();
  const auto connection = gBle.connectionDiagnostics();
  if (!force && connected == gLastLoggedBleConnected &&
      notify == gLastLoggedBleNotify && connection.revision == gLastLoggedBleRevision) {
    return;
  }
  gUsbLog.printf("[BLE] connected=%s gps_notify=%s name=\"%s\" "
                 "profile=multi7p5_22p5 interval_us=%lu latency=%u timeout_ms=%u mtu=%u "
                 "request_rc=%d request_attempts=%lu\r\n",
                 connected ? "yes" : "no", notify ? "on" : "off",
                 gBle.deviceName(),
                 static_cast<unsigned long>(connection.intervalUs), connection.latency,
                 connection.timeoutMs, connection.mtu, connection.requestResult,
                 static_cast<unsigned long>(connection.requestAttempts));
  gLastLoggedBleConnected = connected;
  gLastLoggedBleNotify = notify;
  gLastLoggedBleRevision = connection.revision;
}
#endif

void logGpsStatus(uint32_t nowMs, bool force) {
  if (!force && !elapsed(nowMs, gLastUsbStatusMs,
                         config::kUsbStatusPeriodMs)) {
    return;
  }
  gLastUsbStatusMs = nowMs;
  const uint32_t checksumErrors =
      gNmeaParser.checksumErrorCount() +
      gGpsUart.probeChecksumErrorCount() +
      gGpsUart.binaryChecksumErrorCount();
  const uint32_t overflows = gNmeaParser.overflowCount() +
                             gGpsUart.probeOverflowCount() +
                             gGpsUart.binaryOverflowCount();
  const int satellites =
      gGpsData.hasSatellites ? static_cast<int>(gGpsData.satellites) : -1;
  const int fixQuality =
      gGpsData.hasFixQuality ? static_cast<int>(gGpsData.fixQuality) : -1;
  const auto& rateStats = gRateMonitor.stats();
  const double hdop = gGpsData.hasHdop ? static_cast<double>(gGpsData.hdop)
                                      : -1.0;
  gUsbLog.printf(
      "[GPS] state=%s baud=%lu bytes=%lu RMC=%lu GGA=%lu GSA=%lu other=%lu "
      "checksum_err=%lu overflow=%lu rx_edges=%lu rate=%.1fHz "
      "fix=%s quality=%d sats=%d hdop=%.2f "
      "rate_window=%s utc_dt_ms=%lu missing=%lu max_rx_gap_ms=%lu exact_100ms=%.2f%% "
      "mode=%u corr=%u cpu_high=%s corr_observed=%lu corr_used=%lu corr_epoch_ms=%lu corr_age_ms=%lu\r\n",
      uartStateName(gGpsUart.state()),
      static_cast<unsigned long>(gGpsUart.baud()),
      static_cast<unsigned long>(gGpsUart.receivedByteCount()),
      static_cast<unsigned long>(gRmcCount),
      static_cast<unsigned long>(gGgaCount),
      static_cast<unsigned long>(gGsaCount),
      static_cast<unsigned long>(gOtherCount),
      static_cast<unsigned long>(checksumErrors),
      static_cast<unsigned long>(overflows),
      static_cast<unsigned long>(gGpsRxEdgeCount), gMeasuredHz,
      gGpsData.valid ? "valid" : "invalid", fixQuality, satellites, hdop,
      gRateMonitor.measuring() ? "measuring" : "warmup",
      static_cast<unsigned long>(rateStats.lastUtcIntervalMs),
      static_cast<unsigned long>(rateStats.missingEpochs),
      static_cast<unsigned long>(rateStats.maxReceiveGapMs), rateStats.exactPercent(),
      usbModeNumber(gGpsUart.mode()), unsigned(gGpsUart.correction()),
      !gGpsUart.highPerformanceKnown() ? "unknown" :
          (gGpsUart.highPerformance() ? "yes" : "no"),
      static_cast<unsigned long>(gGpsUart.correctionObservedCount()),
      static_cast<unsigned long>(gGpsUart.correctionUsedCount()),
      static_cast<unsigned long>(gGpsUart.correctionEpochMs()),
      static_cast<unsigned long>(gGpsUart.correctionAgeMs(nowMs)));
  gUsbLog.printf("[USB] nmea_dropped=%lu\r\n",
                 static_cast<unsigned long>(gUsbLog.droppedNmea()));
#if ENABLE_RACECHRONO_NMEA0183
  if (gWifiReady && gUsbLog.debug()) {
    const auto wifi = racechronoNmea::status();
    gUsbLog.printf(
        "[WiFi] uptime_ms=%lu stations=%lu clients=%lu sent=%lu input_dropped=%lu "
        "client_dropped=%lu disconnects=%lu last_errno=%d\r\n",
        static_cast<unsigned long>(nowMs),
        static_cast<unsigned long>(wifi.stations),
        static_cast<unsigned long>(wifi.clients),
        static_cast<unsigned long>(wifi.sent),
        static_cast<unsigned long>(wifi.inputDropped),
        static_cast<unsigned long>(wifi.clientDropped),
        static_cast<unsigned long>(wifi.disconnected), wifi.lastSocketError);
    for (const auto& peer : wifi.peers) {
      if (!peer.address) continue;
      const String ip = IPAddress(peer.address).toString();
      gUsbLog.printf(
          "[WiFi TCP] uptime_ms=%lu ip=%s sent=%lu writes=%lu stall_ms=%lu "
          "max_stall_ms=%lu send_errno=%d rssi_dbm=%d\r\n",
          static_cast<unsigned long>(nowMs), ip.c_str(),
          static_cast<unsigned long>(peer.sentLines), static_cast<unsigned long>(peer.writes),
          static_cast<unsigned long>(peer.stalledMs), static_cast<unsigned long>(peer.maxStalledMs),
          peer.lastSendError, peer.rssi);
    }
  }
#endif
  gUsbLog.printf("[PVT] fix=%s utc=%02d:%02d:%02d.%03d lat=%.8f lon=%.8f alt=%.2f speed_kmh=%.2f"
#if ENABLE_RACECHRONO_DIY
                 " ble=%lu"
#endif
                 "\r\n",
                 gGpsData.valid ? "valid" : "invalid", gGpsData.hour,
                 gGpsData.minute, gGpsData.second, gGpsData.millisecond,
                 gGpsData.latitude, gGpsData.longitude, gGpsData.altitude_m,
                 gGpsData.speed_kmh
#if ENABLE_RACECHRONO_DIY
                 , static_cast<unsigned long>(gBlePublishCount)
#endif
                 );
}

void logUsbConnected(uint32_t nowMs) {
  gUsbLog.printf("[USB] debug snapshot at %lu ms (boot never waits for host)\r\n",
                 static_cast<unsigned long>(nowMs));
  gUsbLog.printf("[WDT] enabled=yes timeout=%lus configured=%s boot_reset=%s(%d)\r\n",
                 static_cast<unsigned long>(gWatchdogConfigured
                                                ? config::kWatchdogTimeoutSeconds
                                                : 5),
                 gWatchdogConfigured ? "yes" : "fallback",
                 resetReasonName(gBootResetReason),
                 static_cast<int>(gBootResetReason));
  logPowerState();
#if ENABLE_RACECHRONO_NMEA0183
  gUsbLog.printf("[WiFi] NMEA TCP 192.168.4.1:2000 ready=%s\r\n", gWifiReady ? "yes" : "no");
#endif
  logUartState(true);
#if ENABLE_RACECHRONO_DIY
  logBleState(true);
#endif
  logConfigSummary();
  logGpsStatus(nowMs, true);
}

}  // namespace

void setup() {
  pinMode(config::kLedPin, OUTPUT);
  digitalWrite(config::kLedPin, HIGH);
  pinMode(config::kModeButtonPin, INPUT_PULLUP);
  gModeButtonRawState = digitalRead(config::kModeButtonPin);
  gModeButtonStableState = gModeButtonRawState;
  gModeButtonArmed = gModeButtonStableState == HIGH;
  gModeButtonRawChangedMs = millis();
  gUsbLog.begin();

  gPreferences.begin("M10", false);
  const uint8_t profile = gPreferences.getUChar("profile", 0xFF);
  if (EvaluationSelection::validProfile(profile)) {
    gSavedMode = EvaluationSelection::profileMode(profile);
    gSavedCorrection = EvaluationSelection::profileCorrection(profile);
  } else {
    gSavedMode = gPreferences.getUChar("mode", config::kDefaultMode);
    if (gSavedMode > 3) gSavedMode = config::kDefaultMode;
    if (gSavedMode == 3) gSavedMode = 2;  // Legacy mode 4 becomes mode 3.
    const uint8_t savedCorr = gPreferences.getUChar("corr", static_cast<uint8_t>(kDefaultCorrection));
    gSavedCorrection = savedCorr < 3 ? Correction(savedCorr) : kDefaultCorrection;
  }
  gPrecisionMode = gSavedMode; gCorrection = gSavedCorrection;

  setStatusLed(false);
#if ENABLE_RACECHRONO_DIY
  gBle.begin();
#endif
#if ENABLE_RACECHRONO_NMEA0183
  gWifiReady = racechronoNmea::begin();
#endif
  const uint32_t nowMs = millis();
  gGpsUart.begin(nowMs);
  selectEvaluation(gPrecisionMode, gCorrection, nowMs);
  notifyMode(gPrecisionMode);
  attachInterrupt(digitalPinToInterrupt(config::kGpsRxPin), onGpsRxEdge,
                  CHANGE);
  gRateWindowStartedMs = nowMs;
  gLastUsbStatusMs = nowMs;

  // The framework feeds the watchdog only when loop() returns, so a blocked
  // USB, BLE, or GPS call causes a hardware-assisted reboot.
  configureWatchdog();

  if (gUsbLog.connected()) logUsbConnected(nowMs);
}

void loop() {
  const uint32_t nowMs = millis();
  const bool usbJustConnected = gUsbLog.update();
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    UsbCommand command;
    if (!gUsbCommandParser.encode(static_cast<char>(c), command)) continue;
    if (!usbCommandAllowed(command.type, gUsbLog.debug())) continue;
    switch (command.type) {
      case UsbCommandType::SelectMode:
        selectMode(command.mode);
        break;
      case UsbCommandType::SetCorrection:
        selectEvaluation(gGpsUart.mode(), command.correction, nowMs);
        gSelection.requested();
        break;
      case UsbCommandType::Status:
        logConfigSummary();
        logGpsStatus(nowMs, true);
        break;
      case UsbCommandType::Help:
        gUsbLog.printf(
            "[GPS] commands: 1..3 (no newline), dbg, nmea, corr off|sbas|slas, status, help (LF/CRLF)\r\n");
        break;
      case UsbCommandType::Debug:
        gUsbLog.request(UsbOutput::Mode::Debug);
        break;
      case UsbCommandType::Nmea:
        gUsbLog.request(UsbOutput::Mode::Nmea);
        break;
      case UsbCommandType::None:
        break;
    }
  }
  updateModeButton(millis());
#if ENABLE_RACECHRONO_NMEA0183
  if (gWifiReady) racechronoNmea::service();
#endif
  const bool debug = gUsbLog.debug();
  if (debug && (!gWasDebug || usbJustConnected)) logUsbConnected(nowMs);
  gWasDebug = debug;
  gGpsUart.update(nowMs);
#if ENABLE_RACECHRONO_DIY
  gBle.service(nowMs);
#endif
  logUartState(false);
#if ENABLE_RACECHRONO_DIY
  logBleState(false);
#endif
  logConfigReports();

  const bool gpsReady = gGpsUart.ready();
  if (gWasGpsReady && !gpsReady) {
    gRateMonitor.disconnect(nowMs);
    gGgaRateMonitor.disconnect(nowMs);
    gGpsData.invalidateFix();
    gNmeaParser.reset();
#if ENABLE_RACECHRONO_DIY
    gHasPublishedGgaEpoch = false;
#endif
    gMeasuredHz = 0.0F;
    gRateCount = 0;
    gRateWindowStartedMs = nowMs;
#if ENABLE_RACECHRONO_DIY
    publishGps(gGpsData);
#endif
  }
  gWasGpsReady = gpsReady;

  // Bound each pass so BLE and LED housekeeping remain responsive even if
  // the UART buffer has accumulated a large burst.
  size_t byteBudget = 768;
  while (byteBudget-- > 0 && gGpsUart.available() > 0) {
    const int value = gGpsUart.read();
    if (value < 0) break;
    handleSentence(gNmeaParser.encode(static_cast<char>(value), gGpsData, nowMs),
                   nowMs);
  }

  logStreamRate(gRateMonitor, "RMC", nowMs);
  logStreamRate(gGgaRateMonitor, "GGA", nowMs);
  // Commands can start a notification after the loop timestamp (NVS writes).
  // An older timestamp would underflow its elapsed time and skip the pattern.
#if ENABLE_RACECHRONO_NMEA0183
  if (gButtonHeld && elapsed(millis(), gButtonPressedMs, 10000)) {
    setStatusLed((millis() / 100) % 2 == 0);
  } else
#endif
  updateStatusLed(millis(), gGpsData.valid);
  logGpsStatus(nowMs, false);
  // yield() keeps this priority-1 task runnable and does not guarantee that
  // CPU0's priority-0 idle task runs. Arduino's unicore fallback waits until
  // >2000 ms, which races our 2000 ms task watchdog. Block for one tick (1 ms
  // in this build) so idle can feed its watchdog even with continuous GPS RX.
  vTaskDelay(1);
}

#endif
