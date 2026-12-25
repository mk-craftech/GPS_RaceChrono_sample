#include "../config.h"

#if ENABLE_RACECHRONO_NMEA0183
#include "device_name.h"
#include "racechrono_nmea.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_wifi.h>
#include <esp_wifi_ap_get_sta_list.h>
#include <lwip/sockets.h>
#include <atomic>
#include <mutex>

namespace racechronoNmea {
namespace {
constexpr char kSsidPrefix[] = "GPS-WIFI_";
constexpr char kDefaultPassword[] = "12345678";
constexpr char kCredentialsKey[] = "credentials";
constexpr size_t kMaxSsidBytes = 32;
constexpr size_t kMaxPasswordBytes = 63;
constexpr uint32_t kMaxAgeMs = 10000;
// At 115200 bps a maximum-length NMEA line takes about 12 ms on the UART.
constexpr uint32_t kPairWaitMs = 15;
constexpr size_t kInputQueueLines = 16;
constexpr uint32_t kHistoryLines = 512;  // 25 Hz x two sentences x 10 s, plus headroom.
constexpr unsigned kWritesPerPass = 4;
WiFiServer server(2000, kMaxClients);
WebServer web(80);
String ssid;
String password;
std::mutex credentialsMutex;
std::atomic<bool> restarting{false};
uint32_t savedMs = 0;

struct Line {
  uint32_t receivedMs;
  uint32_t epochMs;
  uint8_t length;
  NmeaParser::SentenceType type;
  bool hasEpoch;
  char bytes[130];  // NmeaParser maximum + CRLF and terminator
};
QueueHandle_t lines = nullptr;
// Only the TCP task accesses the history. A power-of-two size keeps the
// index consistent when the unsigned sequence number wraps.
Line history[kHistoryLines];
uint32_t historyEnd = 0;
std::atomic<uint32_t> clients{0};
std::atomic<uint32_t> sent{0};
std::atomic<uint32_t> inputDropped{0};
std::atomic<uint32_t> clientDropped{0};
std::atomic<uint32_t> disconnected{0};
std::atomic<int> lastSocketError{0};

struct Peer {
  WiFiClient client;
  std::atomic<uint32_t> address{0};
  std::atomic<uint32_t> sentLines{0};
  std::atomic<uint32_t> writes{0};
  std::atomic<uint32_t> stalledMs{0};
  std::atomic<uint32_t> maxStalledMs{0};
  std::atomic<int> lastSendError{0};
  uint32_t nextLine = 0;
  Line partial;
  size_t offset = 0;
  bool stalled = false;
  uint32_t stalledSinceMs = 0;

  void updateStall(uint32_t nowMs, bool blocked, int error = 0) {
    if (blocked && !stalled) stalledSinceMs = nowMs;
    if (blocked || stalled) {
      const uint32_t duration = nowMs - stalledSinceMs;
      if (duration > maxStalledMs.load(std::memory_order_relaxed))
        maxStalledMs.store(duration, std::memory_order_relaxed);
      stalledMs.store(blocked ? duration : 0, std::memory_order_relaxed);
    }
    if (error) lastSendError.store(error, std::memory_order_relaxed);
    stalled = blocked;
  }

  uint32_t pendingCount() const {
    return historyEnd - nextLine + (offset != 0);
  }

  const Line& front() const {
    return offset ? partial : history[nextLine % kHistoryLines];
  }

  void finishLine() {
    if (offset) offset = 0;
    else ++nextLine;
  }

  void keepPartial(size_t bytes) {
    if (!offset) {
      // Retain the unfinished sentence even if history wraps while blocked.
      partial = front();
      ++nextLine;
    }
    offset += bytes;
  }

