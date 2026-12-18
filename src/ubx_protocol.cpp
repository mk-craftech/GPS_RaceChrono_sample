#include "ubx_protocol.h"

UbxCorrectionStats ubxNavSigCorrections(const UbxMessage& message, uint8_t source) {
  UbxCorrectionStats result;
  if (message.cls != 1 || message.id != 0x43 || message.length < 8 ||
      message.length < 8u + unsigned(message.payload[5]) * 16u) return result;
  result.valid = true;
  result.epochMs = ubxGetU32(message.payload);
  for (unsigned i = 0; i < message.payload[5]; ++i) {
    const uint8_t* sig = message.payload + 8 + i * 16;
    if (sig[8] != source) continue;
    ++result.observed;
    const uint16_t flags = ubxGetU16(sig + 10);
    if ((flags & (1u << 3)) && (flags & (1u << 6))) ++result.used;
  }
  return result;
}

uint16_t ubxGetU16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t ubxGetU32(const uint8_t* p) { return uint32_t(ubxGetU16(p)) | (uint32_t(ubxGetU16(p + 2)) << 16); }
void ubxPutU16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void ubxPutU32(uint8_t* p, uint32_t v) { ubxPutU16(p, uint16_t(v)); ubxPutU16(p + 2, uint16_t(v >> 16)); }

size_t encodeUbx(const UbxMessage& m, uint8_t* out, size_t capacity) {
  if (!out || m.length > UbxMessage::kMaxPayload || capacity < size_t(m.length) + 8) return 0;
  out[0] = 0xb5; out[1] = 0x62; out[2] = m.cls; out[3] = m.id;
  ubxPutU16(out + 4, m.length);
  uint8_t a = 0, b = 0;
  for (size_t i = 2; i < size_t(m.length) + 6; ++i) {
    if (i >= 6) out[i] = m.payload[i - 6];
    a += out[i]; b += a;
  }
  out[m.length + 6] = a; out[m.length + 7] = b;
  return size_t(m.length) + 8;
}

void UbxParser::reset() { position_ = length_ = 0; ckA_ = ckB_ = 0; }

bool UbxParser::encode(uint8_t c, UbxMessage& out) {
  if (position_ == 0) { if (c == 0xb5) position_ = 1; return false; }
  if (position_ == 1) {
    if (c == 0x62) { position_ = 2; ckA_ = ckB_ = 0; current_ = UbxMessage{}; }
    else position_ = c == 0xb5 ? 1 : 0;
    return false;
  }
  if (position_ == 2) { current_.cls = c; addChecksum(c); }
  else if (position_ == 3) { current_.id = c; addChecksum(c); }
  else if (position_ == 4) { length_ = c; addChecksum(c); }
  else if (position_ == 5) {
    length_ |= uint16_t(c) << 8; addChecksum(c);
    if (length_ > UbxMessage::kMaxPayload) { ++overflows_; reset(); return false; }
    current_.length = length_;
  } else if (position_ < 6 + length_) {
    current_.payload[position_ - 6] = c; addChecksum(c);
  } else if (position_ == 6 + length_) {
    if (c != ckA_) { ++checksumErrors_; reset(); return false; }
  } else {
    const bool valid = c == ckB_;
    if (valid) out = current_; else ++checksumErrors_;
    reset(); return valid;
  }
  ++position_;
  return false;
}
