#pragma once

#include <stdint.h>
#include "usb_connection_state.h"
#include "usb_output.h"

class UsbLogger {
 public:
  // Starts USB CDC and returns immediately. No host connection is required.
  void begin();

  // Drains one bounded TX chunk; returns true on a connection after at least
  // one second of continuous disconnect (or the first host connection).
  bool update();
  bool connected() const { return connection_.connected(); }

  void printf(const char* format, ...);
  void nmea(const char* sentence) { output_.nmea(sentence); }
  void request(UsbOutput::Mode mode) { output_.request(mode); }
  bool debug() const { return output_.debug(); }
  uint32_t droppedNmea() const { return output_.droppedNmea(); }

 private:
  UsbConnectionState connection_;
  UsbOutput output_;
};
