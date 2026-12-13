// A stand-in for chips.cpp that records what the perform layer sends it, with the sample it was sent at.
#include "spy_chips.h"

std::vector<SpyEvent> spy;
static long samples;
static uint8_t nesFirst = 1, gbFirst = 5;

void spy_clear() { spy.clear(); }
long spy_now() { return samples; }

void chips_init(bool, uint8_t nes, uint8_t gb) { nesFirst = nes; gbFirst = gb; samples = 0; spy.clear(); }
void chips_midi(synth_src_t src, const uint8_t *b, int len) {
  if ((b[0] & 0xF0) == 0xB0 && len == 3 && b[1] == CHIPS_CC_NES_CHANNEL) nesFirst = b[2];
  if ((b[0] & 0xF0) == 0xB0 && len == 3 && b[1] == CHIPS_CC_GB_CHANNEL) gbFirst = b[2];
  spy.push_back({samples, SpyEvent::MIDI, (int)src, std::vector<uint8_t>(b, b + len)});
}
void chips_midi_reset(synth_src_t src) { spy.push_back({samples, SpyEvent::RESET, (int)src, {}}); }
void chips_knob(int k, int v) { spy.push_back({samples, SpyEvent::KNOB, k, {(uint8_t)(v >> 5)}}); }
void chips_all_notes_off(void) { spy.push_back({samples, SpyEvent::ALL_OFF, 0, {}}); }
void chips_default_cc(synth_src_t src, uint8_t ch, uint8_t cc) { spy.push_back({samples, SpyEvent::DEFAULT_CC, (int)src, {ch, cc}}); }
uint8_t chips_default_value(uint8_t, uint8_t cc) { return cc == 75 ? 64 : 0; }
void chips_channels(uint8_t *nes, uint8_t *gb) { *nes = nesFirst; *gb = gbFirst; }
void chips_render(int32_t *l, int32_t *r) { *l = *r = 0; samples++; }
