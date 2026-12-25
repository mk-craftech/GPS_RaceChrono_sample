#pragma once

#include <stddef.h>
#include <stdint.h>
#include "nmea_parser.h"

namespace racechronoNmea {
constexpr size_t kMaxClients = 2;

struct PeerStatus {
  uint32_t address;
  uint32_t sentLines;
  uint32_t writes;
  uint32_t stalledMs;
  uint32_t maxStalledMs;
  int lastSendError;
  int rssi;
};

struct Status {
  uint32_t stations;
  uint32_t clients;
  uint32_t sent;
  uint32_t inputDropped;
  uint32_t clientDropped;
  uint32_t disconnected;
  int lastSocketError;
  PeerStatus peers[kMaxClients];
};

bool begin();
void publish(const char* sentence, NmeaParser::SentenceType type,
             bool hasEpoch, uint32_t epochMs);
Status status();
void service();
bool resetCredentials();
}  // namespace racechronoNmea
