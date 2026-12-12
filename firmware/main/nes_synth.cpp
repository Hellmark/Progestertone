/* The NES 2A03 sound engine. Everything from "audio side" to the mixer
 * is The_SynthNES's (its Pico sketch, firmware/The_SynthNES/The_SynthNES.ino)
 * unchanged, so the two versions sound the same: fix a sound bug in both.
 *
 *   Pulse 1 & 2 : 4 duty cycles, 4-bit volume + hardware envelope
 *   Triangle    : 32-step stepped triangle, no volume control (on/off only)
 *   Noise       : 15-bit LFSR, 16 rates, long ("hiss") and short ("metallic") modes
 * Plus real 11-bit timer pitch quantization, the NES nonlinear mixer, and
 * the console's output filters (HP 90 Hz, HP 440 Hz, LP 14 kHz).
 *
 * MIDI channels:
 *   duo mode on  : ch 1 -> both pulses (2-note poly)   off: ch 1 -> Pulse 1, ch 2 -> Pulse 2
 *   ch 3         : Triangle (mono, velocity ignored, like hardware)
 *   ch 4         : Noise. Notes 36-51 (C2-D#3) = long mode, rate 15 (lowest) .. 0 (highest)
 *                         Notes 52-67 (E3-G4)   = short mode, same order. Other notes wrap.
 * MIDI CCs (per channel):
 *   CC1 / CC77 vibrato depth   CC70 duty (4 steps)   CC75 decay (top = sustain)
 *   CC76 vibrato rate          CC120 / CC123 all notes off   Pitch bend +/-2 semitones
 *   CC7 volume of that channel's voice(s), 127 (full) at power-on
 * Master volume: the Universal SysEx message F0 7F <device> 04 01 <lsb> <msb> F7. */
#include "nes_synth.h"

#include <math.h>

#define SAMPLE_RATE     SYNTH_SAMPLE_RATE
#define OUTPUT_GAIN     1.4f    // full NES mix peaks around 0.63; this keeps it below clipping

static const float CPU_CLOCK = 1789773.0f;            // NTSC 2A03
static const float APU_CLOCK = CPU_CLOCK / 2.0f;      // pulse and noise timers tick at half CPU rate
static const float APU_CYCLES_PER_SAMPLE = APU_CLOCK / SAMPLE_RATE;
static const int   SAMPLES_PER_QUARTER_FRAME = SAMPLE_RATE / 240;   // 200
static const int   DECAY_SUSTAIN = 16;                // decay setting meaning "hold volume"

enum { V_PULSE1 = 0, V_PULSE2 = 1, V_TRI = 2, V_NOISE = 3, NUM_VOICES = 4 };
enum { T_PULSES = -1, T_ALL = -3, T_NONE = -2 };      // setter targets besides a single voice

// ------------------------------------------ shared control (MIDI task -> audio task)
struct VoiceCtl {
  volatile uint8_t  note;
  volatile uint8_t  velocity;
  volatile bool     gate;
  volatile uint32_t trigger;      // incremented on every note-on
  volatile float    bend;         // semitones
  volatile uint8_t  duty;         // 0..3 (pulses only)
  volatile uint8_t  decay;        // 0..15 envelope period, 16 = sustain (pulses + noise)
  volatile float    vibDepth;     // semitones (pulses + triangle)
  volatile float    vibRate;      // Hz
  volatile uint8_t  volume;       // CC7, 0..127
};
static VoiceCtl ctl[NUM_VOICES];
static volatile uint16_t masterVolume = 16383;   // Universal SysEx master volume, 0..16383

// ===================================================================== audio side
static const uint8_t DUTY_TABLE[4][8] = {
  {0, 1, 0, 0, 0, 0, 0, 0},   // 12.5 %
  {0, 1, 1, 0, 0, 0, 0, 0},   // 25 %
  {0, 1, 1, 1, 1, 0, 0, 0},   // 50 %
  {1, 0, 0, 1, 1, 1, 1, 1},   // 25 % negated (sounds like 75 %)
};

