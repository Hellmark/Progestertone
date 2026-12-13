/* The Game Boy (DMG) sound engine, written from the hardware's documented
 * behaviour (Pan Docs). Laid out like nes_synth.cpp, and played the same
 * way, so the two engines feel alike from a keyboard.
 *
 *   Pulse 1 & 2 : 4 duty cycles (12.5/25/50/75 %), 4-bit volume + envelope, 11-bit pitch.
 *                 Pitch sweep on both (the hardware has it on Pulse 1 only).
 *   Wave        : 32 4-bit samples; 8 built-in shapes; 100/50/25 % output level
 *   Noise       : 15-bit LFSR, 16 rates, long ("hiss") and short (7-bit, "metallic") modes
 * Each channel has a 4-bit DAC that is always on, so a silent channel sits at
 * full negative, and the console's DC-blocking capacitor (a high-pass near
 * 28 Hz) takes it out: notes starting and stopping thump a little, as on a
 * real Game Boy. Left/right panning per channel, as the hardware does.
 *
 * Timers run on the 4.194304 MHz master clock. Each sample, every channel's
 * output is averaged over exactly the clock cycles the sample covers (a box
 * filter, as the NES engine does), stepping from one timer event to the
 * next instead of cycle by cycle.
 *
 * MIDI channels (counted from the Game Boy engine's first channel):
 *   duo mode on  : ch 1 -> both pulses (2-note poly)   off: ch 1 -> Pulse 1, ch 2 -> Pulse 2
 *   ch 3         : Wave (mono). Velocity picks the output level: 100 %, 50 % or 25 %.
 *   ch 4         : Noise. Notes 36-51 (C2-D#3) = long mode, slowest .. fastest
 *                         Notes 52-67 (E3-G4)   = short mode, same order. Other notes wrap.
 * MIDI CCs (per channel), as the NES engine's, plus:
 *   CC70 duty (pulses, 4 steps) or shape (wave, 8 steps: triangle, saw, square,
 *        pulse 25 %, sine, organ, pulse 12.5 %, hollow)
 *   CC75 decay (8 steps, top = sustain; pulses + noise)
 *   CC78 sweep (pulses): 64 = off, below = pitch falls, above = rises, faster further out
 *   CC10 pan: left, both, right
 * Master volume: the same Universal SysEx message as the NES engine. */
#include "gb_synth.h"

#include <math.h>

#define SAMPLE_RATE SYNTH_SAMPLE_RATE
#define OUTPUT_GAIN 0.08f    // per channel: a full-volume A4 pulse comes out about as loud as the NES engine's

static const float GB_CLOCK = 4194304.0f;
static const float CYCLES_PER_SAMPLE = GB_CLOCK / SAMPLE_RATE;   // 87.38
static const uint32_t FRAME_RATE = 512;   // frame sequencer: sweep at 128 Hz, envelopes at 64 Hz
static const uint32_t PITCH_RATE = 60;    // bend and vibrato, as the NES engine
static const uint8_t DECAY_SUSTAIN = 7;   // decay setting meaning "hold volume"

enum { V_PULSE1 = 0, V_PULSE2 = 1, V_WAVE = 2, V_NOISE = 3, NUM_VOICES = 4 };
enum { T_PULSES = -1, T_ALL = -3, T_NONE = -2 };
enum { PAN_LEFT = 1, PAN_RIGHT = 2, PAN_BOTH = 3 };

// ------------------------------------------ shared control (MIDI task -> audio task)
struct VoiceCtl {
  volatile uint8_t  note;
  volatile uint8_t  velocity;
  volatile bool     gate;
  volatile uint32_t trigger;      // incremented on every note-on
  volatile float    bend;         // semitones
  volatile uint8_t  duty;         // pulses: 0..3; wave: shape 0..7
  volatile uint8_t  decay;        // 0..6 envelope speed, 7 = sustain (pulses + noise)
  volatile float    vibDepth;     // semitones (pulses + wave)
  volatile float    vibRate;      // Hz
  volatile uint8_t  volume;       // CC7, 0..127
  volatile uint8_t  pan;          // PAN_*
  volatile int8_t   sweep;        // -8..8: 0 off, negative falls, positive rises (pulses)
};
static VoiceCtl ctl[NUM_VOICES];
static volatile uint16_t masterVolume = 16383;