  void close(int error) {
    client.stop();
    address.store(0, std::memory_order_relaxed);
    clientDropped.fetch_add(pendingCount(), std::memory_order_relaxed);
    nextLine = historyEnd;
    offset = 0;
    clients.fetch_sub(1, std::memory_order_relaxed);
    disconnected.fetch_add(1, std::memory_order_relaxed);
    lastSocketError.store(error, std::memory_order_relaxed);
  }

};

bool retryable(int error) {
  return error == EAGAIN || error == EWOULDBLOCK || error == EINTR ||
         error == ENOMEM || error == ENOBUFS;
}

void flushPeer(Peer& peer) {
  const uint32_t pendingHistory = historyEnd - peer.nextLine;
  if (pendingHistory > kHistoryLines) {
    clientDropped.fetch_add(pendingHistory - kHistoryLines, std::memory_order_relaxed);
    peer.nextLine = historyEnd - kHistoryLines;
  }

  unsigned writesLeft = kWritesPerPass;
  while (peer.pendingCount() && writesLeft) {
    const Line& line = peer.front();
    const uint32_t age = millis() - line.receivedMs;
    // Expire only whole, unsent lines. Finish a partial sentence before
    // starting another one, even when the TCP send buffer fills temporarily.
    if (peer.offset == 0 && age >= kMaxAgeMs) {
      peer.finishLine();
      clientDropped.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    if (peer.pendingCount() == 1 && peer.offset == 0 && line.hasEpoch && age < kPairWaitMs)
      return;

    const char* data = line.bytes + peer.offset;
    const size_t firstLength = line.length - peer.offset;
    size_t length = firstLength;
    char pair[2 * sizeof(line.bytes)];
    if (peer.pendingCount() > 1 && line.hasEpoch) {
      const uint32_t nextIndex = peer.nextLine + (peer.offset == 0);
      const Line& next = history[nextIndex % kHistoryLines];
      if (next.hasEpoch && next.epochMs == line.epochMs && next.type != line.type &&
          millis() - next.receivedMs < kMaxAgeMs) {
        memcpy(pair, data, firstLength);
        memcpy(pair + firstLength, next.bytes, next.length);
        data = pair;
        length += next.length;
      }
    }

    --writesLeft;
    peer.writes.fetch_add(1, std::memory_order_relaxed);
    const int n = send(peer.client.fd(), data, length, MSG_DONTWAIT);
    if (n <= 0) {
      const int error = n < 0 ? errno : 0;
      peer.updateStall(millis(), true, error);
      if (n < 0 && !retryable(error)) peer.close(error);
      return;
    }
    peer.updateStall(millis(), false);
    size_t remaining = static_cast<size_t>(n);
    uint32_t completed = 0;
    while (peer.pendingCount() && remaining >= peer.front().length - peer.offset) {
      remaining -= peer.front().length - peer.offset;
      peer.finishLine();
      ++completed;
    }
    if (remaining) peer.keepPartial(remaining);
    peer.sentLines.fetch_add(completed, std::memory_order_relaxed);
    sent.fetch_add(completed, std::memory_order_relaxed);
    if (static_cast<size_t>(n) < length) return;
  }
  if (!peer.pendingCount()) peer.updateStall(millis(), false);
}

Peer peers[kMaxClients];

void acceptPeer(WiFiClient& incoming) {
  const uint32_t address = incoming.remoteIP();
  Peer* slot = nullptr;
  for (Peer& peer : peers) {
    if (address != 0 && peer.address.load(std::memory_order_relaxed) == address) {
      // A reconnect can arrive before TCP notices the previous session ended.
      peer.close(0);
      slot = &peer;
      break;
    }
    if (!slot && peer.client.fd() < 0) slot = &peer;
  }
  if (!slot) {
    incoming.stop();
    return;
  }
  slot->client = incoming;
  slot->nextLine = historyEnd;
  slot->sentLines.store(0, std::memory_order_relaxed);
  slot->writes.store(0, std::memory_order_relaxed);
  slot->stalled = false;
  slot->stalledMs.store(0, std::memory_order_relaxed);
  slot->maxStalledMs.store(0, std::memory_order_relaxed);
  slot->lastSendError.store(0, std::memory_order_relaxed);
  slot->address.store(address, std::memory_order_relaxed);
  clients.fetch_add(1, std::memory_order_relaxed);
}

void streamTask(void*) {
  Line line;
  for (;;) {
    const bool haveLine = xQueueReceive(lines, &line, pdMS_TO_TICKS(kPairWaitMs)) == pdTRUE;
    for (Peer& peer : peers) {
      if (peer.client.fd() >= 0) {
        // This stream is output-only. Read to detect FIN even when there is
        // no GPS input and discard any bytes the client sends.
        char ignored[32];
        const int n = recv(peer.client.fd(), ignored, sizeof(ignored), MSG_DONTWAIT);
        const int error = n < 0 ? errno : 0;
        if (n == 0 || (n < 0 && !retryable(error))) peer.close(error);
      }
    }
    WiFiClient incoming = server.accept();
    if (incoming.fd() >= 0) acceptPeer(incoming);
    if (haveLine) {
      history[historyEnd % kHistoryLines] = line;
      ++historyEnd;
    }
    for (Peer& peer : peers) {
      if (peer.client.fd() < 0) continue;
      flushPeer(peer);
    }
  }
}

bool validSsid(const String& value) {
  if (value.isEmpty() || value.length() > kMaxSsidBytes) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    const auto byte = static_cast<unsigned char>(value[i]);
    if (byte < ' ' || byte == 0x7F) return false;
  }
  return true;
}

bool validPassword(const String& value) {
  if (value.length() < 8 || value.length() > kMaxPasswordBytes) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    if (value[i] < ' ' || value[i] > '~') return false;
  }
  return true;
}

String escapeHtml(const String& value) {
  String escaped;
  for (size_t i = 0; i < value.length(); ++i) {
    switch (value[i]) {
      case '&': escaped += "&amp;"; break;
      case '<': escaped += "&lt;"; break;
      case '>': escaped += "&gt;"; break;
      case '"': escaped += "&quot;"; break;
      default: escaped += value[i]; break;
    }
  }
  return escaped;
}

void settings() {
  const String escapedSsid = escapeHtml(ssid);
  String tcpStatus = "<p>GPS TCP (2000): ";
  tcpStatus += String(clients.load(std::memory_order_relaxed));
  tcpStatus += " / 2</p><ul>";
  for (const Peer& peer : peers) {
    const uint32_t address = peer.address.load(std::memory_order_relaxed);
    if (!address) continue;
    tcpStatus += "<li>";
    tcpStatus += IPAddress(address).toString();
    tcpStatus += " · 送信 ";
    tcpStatus += String(peer.sentLines.load(std::memory_order_relaxed));
    tcpStatus += " 行</li>";
  }
  tcpStatus += "</ul>";
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", String(R"HTML(<!doctype html>
<html lang="ja"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>GPS Wi-Fi Settings</title>
<style>body{font:1rem/1.6 sans-serif;margin:2rem auto;padding:0 1rem;max-width:26rem}
input,button{display:block;box-sizing:border-box;width:100%;padding:.6rem;font:inherit;margin-bottom:1rem}</style>
<h1>GPS Wi-Fi Settings</h1><p>SSID: )HTML") + escapedSsid + "</p>" + tcpStatus + R"HTML(
<form method="post" action="/save">
<label>SSID（1〜32バイト）<input type="text" name="ssid" value=")HTML" + escapedSsid + R"HTML(" maxlength="32" required></label>
<label>現在のパスワード<input type="password" name="current" autocomplete="current-password" required></label>
<label>新しいパスワード（半角英数字・記号・空白、8〜63文字。変更しない場合は空欄）
<input type="password" name="password" autocomplete="new-password" pattern="[ -~]{8,63}"></label>
<label>新しいパスワード（確認）
<input type="password" name="confirm" autocomplete="new-password"></label>
<p>再起動するとWi-FiとGPSのTCP接続が切断されます。</p>
<button>保存して再起動</button></form></html>)HTML");
}

void save() {
  constexpr char type[] = "text/plain; charset=utf-8";
  const String nextSsid = web.hasArg("ssid") ? web.arg("ssid") : ssid;
  const String next = web.arg("password");
  if (!validSsid(nextSsid)) {
    web.send(400, type, "SSIDは制御文字を含まない1〜32バイトで入力してください。");
    return;
  }
  if (web.arg("current") != password || (!next.isEmpty() && !validPassword(next)) ||
      next != web.arg("confirm")) {
    web.send(400, type, "現在のパスワード、新しいパスワードの形式、確認入力を確認してください。");
    return;
  }
  // Store both values together so a failed write cannot change just one of them.
  char credentials[kMaxSsidBytes + 1 + kMaxPasswordBytes + 1];
  const size_t length = std::snprintf(credentials, sizeof(credentials), "%s\n%s",
                                      nextSsid.c_str(), next.isEmpty() ? password.c_str() : next.c_str());
  bool saved;
  {
    std::lock_guard<std::mutex> lock(credentialsMutex);
    Preferences prefs;
    saved = prefs.begin("wifi", false) &&
        prefs.putString(kCredentialsKey, credentials) == length;
  }
  if (!saved) {
    web.send(500, type, "保存に失敗しました。");
    return;
  }
  web.send(200, type, "保存しました。再起動後、設定したSSIDとパスワードで再接続してください。");
  savedMs = millis();
  restarting = true;
}

void webTask(void*) {
  while (!restarting) {
    web.handleClient();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  vTaskDelete(nullptr);
}
}  // namespace

bool begin() {
  char defaultSsid[sizeof(kSsidPrefix) + kDeviceIdLength];
  formatDeviceName(defaultSsid, sizeof(defaultSsid), kSsidPrefix);
  Preferences prefs;
  if (!prefs.begin("wifi", false)) return false;
  if (prefs.isKey(kCredentialsKey)) {
    const String credentials = prefs.getString(kCredentialsKey);
    const int separator = credentials.indexOf('\n');
    if (separator < 0) return false;
    ssid = credentials.substring(0, separator);
    password = credentials.substring(separator + 1);
  } else {
    ssid = defaultSsid;
    password = prefs.getString("password", kDefaultPassword);
  }
  prefs.end();
  const IPAddress ip(192, 168, 4, 1);
  WiFi.persistent(false);
  if (!validSsid(ssid) || !validPassword(password) || !WiFi.mode(WIFI_AP) ||
      !WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0)) ||
      !WiFi.softAP(ssid.c_str(), password.c_str())) return false;
  server.begin();
  server.setNoDelay(true);
  if (!server) return false;
  lines = xQueueCreate(kInputQueueLines, sizeof(Line));
  if (!lines || xTaskCreate(streamTask, "nmeaTCP", 4096, nullptr, 1, nullptr) != pdPASS)
    return false;
  web.on("/", HTTP_GET, settings);
  web.on("/save", HTTP_POST, save);
  web.begin();
  return xTaskCreate(webTask, "gpsHTTP", 6144, nullptr, 1, nullptr) == pdPASS;
}