static const uint8_t TRI_TABLE[32] = {
  15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

// NTSC noise periods in CPU cycles; the timer runs on APU cycles, so these are halved at use
static const uint16_t NOISE_PERIODS[16] = {
  4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068
};

struct Envelope {
  bool    start = false;
  uint8_t divider = 0;
  uint8_t level = 0;
};

struct Pulse {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  note = 69;
  uint8_t  velLevel = 15;
  uint16_t period = 0;          // 11-bit timer reload value
  uint16_t timer = 0;
  uint8_t  seq = 0;
  Envelope env;
  float    vibPhase = 0.0f;
};

struct Triangle {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  note = 45;
  uint16_t period = 0;
  uint16_t timer = 0;
  uint8_t  seq = 0;
  float    vibPhase = 0.0f;
};

struct Noise {
  uint32_t lastTrigger = 0;
  bool     active = false;
  bool     shortMode = false;
  uint8_t  velLevel = 15;
  uint16_t period = 0;          // timer reload value, in APU cycles
  uint16_t timer = 0;
  uint16_t lfsr = 1;
  Envelope env;
};

static Pulse    pulse[2];
static Triangle tri;
static Noise    noise;

// divider = 16 for pulse, 32 for triangle
static uint16_t periodForPitch(float semisFromA4, float divider) {
  float freq = 440.0f * powf(2.0f, semisFromA4 / 12.0f);
  long p = lrintf(CPU_CLOCK / (divider * freq)) - 1;
  while (p > 2047) p = (p + 1) / 2 - 1;   // below hardware range: shift up an octave
  if (p < 0) p = 0;
  return (uint16_t)p;
}

static float vibratoSemis(int v, float phase) {
  return ctl[v].vibDepth * sinf(2.0f * (float)M_PI * phase);
}

static void updatePulsePitch(int v) {
  Pulse &p = pulse[v];
  p.period = periodForPitch((float)p.note - 69.0f + ctl[v].bend + vibratoSemis(v, p.vibPhase), 16.0f);
}

static void updateTrianglePitch() {
  tri.period = periodForPitch((float)tri.note - 69.0f + ctl[V_TRI].bend + vibratoSemis(V_TRI, tri.vibPhase), 32.0f);
}

static void clockEnvelope(Envelope &e, uint8_t decay) {
  uint8_t envPeriod = decay > 15 ? 15 : decay;
  if (e.start) {
    e.start = false;
    e.level = 15;
    e.divider = envPeriod;
  } else if (e.divider == 0) {
    e.divider = envPeriod;
    if (e.level > 0) e.level--;
  } else {
    e.divider--;
  }
}

static inline uint8_t envVolume(bool active, const Envelope &e, uint8_t velLevel, uint8_t decay) {
  if (!active) return 0;
  if (decay >= DECAY_SUSTAIN) return velLevel;
  return (uint8_t)((e.level * velLevel + 7) / 15);
}

static inline uint8_t velTo4bit(uint8_t vel) { return (uint8_t)((vel * 15 + 126) / 127); }

// volume controls follow the usual MIDI square law: half way is a quarter of the level (-12 dB)
static inline float volGain(uint8_t cc)        { float x = cc / 127.0f;   return x * x; }
static inline float masterGain(uint16_t vol)   { float x = vol / 16383.0f; return x * x; }

// NES nonlinear mixer (DMC = 0). Inputs are the 0..15 channel levels, here already scaled by CC7.
static inline float pulseMix(float p) { return p <= 0.0f ? 0.0f : 95.88f / (8128.0f / p + 100.0f); }
static inline float tndMix(float t, float n) {
  float d = t / 8227.0f + n / 12241.0f;
  return d <= 0.0f ? 0.0f : 159.79f / (1.0f / d + 100.0f);
}

static void pollNoteEvents() {
  for (int v = 0; v < 2; v++) {
    Pulse &p = pulse[v];
    uint32_t trig = ctl[v].trigger;
    if (trig != p.lastTrigger) {
      p.lastTrigger = trig;
      __sync_synchronize();
      p.note = ctl[v].note;
      p.velLevel = velTo4bit(ctl[v].velocity);
      p.active = true;
      p.env.start = true;
      p.seq = 0;                 // writing $4003 resets the sequencer: authentic click
      updatePulsePitch(v);
      p.timer = p.period;
    }
    if (!ctl[v].gate) p.active = false;
  }

  uint32_t trig = ctl[V_TRI].trigger;
  if (trig != tri.lastTrigger) {
    tri.lastTrigger = trig;
    __sync_synchronize();
    tri.note = ctl[V_TRI].note;
    tri.active = true;           // triangle keeps its phase between notes, like hardware
    updateTrianglePitch();
  }
  if (!ctl[V_TRI].gate) tri.active = false;   // sequencer halts and holds its level

  trig = ctl[V_NOISE].trigger;
  if (trig != noise.lastTrigger) {
    noise.lastTrigger = trig;
    __sync_synchronize();
    uint8_t slot = (uint8_t)((ctl[V_NOISE].note + 28) % 32);  // note 36 -> slot 0, wraps every 32
    noise.shortMode = slot >= 16;
    noise.period = NOISE_PERIODS[15 - (slot & 15)] / 2 - 1;              // higher note = faster; timer counts period + 1
    noise.velLevel = velTo4bit(ctl[V_NOISE].velocity);
    noise.active = true;
    noise.env.start = true;
  }
  if (!ctl[V_NOISE].gate) noise.active = false;
}

int32_t synth_render(void) {
  static float    cycleAcc = 0.0f;
  static int      qfCounter = 0;
  static int      qfIndex = 0;
  // output filter state
  static float hp1x = 0, hp1y = 0, hp2x = 0, hp2y = 0, lpY = 0;
  static const float dt = 1.0f / SAMPLE_RATE;
  static const float rcHp1 = 1.0f / (2.0f * (float)M_PI * 90.0f);
  static const float rcHp2 = 1.0f / (2.0f * (float)M_PI * 440.0f);
  static const float rcLp  = 1.0f / (2.0f * (float)M_PI * 14000.0f);
  static const float aHp1 = rcHp1 / (rcHp1 + dt);
  static const float aHp2 = rcHp2 / (rcHp2 + dt);
  static const float bLp  = dt / (rcLp + dt);

  pollNoteEvents();

  // ---- frame sequencer: envelopes at 240 Hz, pitch/vibrato at 60 Hz
  if (++qfCounter >= SAMPLES_PER_QUARTER_FRAME) {
    qfCounter = 0;
    for (int v = 0; v < 2; v++) clockEnvelope(pulse[v].env, ctl[v].decay);
    clockEnvelope(noise.env, ctl[V_NOISE].decay);
    if (++qfIndex >= 4) {
      qfIndex = 0;
      for (int v = 0; v < 2; v++) {
        pulse[v].vibPhase += ctl[v].vibRate / 60.0f;
        if (pulse[v].vibPhase >= 1.0f) pulse[v].vibPhase -= 1.0f;
        updatePulsePitch(v);
      }
      tri.vibPhase += ctl[V_TRI].vibRate / 60.0f;
      if (tri.vibPhase >= 1.0f) tri.vibPhase -= 1.0f;
      updateTrianglePitch();
    }
  }

  // ---- per-sample channel settings
  uint8_t pvol[2], duty[2];
  for (int v = 0; v < 2; v++) {
    duty[v] = ctl[v].duty & 3;
    pvol[v] = (pulse[v].period >= 8) ? envVolume(pulse[v].active, pulse[v].env, pulse[v].velLevel, ctl[v].decay) : 0;
  }
  uint8_t nvol = envVolume(noise.active, noise.env, noise.velLevel, ctl[V_NOISE].decay);
  bool triRun = tri.active && tri.period >= 2;   // ultrasonic periods are muted, as drivers do
  uint8_t noiseTap = noise.shortMode ? 6 : 1;

  // ---- mixer outputs for this sample's levels, worked out again only when a level changes
  static float pmix[4];            // [pulse 2 high << 1 | pulse 1 high]
  static float tmix[2][16];        // [noise high][triangle step]
  static float pKey[2] = {-1.0f, -1.0f}, tKey = -1.0f, nKey = -1.0f;
  float pl[2];
  for (int v = 0; v < 2; v++) pl[v] = pvol[v] * volGain(ctl[v].volume);
  if (pl[0] != pKey[0] || pl[1] != pKey[1]) {
    pKey[0] = pl[0]; pKey[1] = pl[1];
    pmix[0] = 0.0f; pmix[1] = pulseMix(pl[0]); pmix[2] = pulseMix(pl[1]); pmix[3] = pulseMix(pl[0] + pl[1]);
  }
  float tg = volGain(ctl[V_TRI].volume);
  float nl = nvol * volGain(ctl[V_NOISE].volume);
  if (tg != tKey || nl != nKey) {
    bool triChanged = tg != tKey;
    tKey = tg; nKey = nl;
    for (int t = 0; t < 16; t++) {
      if (triChanged) tmix[0][t] = tndMix(t * tg, 0.0f);
      tmix[1][t] = tndMix(t * tg, nl);
    }
  }

  // ---- run the APU cycle-by-cycle and average (box filter = cheap anti-aliasing)
  cycleAcc += APU_CYCLES_PER_SAMPLE;
  int cycles = (int)cycleAcc;
  cycleAcc -= cycles;

  float sum = 0.0f;
  for (int c = 0; c < cycles; c++) {
    // pulses (APU clock)
    uint8_t pbits = 0;
    for (int v = 0; v < 2; v++) {
      Pulse &p = pulse[v];
      if (p.timer == 0) { p.timer = p.period; p.seq = (p.seq + 1) & 7; }
      else p.timer--;
      if (DUTY_TABLE[duty[v]][p.seq]) pbits |= (uint8_t)(1 << v);
    }
    // triangle (CPU clock = twice per APU cycle)
    for (int k = 0; k < 2; k++) {
      if (tri.timer == 0) { tri.timer = tri.period; if (triRun) tri.seq = (tri.seq + 1) & 31; }
      else tri.timer--;
    }
    // noise (APU clock)
    if (noise.timer == 0) {
      noise.timer = noise.period;
      uint16_t fb = (noise.lfsr ^ (noise.lfsr >> noiseTap)) & 1;
      noise.lfsr = (noise.lfsr >> 1) | (fb << 14);
    } else noise.timer--;
    uint8_t nhigh = (noise.lfsr & 1) ^ 1;

    sum += pmix[pbits] + tmix[nhigh][TRI_TABLE[tri.seq]];
  }
  float x = sum / (float)cycles;

  // ---- NES output filters
  float y1 = aHp1 * (hp1y + x - hp1x);   hp1x = x;  hp1y = y1;
  float y2 = aHp2 * (hp2y + y1 - hp2x);  hp2x = y1; hp2y = y2;
  lpY += bLp * (y2 - lpY);

  float s = lpY * OUTPUT_GAIN * masterGain(masterVolume);
  if (s > 1.0f) s = 1.0f;
  if (s < -1.0f) s = -1.0f;
  return (int32_t)lrintf(s * 8388607.0f) * 256;   // 24 bits, left-aligned in the 32-bit frame
}

// =================================================================== control side
static bool duoMode = true;

// target: a voice index, T_PULSES (both pulses) or T_ALL (every voice)
#define FOR_TARGET(t, body) \
  do { int lo = (t) >= 0 ? (t) : 0; \
       int hi = (t) >= 0 ? (t) : ((t) == T_PULSES ? 1 : NUM_VOICES - 1); \
       for (int i = lo; i <= hi; i++) { body; } } while (0)

static void setDuty(int t, uint8_t d)   { FOR_TARGET(t, ctl[i].duty = d); }
static void setDecay(int t, uint8_t d)  { FOR_TARGET(t, ctl[i].decay = d); }
static void setVibRate(int t, float r)  { FOR_TARGET(t, ctl[i].vibRate = r); }
static void setVibDepth(int t, float d) { FOR_TARGET(t, ctl[i].vibDepth = d); }
static void setBend(int t, float b)     { FOR_TARGET(t, ctl[i].bend = b); }
static void setVolume(int t, uint8_t v) { FOR_TARGET(t, ctl[i].volume = v); }

// ---- voice allocation
static uint32_t voiceAge[2] = {0, 0};
static uint32_t ageCounter = 0;

static void voiceOn(int v, uint8_t note, uint8_t vel) {
  ctl[v].note = note;
  ctl[v].velocity = vel;
  ctl[v].gate = true;
  __sync_synchronize();
  ctl[v].trigger = ctl[v].trigger + 1;   // publish last
  if (v < 2) voiceAge[v] = ++ageCounter;
}

static void voiceOff(int v) { ctl[v].gate = false; }

// which voice (or group) a MIDI channel controls
static int targetVoice(uint8_t ch) {
  switch (ch) {
    case 0: return duoMode ? (int)T_PULSES : (int)V_PULSE1;
    case 1: return duoMode ? (int)T_NONE : (int)V_PULSE2;
    case 2: return V_TRI;
    case 3: return V_NOISE;
    default: return T_NONE;
  }
}

static void noteOn(uint8_t ch, uint8_t note, uint8_t vel) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  if (t == T_PULSES) {
    int v = -1;
    for (int i = 0; i < 2; i++) if (!ctl[i].gate) { v = i; break; }
    if (v < 0) v = (voiceAge[0] <= voiceAge[1]) ? 0 : 1;   // steal the oldest
    voiceOn(v, note, vel);
  } else {
    voiceOn(t, note, vel);
  }
}

