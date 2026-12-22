#include "../config.h"

#if ENABLE_RACECHRONO_NMEA0183
#include "racechrono_nmea.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <lwip/sockets.h>
#include <atomic>

namespace racechronoNmea {
namespace {
constexpr char kSsid[] = "GPS-WIFI";
constexpr char kDefaultPassword[] = "12345678";
constexpr uint32_t kMaxAgeMs = 250;
WiFiServer server(2000);
WebServer web(80);
String password;
std::atomic<bool> restarting{false};
uint32_t savedMs = 0;

struct Line {
  uint32_t receivedMs;
  size_t length;
  char bytes[130];  // NmeaParser maximum + CRLF and terminator
};
QueueHandle_t lines = nullptr;

void streamTask(void*) {
  WiFiClient client;
  Line line;
  for (;;) {
    WiFiClient incoming = server.accept();
    if (incoming) {
      client.stop();
      client = incoming;
      xQueueReset(lines);
    }
    if (!xQueueReceive(lines, &line, pdMS_TO_TICKS(10))) continue;
    if (!client) continue;

    // WiFiClient::write can retry for seconds. Bound each line's lifetime
    // and close on failure so a partial line never joins the next sentence.
    size_t offset = 0;
    while (offset < line.length) {
      if (millis() - line.receivedMs >= kMaxAgeMs) {
        client.stop();
        break;
      }
      const int n = send(client.fd(), line.bytes + offset, line.length - offset, MSG_DONTWAIT);
      if (n > 0) {
        offset += n;
      } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
        vTaskDelay(1);
      } else {
        client.stop();
        break;
      }
    }
  }
}

bool validPassword(const String& value) {
  if (value.length() < 8 || value.length() > 63) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    if (value[i] < ' ' || value[i] > '~') return false;
  }
  return true;
}

void settings() {
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", String(R"HTML(<!doctype html>
<html lang="ja"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>GPS Wi-Fi Settings</title>
<style>body{font:1rem/1.6 sans-serif;margin:2rem auto;padding:0 1rem;max-width:26rem}
input,button{display:block;box-sizing:border-box;width:100%;padding:.6rem;font:inherit;margin-bottom:1rem}</style>
<h1>GPS Wi-Fi Settings</h1><p>SSID: )HTML") + kSsid + R"HTML(</p>
<form method="post" action="/save">
<label>現在のパスワード<input type="password" name="current" autocomplete="current-password" required></label>
<label>新しいパスワード（半角英数字・記号・空白、8〜63文字）
<input type="password" name="password" autocomplete="new-password" pattern="[ -~]{8,63}" required></label>
<label>新しいパスワード（確認）
<input type="password" name="confirm" autocomplete="new-password" required></label>
<p>再起動するとWi-FiとGPSのTCP接続が切断されます。</p>
<button>保存して再起動</button></form></html>)HTML");
}

void save() {
  constexpr char type[] = "text/plain; charset=utf-8";
  const String next = web.arg("password");
  if (web.arg("current") != password || !validPassword(next) ||
      next != web.arg("confirm")) {
    web.send(400, type, "現在のパスワード、新しいパスワードの形式、確認入力を確認してください。");
    return;
  }
  Preferences prefs;
  if (!prefs.begin("wifi", false) || prefs.putString("password", next) != next.length()) {
    web.send(500, type, "保存に失敗しました。");
    return;
  }
  prefs.end();
  web.send(200, type, "保存しました。再起動後、新しいパスワードで再接続してください。");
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
  Preferences prefs;
  if (!prefs.begin("wifi", false)) return false;
  password = prefs.getString("password", kDefaultPassword);
  prefs.end();
  const IPAddress ip(192, 168, 4, 1);
  WiFi.persistent(false);
  if (!validPassword(password) || !WiFi.mode(WIFI_AP) ||
      !WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0)) ||
      !WiFi.softAP(kSsid, password.c_str())) return false;
  server.begin();
  server.setNoDelay(true);
  if (!server) return false;
  lines = xQueueCreate(8, sizeof(Line));
  if (!lines || xTaskCreate(streamTask, "nmeaTCP", 4096, nullptr, 1, nullptr) != pdPASS)
    return false;
  web.on("/", HTTP_GET, settings);
  web.on("/save", HTTP_POST, save);
  web.begin();
  return xTaskCreate(webTask, "gpsHTTP", 6144, nullptr, 1, nullptr) == pdPASS;
}

void publish(const char* sentence) {
  if (!lines) return;
  Line line{};
  line.receivedMs = millis();
  line.length = strlen(sentence);
  if (line.length + 3 > sizeof(line.bytes)) return;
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
  if (!xQueueSend(lines, &line, 0)) {
    xQueueReset(lines);
    xQueueSend(lines, &line, 0);
  }
}

void service() {
  if (restarting && millis() - savedMs >= 1500) ESP.restart();
}

bool resetPassword() {
  Preferences prefs;
  if (!prefs.begin("wifi", false)) return false;
  if (prefs.isKey("password") && !prefs.remove("password")) return false;
  prefs.end();
  ESP.restart();
  return true;
}
}  // namespace racechronoNmea
#endif