void publish(const char* sentence, NmeaParser::SentenceType type,
             bool hasEpoch, uint32_t epochMs) {
  if (!lines) return;
  Line line{};
  line.receivedMs = millis();
  line.epochMs = epochMs;
  line.type = type;
  line.hasEpoch = hasEpoch;
  const size_t length = strlen(sentence);
  if (length + 3 > sizeof(line.bytes)) return;
  line.length = static_cast<uint8_t>(length);
  memcpy(line.bytes, sentence, line.length);
  if (config::kNmeaForceGp && line.bytes[1] == 'G' && line.bytes[2] == 'N') {
    line.bytes[2] = 'P';
    char* star = strchr(line.bytes, '*');
    if (!star) return;
    unsigned checksum = 0;
    for (char* p = line.bytes + 1; p < star; ++p) checksum ^= *p;
    snprintf(star + 1, 3, "%02X", checksum);
  }
  line.bytes[line.length++] = '\r';
  line.bytes[line.length++] = '\n';
  if (xQueueSend(lines, &line, 0) != pdTRUE)
    inputDropped.fetch_add(1, std::memory_order_relaxed);
}

Status status() {
  Status result{0,
                clients.load(std::memory_order_relaxed),
                sent.load(std::memory_order_relaxed),
                inputDropped.load(std::memory_order_relaxed),
                clientDropped.load(std::memory_order_relaxed),
                disconnected.load(std::memory_order_relaxed),
                lastSocketError.load(std::memory_order_relaxed), {}};
  wifi_sta_list_t stations{};
  wifi_sta_mac_ip_list_t stationIps{};
  const bool haveStations = esp_wifi_ap_get_sta_list(&stations) == ESP_OK;
  if (haveStations) result.stations = stations.num;
  const bool haveStationIps = haveStations &&
      esp_wifi_ap_get_sta_list_with_ip(&stations, &stationIps) == ESP_OK;
  for (size_t i = 0; i < kMaxClients; ++i) {
    const Peer& peer = peers[i];
    PeerStatus& current = result.peers[i];
    current = {peer.address.load(std::memory_order_relaxed),
               peer.sentLines.load(std::memory_order_relaxed),
               peer.writes.load(std::memory_order_relaxed),
               peer.stalledMs.load(std::memory_order_relaxed),
               peer.maxStalledMs.load(std::memory_order_relaxed),
               peer.lastSendError.load(std::memory_order_relaxed), 0};
    if (!haveStationIps || !current.address) continue;
    for (int j = 0; j < stationIps.num; ++j) {
      if (stationIps.sta[j].ip.addr != current.address) continue;
      for (int k = 0; k < stations.num; ++k) {
        if (memcmp(stations.sta[k].mac, stationIps.sta[j].mac, sizeof(stations.sta[k].mac)) == 0) {
          current.rssi = stations.sta[k].rssi;
          break;
        }
      }
      break;
    }
  }
  return result;
}

void service() {
  if (restarting && millis() - savedMs >= 1500) ESP.restart();
}

bool resetCredentials() {
  std::lock_guard<std::mutex> lock(credentialsMutex);
  Preferences prefs;
  if (!prefs.begin("wifi", false) || !prefs.clear()) return false;
  prefs.end();
  ESP.restart();
  return true;
}
}  // namespace racechronoNmea
#endif