static void noteOff(uint8_t ch, uint8_t note) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  int lo = (t == T_PULSES) ? 0 : t, hi = (t == T_PULSES) ? 1 : t;
  for (int i = lo; i <= hi; i++) if (ctl[i].gate && ctl[i].note == note) voiceOff(i);
}

static void controlChange(uint8_t ch, uint8_t cc, uint8_t val) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  switch (cc) {
    case 7:  setVolume(t, val); break;
    case 1:  case 77: setVibDepth(t, val / 127.0f); break;            // up to 1 semitone
    case 70: setDuty(t, val >> 5); break;
    case 75: setDecay(t, (uint8_t)((val * 17) >> 7)); break;          // 0..16
    case 76: setVibRate(t, val * (12.0f / 127.0f)); break;            // 0..12 Hz
    case 120: case 123: FOR_TARGET(t, voiceOff(i)); break;            // this channel only
  }
}

static void pitchBend(uint8_t ch, uint8_t lsb, uint8_t msb) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  int raw = ((int)msb << 7 | lsb) - 8192;
  setBend(t, raw * (2.0f / 8192.0f));
}

// ---- SysEx: only the Universal Real Time master volume, F0 7F <device, any> 04 01 <lsb> <msb> F7
struct Sysex {
  int8_t  len = -1;            // bytes after F0 so far; -1 = not in a SysEx; stops counting at 7
  uint8_t sx[6];
};
static Sysex sysex[SYNTH_SRC_COUNT];

