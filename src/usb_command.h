#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ubx_configurator.h"

enum class UsbCommandType : uint8_t {
  None,
  SelectMode,
  SetCorrection,
  Status,
  Help,
  Debug,
  Nmea,
};

struct UsbCommand {
  UsbCommandType type = UsbCommandType::None;
  uint8_t mode = 0;
  Correction correction = Correction::Off;
};

constexpr uint8_t usbModeNumber(uint8_t internalMode) {
  return internalMode + 1U;
}

constexpr bool usbCommandAllowed(UsbCommandType type, bool debug) {
  return debug || type == UsbCommandType::SelectMode ||
         type == UsbCommandType::Debug || type == UsbCommandType::Nmea;
}

class UsbCommandParser {
 public:
  // Returns true only when a supported command is complete. Unsupported input
  // is silently discarded.
  bool encode(char c, UsbCommand& command);

 private:
  static constexpr size_t kLineSize = 40;
  char line_[kLineSize] = {};
  size_t length_ = 0;
  bool overflow_ = false;
};
