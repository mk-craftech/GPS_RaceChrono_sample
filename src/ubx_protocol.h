#pragma once
#include <stddef.h>
#include <stdint.h>

struct UbxMessage {
  static constexpr size_t kMaxPayload = 1024;
  uint8_t cls = 0, id = 0;
  uint16_t length = 0;
  uint8_t payload[kMaxPayload] = {};
};

size_t encodeUbx(const UbxMessage& message, uint8_t* out, size_t capacity);
uint16_t ubxGetU16(const uint8_t* p);
uint32_t ubxGetU32(const uint8_t* p);
void ubxPutU16(uint8_t* p, uint16_t value);
void ubxPutU32(uint8_t* p, uint32_t value);

struct UbxCorrectionStats { uint32_t epochMs = 0; unsigned observed = 0, used = 0; bool valid = false; };
UbxCorrectionStats ubxNavSigCorrections(const UbxMessage& message, uint8_t source);

class UbxParser {
 public:
  bool encode(uint8_t byte, UbxMessage& out);
  void reset();
  bool inFrame() const { return position_ != 0; }
  uint32_t checksumErrorCount() const { return checksumErrors_; }
  uint32_t overflowCount() const { return overflows_; }
 private:
  UbxMessage current_;
  uint16_t position_ = 0, length_ = 0;
  uint8_t ckA_ = 0, ckB_ = 0;
  uint32_t checksumErrors_ = 0, overflows_ = 0;
  void addChecksum(uint8_t byte) { ckA_ += byte; ckB_ += ckA_; }
};