static void sysexByte(Sysex &s, uint8_t b) {
  if (b == 0xF0) { s.len = 0; return; }
  if (s.len < 0) return;
  if (b == 0xF7) {
    if (s.len == 6 && s.sx[0] == 0x7F && s.sx[2] == 0x04 && s.sx[3] == 0x01)
      masterVolume = (uint16_t)(s.sx[4] | (s.sx[5] << 7));
    s.len = -1;
    return;
  }
  if (s.len < 6) s.sx[s.len] = b;
  if (s.len < 7) s.len++;
}

void synth_midi(synth_src_t src, const uint8_t *bytes, int len) {
  if (len <= 0 || src >= SYNTH_SRC_COUNT) return;
  uint8_t b0 = bytes[0];
  if (b0 >= 0xF8) return;                        // real time: clock, start, stop...
  Sysex &s = sysex[src];
  if (b0 == 0xF0 || (s.len >= 0 && (b0 < 0x80 || b0 == 0xF7))) {
    for (int i = 0; i < len; i++) sysexByte(s, bytes[i]);
    return;
  }
  s.len = -1;
  uint8_t type = b0 & 0xF0, ch = b0 & 0x0F;
  if (type < 0x80 || type == 0xF0) return;      // system common
  int needed = (type == 0xC0 || type == 0xD0) ? 2 : 3;
  if (len < needed) return;
  switch (type) {
    case 0x90: if (bytes[2]) noteOn(ch, bytes[1], bytes[2]); else noteOff(ch, bytes[1]); break;
    case 0x80: noteOff(ch, bytes[1]); break;
    case 0xB0: controlChange(ch, bytes[1], bytes[2]); break;
    case 0xE0: pitchBend(ch, bytes[1], bytes[2]); break;
  }
}

void synth_midi_reset(synth_src_t src) {
  if (src < SYNTH_SRC_COUNT) sysex[src].len = -1;
}

// ---- knobs: values arrive already smoothed and only when they have moved
void synth_knob(int knob, int value) {
  switch (knob) {
    case SYNTH_KNOB_DUTY:    setDuty(T_PULSES, (uint8_t)(value >> 10)); break;           // 4 zones
    case SYNTH_KNOB_DECAY:   setDecay(T_ALL, (uint8_t)((value * 17) >> 12)); break;      // 0..16
    case SYNTH_KNOB_VIBRATO: setVibRate(T_ALL, value * (12.0f / 4095.0f)); break;
  }
}

void synth_all_notes_off(void) { FOR_TARGET(T_ALL, voiceOff(i)); }

void synth_init(bool duo) {
  duoMode = duo;
  for (int v = 0; v < NUM_VOICES; v++) {
    ctl[v].gate = false; ctl[v].trigger = 0; ctl[v].bend = 0;
    ctl[v].duty = 2; ctl[v].decay = 8; ctl[v].vibDepth = 0; ctl[v].vibRate = 5; ctl[v].volume = 127;
  }
}
