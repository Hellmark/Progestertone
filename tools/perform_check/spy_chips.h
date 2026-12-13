#pragma once
#include <vector>
#include "chips.h"

struct SpyEvent {
  long at;
  enum Kind { MIDI, RESET, KNOB, ALL_OFF, DEFAULT_CC } kind;
  int src;                     // or the knob
  std::vector<uint8_t> b;      // MIDI bytes; DEFAULT_CC: channel, cc; KNOB: value >> 5
};
extern std::vector<SpyEvent> spy;
void spy_clear();
long spy_now();