// ===================================================================== audio side
static const uint8_t DUTY_TABLE[4][8] = {
  {0, 0, 0, 0, 0, 0, 0, 1},   // 12.5 %
  {1, 0, 0, 0, 0, 0, 0, 1},   // 25 %
  {1, 0, 0, 0, 0, 1, 1, 1},   // 50 %
  {0, 1, 1, 1, 1, 1, 1, 0},   // 75 %
};

static uint8_t WAVES[8][32];   // filled in by gb_init

// Noise: LFSR clock periods in master clock cycles, slowest first. Each is one
// the hardware can make (divisor r, shift s: 16 r 2^s, or 8 2^s for r = 0),
// picked to step evenly from 64 Hz up to 524 kHz.
static const uint32_t NOISE_PERIODS[16] = {
  65536, 32768, 20480, 10240, 6144, 3072, 1792, 1024, 512, 320, 160, 96, 48, 32, 16, 8
};

// Sweep strengths, slowest first: (pace in 128 Hz ticks, shift)
static const uint8_t SWEEP_TABLE[8][2] = {
  {7, 7}, {5, 6}, {4, 5}, {3, 4}, {2, 3}, {1, 3}, {1, 2}, {1, 1}
};

struct Envelope {
  uint8_t level = 0;
  uint8_t timer = 0;
};

struct Pulse {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  initVol = 15;
  int      reg = 0;             // 11-bit frequency register, moved by the sweep
  uint32_t period = 4096;       // master clock cycles per duty step
  uint32_t timer = 4096;
  uint8_t  step = 0;
  Envelope env;
  float    vibPhase = 0.0f;
  uint8_t  sweepTimer = 0;
};

struct Wave {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  shift = 0;           // output level: 0 = 100 %, 1 = 50 %, 2 = 25 %
  int      reg = 0;
  uint32_t period = 2048;       // master clock cycles per sample of the wave
  uint32_t timer = 2048;
  uint8_t  pos = 0;
  float    vibPhase = 0.0f;
};

struct Noise {
  uint32_t lastTrigger = 0;
  bool     active = false;
  bool     shortMode = false;
  uint8_t  initVol = 15;
  uint32_t period = 1024;
  uint32_t timer = 1024;
  uint16_t lfsr = 0x7FFF;
  Envelope env;
};

static Pulse pulse[2];
static Wave  wave;
static Noise noise;

// DC blocker state, per side; set up by gb_init for the channels' resting level
static float hpLx, hpLy, hpRx, hpRy;
static float hpR;

// The 11-bit frequency register for a pitch. base: 131072 for the pulses
// (Hz = 131072 / (2048 - reg)), 65536 for the wave channel.
static int regForFreq(float freq, float base) {
  if (freq <= 0.0f) return 0;
  while (base / freq > 2048.0f) freq *= 2.0f;   // below hardware range: shift up an octave
  long x = lrintf(2048.0f - base / freq);
  if (x < 0) x = 0;
  if (x > 2047) x = 2047;
  return (int)x;
}

static inline float noteFreq(uint8_t note) { return 440.0f * powf(2.0f, ((float)note - 69.0f) / 12.0f); }

static float pitchMod(int v, float phase) {
  return powf(2.0f, (ctl[v].bend + ctl[v].vibDepth * sinf(2.0f * (float)M_PI * phase)) / 12.0f);
}

