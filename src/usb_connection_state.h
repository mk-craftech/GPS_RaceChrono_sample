#pragma once

#include <stdint.h>

// HWCDC may briefly report disconnected when its TX path stalls. Keep those
// transient reports from generating repeated reconnect snapshots.
class UsbConnectionState {
 public:
  void reset(bool connected) {
    connected_ = connected;
    disconnectPending_ = false;
  }

  // Returns true only for a new connection after a sustained disconnect.
  bool update(bool connected, uint32_t nowMs) {
    if (connected) {
      disconnectPending_ = false;
      const bool justConnected = !connected_;
      connected_ = true;
      return justConnected;
    }
    if (!connected_) return false;
    if (!disconnectPending_) {
      disconnectPending_ = true;
      disconnectedAtMs_ = nowMs;
    } else if (uint32_t(nowMs - disconnectedAtMs_) >= kDisconnectGraceMs) {
      connected_ = false;
      disconnectPending_ = false;
    }
    return false;
  }

  bool connected() const { return connected_; }

 private:
  static constexpr uint32_t kDisconnectGraceMs = 1000;
  bool connected_ = false;
  bool disconnectPending_ = false;
  uint32_t disconnectedAtMs_ = 0;
};
