// Renders the Pico simulator's two event lists (The_SynthNES: tools/host_sim/main.cpp) through the
// ESP32-S3 engine and writes the raw samples to stdout; check.sh compares them.
#include <cstdio>
#include <cstring>
#include <vector>
#include "nes_synth.h"
#include "midi_parser.h"
static void out(const uint8_t *b, int n, void *) { synth_midi(SYNTH_SRC_TRS, b, n); }
int main(int argc, char **argv) {
  bool vol = argc > 1 && !strcmp(argv[1], "volume");
  synth_init(true);
  midi_parser_t p; midi_parser_init(&p, out, nullptr);
  struct E { int s; std::vector<uint8_t> b; };
  std::vector<E> ev = {{0,{0x92,45,100}},{40000,{0x82,45,0}},{48000,{0x93,40,127}},{60000,{0x83,40,0}},{62000,{0x93,60,127}},{74000,{0x83,60,0}},{76000,{0x90,72,100}},{76000,{0x92,48,100}},{76000,{0x93,38,90}}};
  if (vol) ev = {{0,{0xB0,75,127}},{0,{0x90,69,127}},{20000,{0xB0,7,64}},{40000,{0xB0,7,0}},{60000,{0xB0,7,127}},
                 {80000,{0xF0,0x7F,0x7F,0x04,0x01,0x00,0x40,0xF7}},{100000,{0xF8,0xF0,0x7F,0x00,0x04,0x01,0x7F,0x7F,0xF7}}};
  int total = vol ? 120000 : 110000;
  size_t ei = 0;
  std::vector<int32_t> buf;
  for (int n = 0; n < total; n++) {
    if (n % 48 == 0) {   // the Pico sim's loop() reads MIDI every 48 samples
      while (ei < ev.size() && ev[ei].s <= n) { for (auto b : ev[ei].b) midi_parser_byte(&p, b); midi_parser_flush(&p); ei++; }
    }
    buf.push_back(synth_render());
  }
  fwrite(buf.data(), 4, buf.size(), stdout);
}