// Bend and vibrato move the pitch the register gives, and the result is
// quantized to a register value again, as a sound driver would do it.
static void updatePulsePitch(int v) {
  Pulse &p = pulse[v];
  int x = regForFreq(131072.0f / (float)(2048 - p.reg) * pitchMod(v, p.vibPhase), 131072.0f);
  p.period = 4u * (uint32_t)(2048 - x);
}

static void updateWavePitch() {
  int x = regForFreq(65536.0f / (float)(2048 - wave.reg) * pitchMod(V_WAVE, wave.vibPhase), 65536.0f);
  wave.period = 2u * (uint32_t)(2048 - x);
}

static void clockEnvelope(Envelope &e, uint8_t decay) {
  if (decay >= DECAY_SUSTAIN) return;          // hold: no envelope
  uint8_t period = (uint8_t)(decay + 1);       // 1..7 ticks of 64 Hz per step
  if (e.timer > period) e.timer = period;
  if (--e.timer == 0) {
    e.timer = period;
    if (e.level > 0) e.level--;
  }
}

static void clockSweep(int v) {
  Pulse &p = pulse[v];
  int8_t s = ctl[v].sweep;
  if (s == 0 || !p.active) { p.sweepTimer = 0; return; }
  int z = (s < 0 ? -s : s) - 1;
  if (++p.sweepTimer < SWEEP_TABLE[z][0]) return;
  p.sweepTimer = 0;
  int delta = p.reg >> SWEEP_TABLE[z][1];
  if (s > 0) {
    if (p.reg + delta > 2047) { p.active = false; return; }   // overflow silences the channel, as on hardware
    p.reg += delta;
  } else {
    p.reg -= delta;
  }
  updatePulsePitch(v);
}

static inline uint8_t velTo4bit(uint8_t vel) { return (uint8_t)((vel * 15 + 126) / 127); }
static inline float volGain(uint8_t cc)      { float x = cc / 127.0f;    return x * x; }
static inline float masterGain(uint16_t vol) { float x = vol / 16383.0f; return x * x; }

static void pollNoteEvents() {
  for (int v = 0; v < 2; v++) {
    Pulse &p = pulse[v];
    uint32_t trig = ctl[v].trigger;
    if (trig != p.lastTrigger) {
      p.lastTrigger = trig;
      __sync_synchronize();
      p.initVol = velTo4bit(ctl[v].velocity);
      p.env.level = p.initVol;
      p.env.timer = (uint8_t)(ctl[v].decay + 1);
      p.reg = regForFreq(noteFreq(ctl[v].note), 131072.0f);
      p.sweepTimer = 0;
      p.active = true;
      updatePulsePitch(v);
      p.timer = p.period;        // the duty position carries on: no reset, unlike the NES
    }
    if (!ctl[v].gate) p.active = false;
  }

  uint32_t trig = ctl[V_WAVE].trigger;
  if (trig != wave.lastTrigger) {
    wave.lastTrigger = trig;
    __sync_synchronize();
    uint8_t vel = ctl[V_WAVE].velocity;
    wave.shift = vel >= 85 ? 0 : (vel >= 43 ? 1 : 2);
    wave.reg = regForFreq(noteFreq(ctl[V_WAVE].note), 65536.0f);
    wave.pos = 0;                // a trigger starts the wave from the top
    wave.active = true;
    updateWavePitch();
    wave.timer = wave.period;
  }
  if (!ctl[V_WAVE].gate) wave.active = false;

  trig = ctl[V_NOISE].trigger;
  if (trig != noise.lastTrigger) {
    noise.lastTrigger = trig;
    __sync_synchronize();
    uint8_t slot = (uint8_t)((ctl[V_NOISE].note + 28) % 32);   // note 36 -> slot 0, wraps every 32
    noise.shortMode = slot >= 16;
    noise.period = NOISE_PERIODS[slot & 15];
    noise.timer = noise.period;
    noise.lfsr = 0x7FFF;         // a trigger fills the LFSR with ones
    noise.initVol = velTo4bit(ctl[V_NOISE].velocity);
    noise.env.level = noise.initVol;
    noise.env.timer = (uint8_t)(ctl[V_NOISE].decay + 1);
    noise.active = true;
  }
  if (!ctl[V_NOISE].gate) noise.active = false;
}

