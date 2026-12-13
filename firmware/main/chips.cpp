#include "chips.h"

#include <math.h>
#include "gb_synth.h"

// first MIDI channel of each engine, 0-based; NONE = off
static const uint8_t NONE = 0xFF;
static volatile uint8_t nesBase = 0, gbBase = 4;

static uint8_t baseFromValue(uint8_t v) {
  if (v == 0) return NONE;
  if (v > CHIPS_MAX_CHANNEL) v = CHIPS_MAX_CHANNEL;
  return (uint8_t)(v - 1);
}

static uint8_t valueFromBase(uint8_t b) { return b == NONE ? 0 : (uint8_t)(b + 1); }

// A channel message moved down to the engine's own channels 0-3, if it is one of the engine's.
static bool forEngine(uint8_t base, const uint8_t *bytes, int len, uint8_t *out) {
  if (base == NONE) return false;
  uint8_t ch = bytes[0] & 0x0F;
  if (ch < base || ch > base + 3) return false;
  out[0] = (uint8_t)((bytes[0] & 0xF0) | (ch - base));
  for (int i = 1; i < len && i < 3; i++) out[i] = bytes[i];
  return true;
}

void chips_midi(synth_src_t src, const uint8_t *bytes, int len) {
  if (len <= 0) return;
  uint8_t b0 = bytes[0];
  if (b0 < 0x80 || b0 >= 0xF0) {       // SysEx pieces and system messages go to both engines as they are
    synth_midi(src, bytes, len);
    gb_midi(src, bytes, len);
    return;
  }
  if ((b0 & 0xF0) == 0xB0 && len >= 3 &&
      (bytes[1] == CHIPS_CC_NES_CHANNEL || bytes[1] == CHIPS_CC_GB_CHANNEL)) {
    uint8_t base = baseFromValue(bytes[2]);
    // the engines see a channel message, so any SysEx under way from this source ends, as it would anyway
    synth_midi_reset(src);
    gb_midi_reset(src);
    if (bytes[1] == CHIPS_CC_NES_CHANNEL) {
      if (base != nesBase) { synth_all_notes_off(); nesBase = base; }
    } else {
      if (base != gbBase) { gb_all_notes_off(); gbBase = base; }
    }
    return;
  }
  uint8_t moved[3];
  int n = len < 3 ? len : 3;
  if (forEngine(nesBase, bytes, n, moved)) synth_midi(src, moved, n);
  if (forEngine(gbBase, bytes, n, moved)) gb_midi(src, moved, n);
}

void chips_midi_reset(synth_src_t src) {
  synth_midi_reset(src);
  gb_midi_reset(src);
}

void chips_knob(int knob, int value) {
  synth_knob(knob, value);
  gb_knob(knob, value);
}

void chips_all_notes_off(void) {
  synth_all_notes_off();
  gb_all_notes_off();
}

// The CC values that give each engine's power-on settings (nes_synth's and gb_synth's init).
// Vibrato rate: 53 is 5.01 Hz, the nearest to the engines' 5.
static uint8_t commonDefault(uint8_t cc) { return cc == 1 ? 0 : cc == 76 ? 53 : cc == 10 || cc == 78 ? 64 : 127; }
static uint8_t nesDefault(uint8_t cc) { return cc == 70 ? 64 : cc == 75 ? 64 : commonDefault(cc); }   // duty 2, decay 8
static uint8_t gbDefault(uint8_t cc, uint8_t voice) {
  if (cc == 70) return voice == 2 ? 0 : 64;                                                // wave: shape 0; pulses: duty 2
  return cc == 75 ? 16 : commonDefault(cc);                                                // decay 1
}

void chips_default_cc(synth_src_t src, uint8_t channel, uint8_t cc) {
  if (cc != 1 && cc != 7 && cc != 10 && cc != 70 && cc != 75 && cc != 76 && cc != 78) return;
  if (nesBase != NONE && channel >= nesBase && channel <= nesBase + 3) {
    uint8_t m[3] = {(uint8_t)(0xB0 | (channel - nesBase)), cc, nesDefault(cc)};
    synth_midi(src, m, 3);
  }
  if (gbBase != NONE && channel >= gbBase && channel <= gbBase + 3) {
    uint8_t m[3] = {(uint8_t)(0xB0 | (channel - gbBase)), cc, gbDefault(cc, (uint8_t)(channel - gbBase))};
    gb_midi(src, m, 3);
  }
}

uint8_t chips_default_value(uint8_t channel, uint8_t cc) {
  if (nesBase != NONE && channel >= nesBase && channel <= nesBase + 3) return nesDefault(cc);
  if (gbBase != NONE && channel >= gbBase && channel <= gbBase + 3) return gbDefault(cc, (uint8_t)(channel - gbBase));
  return 0;
}

void chips_channels(uint8_t *nes_channel, uint8_t *gb_channel) {
  *nes_channel = valueFromBase(nesBase);
  *gb_channel = valueFromBase(gbBase);
}

void chips_init(bool duo, uint8_t nes_channel, uint8_t gb_channel) {
  synth_init(duo);
  gb_init(duo);
  nesBase = baseFromValue(nes_channel);
  gbBase = baseFromValue(gb_channel);
}

// Both engines always run: one that is off gets no notes, so it falls
// silent the way it would anyway, with no click. The NES engine's samples
// pass through untouched (so it sounds exactly as on its own, and as
// The_SynthNES), in the middle; the Game Boy engine is added on top, and the
// sum is clipped.
static inline int32_t mix(int32_t nes, float gb) {
  const int64_t top = 8388607LL * 256;
  int64_t s = (int64_t)nes + (int64_t)lrintf(gb * 8388607.0f) * 256;
  if (s > top) s = top;
  if (s < -top) s = -top;
  return (int32_t)s;
}

void chips_render(int32_t *left, int32_t *right) {
  int32_t nes = synth_render();
  float gl, gr;
  gb_render(&gl, &gr);
  *left = mix(nes, gl);
  *right = mix(nes, gr);
}
