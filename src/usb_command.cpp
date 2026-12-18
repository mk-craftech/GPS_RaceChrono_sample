#include "usb_command.h"

#include <string.h>

bool UsbCommandParser::encode(char c, UsbCommand& command) {
  command = UsbCommand{};
  if (c == '\r') return false;

  if (!overflow_ && length_ == 0 && c >= '0' && c <= '9') {
    if (c < '1' || c > '3') return false;
    command.type = UsbCommandType::SelectMode;
    command.mode = static_cast<uint8_t>(c - '1');
    return true;
  }

  if (c != '\n') {
    if (overflow_) return false;
    if (length_ < kLineSize - 1U) {
      line_[length_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  if (overflow_) { overflow_ = false; length_ = 0; return false; }

  line_[length_] = '\0';
  if (strcmp(line_, "dbg") == 0) {
    command.type = UsbCommandType::Debug;
  } else if (strcmp(line_, "nmea") == 0) {
    command.type = UsbCommandType::Nmea;
  } else if (strcmp(line_, "corr off") == 0) {
    command.type = UsbCommandType::SetCorrection;
    command.correction = Correction::Off;
  } else if (strcmp(line_, "corr sbas") == 0) {
    command.type = UsbCommandType::SetCorrection;
    command.correction = Correction::Sbas;
  } else if (strcmp(line_, "corr slas") == 0) {
    command.type = UsbCommandType::SetCorrection;
    command.correction = Correction::Slas;
  } else if (strcmp(line_, "status") == 0) {
    command.type = UsbCommandType::Status;
  } else if (strcmp(line_, "help") == 0) {
    command.type = UsbCommandType::Help;
  }
  length_ = 0;
  return command.type != UsbCommandType::None;
}