// ---- each channel's average output level (0..15) over the next `cycles` clock cycles
static float runPulse(Pulse &p, uint32_t cycles, const uint8_t *pattern) {
  uint8_t vol = p.active ? p.env.level : 0;
  if (vol == 0) return 0.0f;
  uint32_t rem = cycles, high = 0;
  while (p.timer <= rem) {
    if (pattern[p.step]) high += p.timer;
    rem -= p.timer;
    p.step = (p.step + 1) & 7;
    p.timer = p.period;
  }
  if (pattern[p.step]) high += rem;
  p.timer -= rem;
  return (float)(high * vol) / (float)cycles;
}

static float runWave(uint32_t cycles, const uint8_t *table) {
  if (!wave.active) return 0.0f;
  uint32_t rem = cycles, sum = 0;
  while (wave.timer <= rem) {
    sum += (uint32_t)(table[wave.pos] >> wave.shift) * wave.timer;
    rem -= wave.timer;
    wave.pos = (wave.pos + 1) & 31;
    wave.timer = wave.period;
  }
  sum += (uint32_t)(table[wave.pos] >> wave.shift) * rem;
  wave.timer -= rem;
  return (float)sum / (float)cycles;
}

static float runNoise(uint32_t cycles) {
  uint8_t vol = noise.active ? noise.env.level : 0;
  if (vol == 0) return 0.0f;
  uint32_t rem = cycles, high = 0;
  while (noise.timer <= rem) {
    if (!(noise.lfsr & 1)) high += noise.timer;   // the output is bit 0, inverted
    rem -= noise.timer;
    uint16_t fb = (noise.lfsr ^ (noise.lfsr >> 1)) & 1;
    noise.lfsr = (uint16_t)((noise.lfsr >> 1) | (fb << 14));
    if (noise.shortMode) noise.lfsr = (uint16_t)((noise.lfsr & ~(1u << 6)) | (fb << 6));
    noise.timer = noise.period;
  }
  if (!(noise.lfsr & 1)) high += rem;
  noise.timer -= rem;
  return (float)(high * vol) / (float)cycles;
}

void gb_render(float *left, float *right) {
  static float    cycleAcc = 0.0f;
  static uint32_t frameAcc = 0, pitchAcc = 0;
  static uint8_t  frameStep = 0;

  pollNoteEvents();

  // ---- frame sequencer (512 Hz): sweep on steps 2 and 6, envelopes on step 7
  frameAcc += FRAME_RATE;
  if (frameAcc >= SAMPLE_RATE) {
    frameAcc -= SAMPLE_RATE;
    frameStep = (frameStep + 1) & 7;
    if (frameStep == 2 || frameStep == 6) {
      clockSweep(0);
      clockSweep(1);
    }
    if (frameStep == 7) {
      for (int v = 0; v < 2; v++) clockEnvelope(pulse[v].env, ctl[v].decay);
      clockEnvelope(noise.env, ctl[V_NOISE].decay);
    }
  }
  // ---- bend and vibrato, 60 times a second
  pitchAcc += PITCH_RATE;
  if (pitchAcc >= SAMPLE_RATE) {
    pitchAcc -= SAMPLE_RATE;
    for (int v = 0; v < 2; v++) {
      pulse[v].vibPhase += ctl[v].vibRate / 60.0f;
      if (pulse[v].vibPhase >= 1.0f) pulse[v].vibPhase -= 1.0f;
      updatePulsePitch(v);
    }
    wave.vibPhase += ctl[V_WAVE].vibRate / 60.0f;
    if (wave.vibPhase >= 1.0f) wave.vibPhase -= 1.0f;
    updateWavePitch();
  }

  cycleAcc += CYCLES_PER_SAMPLE;
  uint32_t cycles = (uint32_t)cycleAcc;
  cycleAcc -= (float)cycles;

  float level[NUM_VOICES];
  level[V_PULSE1] = runPulse(pulse[0], cycles, DUTY_TABLE[ctl[V_PULSE1].duty & 3]);
  level[V_PULSE2] = runPulse(pulse[1], cycles, DUTY_TABLE[ctl[V_PULSE2].duty & 3]);
  level[V_WAVE]   = runWave(cycles, WAVES[ctl[V_WAVE].duty & 7]);
  level[V_NOISE]  = runNoise(cycles);

  // ---- DACs (0..15 -> -1..1, always on) and panning
  float l = 0.0f, r = 0.0f;
  for (int v = 0; v < NUM_VOICES; v++) {
    float dac = level[v] * volGain(ctl[v].volume) / 7.5f - 1.0f;
    uint8_t pan = ctl[v].pan;
    if (pan & PAN_LEFT) l += dac;
    if (pan & PAN_RIGHT) r += dac;
  }

  // ---- the DC-blocking capacitor
  float yl = l - hpLx + hpR * hpLy;  hpLx = l;  hpLy = yl;
  float yr = r - hpRx + hpR * hpRy;  hpRx = r;  hpRy = yr;

  float g = OUTPUT_GAIN * masterGain(masterVolume);
  *left = yl * g;
  *right = yr * g;
}

