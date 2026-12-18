#include "usb_log.h"

#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>

#include "../config.h"

void UsbLogger::begin() {
  // A short timeout prevents a stalled/disconnected host from delaying GPS and
  // BLE work. Serial.begin() itself does not wait for USB enumeration.
  Serial.setTxBufferSize(1024);
  Serial.setTxTimeoutMs(2);
  Serial.begin(config::kUsbSerialBaud);
  connection_.reset(static_cast<bool>(Serial));
}

bool UsbLogger::update() {
  const bool justConnected =
      connection_.update(static_cast<bool>(Serial), millis());
  // HWCDC stays initialized across host reconnects. Do not recreate its TX
  // ring buffer while the USB ISR may be accessing it, or discard queued data.
  // Never enter HWCDC write's buffer-full wait path: a host can stop
  // reading without unplugging. That path logs while holding the TX mutex
  // and can stall the loop when framework logging also targets USB.
  // Keep probing without a DTR gate so Android clients can still receive.
  const int freeBytes = Serial.availableForWrite();
  const size_t remaining = output_.remaining();
  if (remaining && freeBytes > 0) {
    size_t budget = remaining < 256 ? remaining : 256;
    if (budget > static_cast<size_t>(freeBytes)) {
      budget = static_cast<size_t>(freeBytes);
    }
    output_.consume(Serial.write(
        reinterpret_cast<const uint8_t*>(output_.data()), budget));
  }
  return justConnected;
}

void UsbLogger::printf(const char* format, ...) {
  // USB host stacks such as Android CDC clients may not assert DTR. Do not
  // gate the log stream on the host connection flag; writes to a disconnected
  // CDC endpoint are bounded by the free-space check in update().
  if (format == nullptr || !output_.debug()) return;

  char line[768];
  va_list args;
  va_start(args, format);
  const int length = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (length <= 0) return;

  if (static_cast<size_t>(length) >= sizeof(line) - 2U) return;
  size_t writeLength = static_cast<size_t>(length);
  // All diagnostics are complete CRLF lines, including future callers.
  while (writeLength && (line[writeLength - 1] == '\r' || line[writeLength - 1] == '\n')) --writeLength;
  line[writeLength++] = '\r'; line[writeLength++] = '\n';
  output_.diagnostic(line, writeLength);
}
