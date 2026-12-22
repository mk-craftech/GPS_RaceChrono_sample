#pragma once

namespace racechronoNmea {
bool begin();
void publish(const char* sentence);
void service();
bool resetPassword();
}  // namespace racechronoNmea