// =================================================================== control side
static bool duoMode = true;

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
static void setPan(int t, uint8_t p)    { FOR_TARGET(t, ctl[i].pan = p); }
static void setSweep(int t, int8_t s)   { FOR_TARGET(t, if (i < V_WAVE) ctl[i].sweep = s); }

// ---- voice allocation, as the NES engine's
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

static int targetVoice(uint8_t ch) {
  switch (ch) {
    case 0: return duoMode ? (int)T_PULSES : (int)V_PULSE1;
    case 1: return duoMode ? (int)T_NONE : (int)V_PULSE2;
    case 2: return V_WAVE;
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

// CC78: 64 (give or take 2) = off; further out = faster, in 8 steps each way
static int8_t sweepFromCC(uint8_t val) {
  int m = (int)val - 64;
  int a = m < 0 ? -m : m;
  if (a <= 2) return 0;
  if (a > 63) a = 63;
  int z = 1 + (a - 3) * 8 / 61;   // 1..8
  return (int8_t)(m < 0 ? -z : z);
}

static void controlChange(uint8_t ch, uint8_t cc, uint8_t val) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  switch (cc) {
    case 7:  setVolume(t, val); break;
    case 1:  case 77: setVibDepth(t, val / 127.0f); break;            // up to 1 semitone
    case 70: setDuty(t, t == V_WAVE ? (uint8_t)(val >> 4) : (uint8_t)(val >> 5)); break;
    case 75: setDecay(t, (uint8_t)(val >> 4)); break;                  // 0..7
    case 76: setVibRate(t, val * (12.0f / 127.0f)); break;            // 0..12 Hz
    case 78: setSweep(t, sweepFromCC(val)); break;
    case 10: setPan(t, val < 43 ? PAN_LEFT : (val > 84 ? PAN_RIGHT : PAN_BOTH)); break;
    case 120: case 123: FOR_TARGET(t, voiceOff(i)); break;            // this channel only
  }
}

static void pitchBend(uint8_t ch, uint8_t lsb, uint8_t msb) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  int raw = ((int)msb << 7 | lsb) - 8192;
  setBend(t, raw * (2.0f / 8192.0f));
}

// ---- SysEx: only the Universal Real Time master volume, as the NES engine
struct Sysex {
  int8_t  len = -1;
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

void gb_midi(synth_src_t src, const uint8_t *bytes, int len) {
  if (len <= 0 || src >= SYNTH_SRC_COUNT) return;
  uint8_t b0 = bytes[0];
  if (b0 >= 0xF8) return;
  Sysex &s = sysex[src];
  if (b0 == 0xF0 || (s.len >= 0 && (b0 < 0x80 || b0 == 0xF7))) {
    for (int i = 0; i < len; i++) sysexByte(s, bytes[i]);
    return;
  }
  s.len = -1;
  uint8_t type = b0 & 0xF0, ch = b0 & 0x0F;
  if (type < 0x80 || type == 0xF0) return;
  int needed = (type == 0xC0 || type == 0xD0) ? 2 : 3;
  if (len < needed) return;
  switch (type) {
    case 0x90: if (bytes[2]) noteOn(ch, bytes[1], bytes[2]); else noteOff(ch, bytes[1]); break;
    case 0x80: noteOff(ch, bytes[1]); break;
    case 0xB0: controlChange(ch, bytes[1], bytes[2]); break;
    case 0xE0: pitchBend(ch, bytes[1], bytes[2]); break;
  }
}

void gb_midi_reset(synth_src_t src) {
  if (src < SYNTH_SRC_COUNT) sysex[src].len = -1;
}

void gb_knob(int knob, int value) {
  switch (knob) {
    case SYNTH_KNOB_DUTY:    setDuty(T_PULSES, (uint8_t)(value >> 10)); break;   // 4 zones
    case SYNTH_KNOB_DECAY:   setDecay(T_ALL, (uint8_t)(value >> 9)); break;      // 0..7
    case SYNTH_KNOB_VIBRATO: setVibRate(T_ALL, value * (12.0f / 4095.0f)); break;
  }
}

void gb_all_notes_off(void) { FOR_TARGET(T_ALL, voiceOff(i)); }

// The built-in wave shapes, scaled to fill 0..15
static void makeWaves() {
  for (int w = 0; w < 8; w++) {
    float f[32], lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 32; i++) {
      float ph = i / 32.0f, a = 2.0f * (float)M_PI * ph;
      switch (w) {
        case 0: f[i] = ph < 0.5f ? ph : 1.0f - ph; break;                    // triangle
        case 1: f[i] = ph; break;                                             // saw
        case 2: f[i] = ph < 0.5f ? 1.0f : 0.0f; break;                        // square
        case 3: f[i] = ph < 0.25f ? 1.0f : 0.0f; break;                       // pulse 25 %
        case 4: f[i] = sinf(a); break;                                        // sine
        case 5: f[i] = sinf(a) + 0.5f * sinf(2 * a) + 0.25f * sinf(3 * a); break;   // organ
        case 6: f[i] = ph < 0.125f ? 1.0f : 0.0f; break;                      // pulse 12.5 %
        default: f[i] = sinf(a) + 0.6f * sinf(3 * a); break;                  // hollow
      }
      if (f[i] < lo) lo = f[i];
      if (f[i] > hi) hi = f[i];
    }
    for (int i = 0; i < 32; i++) WAVES[w][i] = (uint8_t)lrintf((f[i] - lo) / (hi - lo) * 15.0f);
  }
}

void gb_init(bool duo) {
  duoMode = duo;
  makeWaves();
  for (int v = 0; v < NUM_VOICES; v++) {
    ctl[v].gate = false; ctl[v].trigger = 0; ctl[v].bend = 0;
    ctl[v].duty = v == V_WAVE ? 0 : 2; ctl[v].decay = 1; ctl[v].vibDepth = 0; ctl[v].vibRate = 5;
    ctl[v].volume = 127; ctl[v].pan = PAN_BOTH; ctl[v].sweep = 0;
  }
  hpR = powf(0.999958f, CYCLES_PER_SAMPLE);    // the DMG's capacitor charge factor per clock cycle
  hpLx = hpRx = -(float)NUM_VOICES;            // every DAC resting at -1: start settled, no thump
  hpLy = hpRy = 0.0f;
}
