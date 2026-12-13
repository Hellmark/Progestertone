/* The player's layer above the chips: arpeggiator, chords, scale, sustain
 * pedal and instruments. See perform.h for the MIDI map.
 *
 * Everything here runs in the audio task, one sample at a time: the control
 * calls only put messages on a queue (one writer, one reader, no locks), and
 * perform_render takes them off before each sample. So an arpeggio step or a
 * macro frame lands on an exact sample, and the engines are only ever
 * touched from one task.
 *
 * The engines are played with MIDI only. Notes, CCs and bends the player
 * sends go on with the source they came from; the ones made here (arpeggio
 * steps, macro values) go as SYNTH_SRC_SELF, so they never cut into a SysEx
 * arriving from a real port. */
#include "perform.h"

#include <math.h>
#include <string.h>

static const uint32_t SR = SYNTH_SAMPLE_RATE;
static const uint32_t FRAME = SR / 60;               // a frame, as the chips' drivers ran: 800 samples
static const int PPQN = 24;                          // MIDI clocks a quarter note
static const uint32_t CLOCK_TIMEOUT = SR / 4;        // MIDI clock counts as running while ticks come this close
static const int CHANNELS = 16;
static const int MAX_KEYS = 16;
static const int MAX_POOL = 64;                      // arpeggio notes before up-and-down doubles them
static const int MAX_PITCH = 128;                    // pitch macro limit, 1/32 semitones (4 semitones)
static const synth_src_t SELF = SYNTH_SRC_SELF;

// ================================================================== queue
enum { Q_MIDI, Q_RESET, Q_KNOB, Q_ALL_OFF };
struct Msg {
  uint8_t kind, src, len, b[3];
  uint16_t value;
};
static const uint32_t QLEN = 256;
static Msg queue[QLEN];
static volatile uint32_t qHead, qTail;   // head: written by the control side; tail: by the audio side

static bool push(const Msg &m) {
  uint32_t h = qHead;
  if (h - qTail >= QLEN) return false;
  queue[h % QLEN] = m;
  __sync_synchronize();                  // the message is in place before the head moves past it
  qHead = h + 1;
  return true;
}

// ================================================================== tables
enum { ARP_OFF, ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_RANDOM, ARP_PLAYED, NUM_ARP_MODES };

struct Rate { uint8_t clocks, frames; };   // one of the two is 0
static const Rate RATES[] = {
  {24, 0}, {12, 0}, {8, 0}, {6, 0}, {4, 0}, {3, 0},   // 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32
  {0, 4}, {0, 3}, {0, 2}, {0, 1},                     // 15, 20, 30, 60 Hz
};
static const int NUM_RATES = sizeof RATES / sizeof RATES[0];
static const uint8_t DEFAULT_RATE = 3;                // 1/16
static const Rate CHIP_CHORD = {0, 1};                // a chord with the arpeggiator off

enum { CHORD_OFF = 0, CHORD_SCALE_TRIAD = 12, CHORD_SCALE_7TH = 13, NUM_CHORDS = 14 };
static const int8_t CHORDS[NUM_CHORDS][5] = {          // semitones up from the key, ended by -1
  {-1}, {0, 4, 7, -1}, {0, 3, 7, -1}, {0, 4, 7, 10, -1}, {0, 4, 7, 11, -1}, {0, 3, 7, 10, -1},
  {0, 2, 7, -1}, {0, 5, 7, -1}, {0, 3, 6, -1}, {0, 4, 8, -1}, {0, 7, 12, -1}, {0, 12, -1},
  {-1}, {-1},                                          // scale triad and 7th: from the scale
};

static const int8_t SCALES[][8] = {                    // pitch classes up from the root, ended by -1
  {-1},                                                // off
  {0, 2, 4, 5, 7, 9, 11, -1},                          // major
  {0, 2, 3, 5, 7, 8, 10, -1},                          // minor
  {0, 2, 3, 5, 7, 8, 11, -1},                          // harmonic minor
  {0, 2, 3, 5, 7, 9, 10, -1},                          // dorian
  {0, 1, 3, 5, 7, 8, 10, -1},                          // phrygian
  {0, 2, 4, 6, 7, 9, 11, -1},                          // lydian
  {0, 2, 4, 5, 7, 9, 10, -1},                          // mixolydian
  {0, 2, 4, 7, 9, -1},                                 // major pentatonic
  {0, 3, 5, 7, 10, -1},                                // minor pentatonic
  {0, 3, 5, 6, 7, 10, -1},                             // blues
};
static const int NUM_SCALES = sizeof SCALES / sizeof SCALES[0];

// ---- instruments: FamiTracker-style macros, one value a frame
// A macro holds its last value, or goes back to its loop point. With a
// release point it waits there (or loops up to it) while the key is down,
// and carries on past it once the key is let go. An instrument whose volume
// macro has a release point keeps the note sounding until that macro ends.
struct Macro {
  const int8_t *v;
  uint8_t len;
  int8_t loop, release;   // -1: none
};
enum { M_VOL, M_DUTY, M_ARP, M_PITCH, NUM_MACROS };
struct Instrument {
  const char *name;
  Macro m[NUM_MACROS];    // volume 0-15; duty as a CC70 value; arpeggio in semitones; pitch in 1/32 semitones, added up
};
#define MACRO(a, loop, rel) {a, (uint8_t)sizeof(a), loop, rel}
#define NONE_M {nullptr, 0, -1, -1}

static const int8_t PLUCK_V[] = {15, 14, 12, 10, 9, 8, 7, 6, 6, 5, 5, 4, 3, 2, 1, 0};
static const int8_t SOFT_V[]  = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                                 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
static const int8_t PWM_D[]   = {0, 0, 0, 0, 32, 32, 32, 32, 64, 64, 64, 64, 32, 32, 32, 32};
static const int8_t BLIP_A[]  = {12, 12, 0};
static const int8_t VIB_P[]   = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                 3, 3, 3, 3, -3, -3, -3, -3, -3, -3, -3, -3, 3, 3, 3, 3};
static const int8_t RISE_P[]  = {-64, 8, 8, 8, 8, 8, 8, 8, 8};
static const int8_t TREM_V[]  = {15, 14, 12, 10, 12, 14, 10, 7, 4, 2, 0};
static const int8_t SHAPE_D[] = {0, 0, 0, 0, 16, 16, 16, 16, 32, 32, 32, 32, 48, 48, 48, 48,
                                 64, 64, 64, 64, 80, 80, 80, 80, 96, 96, 96, 96, 112, 112, 112, 112};

static const Instrument INSTRUMENTS[PERFORM_INSTRUMENTS] = {
  {"None",    {NONE_M, NONE_M, NONE_M, NONE_M}},
  {"Pluck",   {MACRO(PLUCK_V, -1, 11), NONE_M, NONE_M, NONE_M}},          // falls to a quarter, fades when let go
  {"Soft",    {MACRO(SOFT_V, -1, 14), NONE_M, NONE_M, NONE_M}},           // swells in, fades out
  {"PWM",     {NONE_M, MACRO(PWM_D, 0, -1), NONE_M, NONE_M}},             // duty swept back and forth
  {"Blip",    {MACRO(PLUCK_V, -1, 11), NONE_M, MACRO(BLIP_A, -1, -1), NONE_M}},   // an octave up for two frames
  {"Vibrato", {NONE_M, NONE_M, NONE_M, MACRO(VIB_P, 20, -1)}},            // vibrato after a third of a second
  {"Rise",    {NONE_M, NONE_M, NONE_M, MACRO(RISE_P, -1, -1)}},           // slides up two semitones into the note
  {"Tremolo", {MACRO(TREM_V, 0, 5), NONE_M, NONE_M, NONE_M}},
  {"Shapes",  {NONE_M, MACRO(SHAPE_D, 0, -1), NONE_M, NONE_M}},           // wave: all eight shapes; pulses: all four duties
};

static float volScale[16];   // macro volume 0-15 as a CC7 factor: the engines square CC7, so the square root

// ================================================================== state
struct Key { uint8_t note, vel; bool down; };          // down = false: held by the sustain pedal
struct Sound { uint8_t key, base, vel, out; };         // a key sounding as itself: base after the scale, out as sent

struct Chan {
  Key keys[MAX_KEYS];      // oldest first
  uint8_t nKeys;
  bool pedal;
  uint8_t arpMode, rate, octaves, chord, program;
  // the player's own settings for what instruments take over; user70/75 -1 = never set (the engines' own)
  uint8_t user7;
  int16_t user70, user75;
  uint16_t userBend;
  Sound sounds[MAX_KEYS];
  uint8_t nSounds;
  // arpeggiator
  bool arpOn, arpSounding, skipGrid;
  uint32_t arpPos;
  uint8_t arpNote, arpVel, arpOut, framesLeft;
  uint64_t gateOff;        // 0: none
  // instrument
  uint8_t pos[NUM_MACROS];
  bool released, releasing;
  int16_t pitch;
  int8_t arpOffset;
  int16_t sent7, sent70;
  int32_t sentBend;
  uint64_t frameAt;
};
static Chan chans[CHANNELS];

static uint64_t now;                     // samples since start
static uint8_t scaleSel, root;
static uint16_t scaleBits;
static double samplesPerClock;           // internal clock, and the last measured external one
static double nextClock;
static uint64_t lastExtClock;
static bool extClockSeen;
static int64_t clockCount;               // clocks since the grid started; -1 after Start, so the next is the downbeat
static uint32_t rng = 0x2A03C0DEu;

static uint32_t random32() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static uint8_t zone(uint8_t val, int zones) { return (uint8_t)(val * zones / 128); }
static uint8_t clampNote(int n) { return (uint8_t)(n < 0 ? 0 : n > 127 ? 127 : n); }
static const Instrument &instrument(const Chan &c) { return INSTRUMENTS[c.program]; }
static bool hasVolRelease(const Chan &c) { const Macro &m = instrument(c).m[M_VOL]; return m.len && m.release >= 0; }
static bool externalClock() { return extClockSeen && now - lastExtClock < CLOCK_TIMEOUT; }

// ---- out to the chips
static void send3(synth_src_t src, uint8_t a, uint8_t b, uint8_t c) {
  uint8_t m[3] = {a, b, c};
  chips_midi(src, m, 3);
}
static void noteOn(synth_src_t src, int ch, uint8_t note, uint8_t vel) { send3(src, (uint8_t)(0x90 | ch), note, vel); }
static void noteOff(synth_src_t src, int ch, uint8_t note) { send3(src, (uint8_t)(0x80 | ch), note, 0); }
static void cc(synth_src_t src, int ch, uint8_t num, uint8_t val) { send3(src, (uint8_t)(0xB0 | ch), num, val); }
static void bend(synth_src_t src, int ch, int value) { send3(src, (uint8_t)(0xE0 | ch), (uint8_t)(value & 0x7F), (uint8_t)(value >> 7)); }

// Which channels are noise: they keep their notes out of the scale (a note is a noise rate there)
static bool isNoise(int ch) {
  uint8_t n, g;
  chips_channels(&n, &g);
  return (n && ch == n + 2) || (g && ch == g + 2);
}

// ================================================================== scale and chords
static bool inScale(uint16_t bits, int note) { return bits >> (((note - root) % 12 + 12) % 12) & 1; }

static uint8_t snap(int ch, uint8_t note) {
  if (!scaleSel || isNoise(ch) || inScale(scaleBits, note)) return note;
  for (int d = 1; d < 12; d++) {                       // the nearest scale note; a tie goes down
    if (note - d >= 0 && inScale(scaleBits, note - d)) return (uint8_t)(note - d);
    if (note + d <= 127 && inScale(scaleBits, note + d)) return (uint8_t)(note + d);
  }
  return note;
}

static uint16_t bitsOf(int scale) {
  uint16_t b = 0;
  for (int i = 0; i < 8 && SCALES[scale][i] >= 0; i++) b |= (uint16_t)(1 << SCALES[scale][i]);
  return b;
}

// The chord on a key, lowest first. Scale chords stack every other scale
// note (major, on the root, with no scale chosen).
static int chordOf(const Chan &c, uint8_t base, uint8_t *out) {
  int n = 0;
  out[n++] = base;
  if (c.chord == CHORD_SCALE_TRIAD || c.chord == CHORD_SCALE_7TH) {
    uint16_t bits = scaleSel ? scaleBits : bitsOf(1);
    int x = base, want = c.chord == CHORD_SCALE_7TH ? 3 : 2;
    for (int k = 0; k < 2 * want && x < 127;) {
      x++;
      if (inScale(bits, x) && ++k % 2 == 0) out[n++] = (uint8_t)x;
    }
  } else if (c.chord != CHORD_OFF) {
    for (int i = 1; CHORDS[c.chord][i] >= 0; i++)
      if (base + CHORDS[c.chord][i] <= 127) out[n++] = (uint8_t)(base + CHORDS[c.chord][i]);
  }
  return n;
}

// ================================================================== instruments
static void applyMacros(int ch);

static int8_t valueAt(const Macro &m, uint8_t pos) { return m.len ? m.v[pos] : 0; }

// Moves a macro on a frame; returns whether it stepped (a held value doesn't)
static bool advance(const Macro &m, uint8_t &pos, bool released) {
  if (!m.len) return false;
  int next;
  if (!released && m.release >= 0 && pos == m.release) next = (m.loop >= 0 && m.loop <= m.release) ? m.loop : -1;
  else if (pos + 1 < m.len) next = pos + 1;
  else next = (m.loop >= 0 && (m.release < 0 || m.loop > m.release)) ? m.loop : -1;
  if (next < 0) return false;
  pos = (uint8_t)next;
  return true;
}

static bool volumeEnded(const Chan &c) {
  const Macro &m = instrument(c).m[M_VOL];
  return c.released && c.pos[M_VOL] == m.len - 1 && !(m.loop >= 0 && m.loop > m.release);
}

static void addPitch(Chan &c, int8_t v) {
  int p = c.pitch + v;
  c.pitch = (int16_t)(p < -MAX_PITCH ? -MAX_PITCH : p > MAX_PITCH ? MAX_PITCH : p);
}

static void restartMacros(int ch) {
  Chan &c = chans[ch];
  if (!c.program) return;
  memset(c.pos, 0, sizeof c.pos);
  c.released = c.releasing = false;
  c.pitch = 0;
  addPitch(c, valueAt(instrument(c).m[M_PITCH], 0));
  c.frameAt = now + FRAME;
  applyMacros(ch);
}

// The key is let go: each macro with a release point goes on past it
static void releaseMacros(int ch) {
  Chan &c = chans[ch];
  c.released = c.releasing = true;
  for (int k = 0; k < NUM_MACROS; k++) {
    const Macro &m = instrument(c).m[k];
    if (m.len && m.release >= 0 && m.release + 1 < m.len) {
      c.pos[k] = (uint8_t)(m.release + 1);
      if (k == M_PITCH) addPitch(c, m.v[c.pos[k]]);
    }
  }
  applyMacros(ch);
}

static bool outInUse(const Chan &c, uint8_t out) {
  for (int i = 0; i < c.nSounds; i++) if (c.sounds[i].out == out) return true;
  return c.arpSounding && c.arpOut == out;
}

// Every sounding note on its new pitch, after the arpeggio macro moved
static void retune(int ch) {
  Chan &c = chans[ch];
  for (int i = 0; i < c.nSounds; i++) {
    Sound &s = c.sounds[i];
    uint8_t old = s.out, to = clampNote(s.base + c.arpOffset);
    if (to == old) continue;
    s.out = to;
    if (!outInUse(c, old)) noteOff(SELF, ch, old);
    noteOn(SELF, ch, to, s.vel);
  }
  if (c.arpSounding) {
    uint8_t old = c.arpOut, to = clampNote(c.arpNote + c.arpOffset);
    if (to != old) {
      noteOff(SELF, ch, old);
      c.arpOut = to;
      noteOn(SELF, ch, to, c.arpVel);
    }
  }
}

static void applyMacros(int ch) {
  Chan &c = chans[ch];
  const Instrument &in = instrument(c);
  if (in.m[M_VOL].len) {
    int v = (int)lrintf(c.user7 * volScale[in.m[M_VOL].v[c.pos[M_VOL]]]);
    if (v != c.sent7) { cc(SELF, ch, 7, (uint8_t)v); c.sent7 = (int16_t)v; }
  }
  if (in.m[M_DUTY].len) {
    int v = in.m[M_DUTY].v[c.pos[M_DUTY]];
    if (v != c.sent70) { cc(SELF, ch, 70, (uint8_t)v); c.sent70 = (int16_t)v; }
  }
  if (in.m[M_PITCH].len) {
    int b = c.userBend + c.pitch * 128;                // 1/32 semitone in a +/-2 semitone bend
    b = b < 0 ? 0 : b > 16383 ? 16383 : b;
    if (b != c.sentBend) { bend(SELF, ch, b); c.sentBend = b; }
  }
  int8_t off = valueAt(in.m[M_ARP], c.pos[M_ARP]);
  if (off != c.arpOffset) { c.arpOffset = off; retune(ch); }
}

// A setting an instrument had taken over goes back to the player's
static void restoreCC(int ch, uint8_t num, int16_t user) {
  if (user >= 0) cc(SELF, ch, num, (uint8_t)user);
  else chips_default_cc(SELF, (uint8_t)ch, num);
}

// What an instrument holds while it is chosen: the hardware envelope at
// sustain under a volume macro (the macro is the envelope), and its duty
static void holdInstrument(int ch) {
  Chan &c = chans[ch];
  if (instrument(c).m[M_VOL].len) cc(SELF, ch, 75, 127);
  c.sent7 = c.sent70 = -1;
  c.sentBend = -1;
  applyMacros(ch);
}

static void setProgram(int ch, uint8_t program) {
  Chan &c = chans[ch];
  if (program >= PERFORM_INSTRUMENTS) program = 0;
  if (program == c.program) return;
  const Instrument &was = instrument(c), &to = INSTRUMENTS[program];
  c.program = program;
  if (was.m[M_VOL].len && !to.m[M_VOL].len) { cc(SELF, ch, 7, c.user7); restoreCC(ch, 75, c.user75); }
  if (was.m[M_DUTY].len && !to.m[M_DUTY].len) restoreCC(ch, 70, c.user70);
  if (was.m[M_PITCH].len && !to.m[M_PITCH].len) bend(SELF, ch, c.userBend);
  memset(c.pos, 0, sizeof c.pos);
  c.released = c.releasing = false;
  c.pitch = 0;
  if (program) {
    c.pitch = valueAt(to.m[M_PITCH], 0);
    c.frameAt = now + FRAME;
    holdInstrument(ch);
  } else if (c.arpOffset) {
    c.arpOffset = 0;
    retune(ch);
  }
}

// ================================================================== keys sounding as themselves
static void dropSound(synth_src_t src, int ch, int i) {
  Chan &c = chans[ch];
  uint8_t out = c.sounds[i].out;
  memmove(&c.sounds[i], &c.sounds[i + 1], (size_t)(c.nSounds - i - 1) * sizeof(Sound));
  c.nSounds--;
  if (!outInUse(c, out)) noteOff(src, ch, out);
}

static void dropAllSounds(synth_src_t src, int ch) {
  while (chans[ch].nSounds) dropSound(src, ch, chans[ch].nSounds - 1);
}

static void startSound(synth_src_t src, int ch, uint8_t key, uint8_t vel) {
  Chan &c = chans[ch];
  if (c.releasing) dropAllSounds(SELF, ch);            // the last note's release tail gives way
  restartMacros(ch);
  uint8_t base = snap(ch, key), out = clampNote(base + c.arpOffset);
  if (c.nSounds < MAX_KEYS) c.sounds[c.nSounds++] = {key, base, vel, out};
  noteOn(src, ch, out, vel);
}

// ================================================================== arpeggiator
static bool arpWanted(const Chan &c) { return c.arpMode != ARP_OFF || c.chord != CHORD_OFF; }
static Rate rateOf(const Chan &c) { return c.arpMode != ARP_OFF ? RATES[c.rate] : CHIP_CHORD; }

struct PoolNote { uint8_t note, vel; };

// This step's run of notes, in the order the mode plays them
static int pattern(int ch, PoolNote *p) {
  const Chan &c = chans[ch];
  int octaves = c.arpMode != ARP_OFF ? c.octaves : 1;
  int mode = c.arpMode != ARP_OFF ? (int)c.arpMode : (int)ARP_UP;
  PoolNote played[MAX_POOL] = {};
  int n = 0;
  for (int o = 0; o < octaves; o++) {
    for (int k = 0; k < c.nKeys; k++) {
      uint8_t notes[5];
      int cn = chordOf(c, snap(ch, c.keys[k].note), notes);
      for (int i = 0; i < cn && n < MAX_POOL; i++)
        if (notes[i] + 12 * o <= 127) played[n++] = {(uint8_t)(notes[i] + 12 * o), c.keys[k].vel};
    }
  }
  if (mode == ARP_PLAYED) { memcpy(p, played, n * sizeof(PoolNote)); return n; }
  // sorted low to high, each note once
  int m = 0;
  for (int i = 0; i < n; i++) {
    int j = 0;
    while (j < m && p[j].note < played[i].note) j++;
    if (j < m && p[j].note == played[i].note) continue;
    memmove(&p[j + 1], &p[j], (size_t)(m - j) * sizeof(PoolNote));
    p[j] = played[i];
    m++;
  }
  if (mode == ARP_DOWN) {
    for (int i = 0; i < m / 2; i++) { PoolNote t = p[i]; p[i] = p[m - 1 - i]; p[m - 1 - i] = t; }
  } else if (mode == ARP_UPDOWN) {
    for (int i = m - 2; i >= 1; i--) p[m + (m - 2 - i)] = p[i];   // back down, without playing the ends twice
    if (m > 2) m += m - 2;
  }
  return m;
}

static void arpNoteOff(int ch) {
  Chan &c = chans[ch];
  if (!c.arpSounding) return;
  c.arpSounding = false;
  if (!outInUse(c, c.arpOut)) noteOff(SELF, ch, c.arpOut);
}

static void stopArp(int ch, bool letRing);

// The next note. attack: a new note, so the instrument starts again; tied
// steps (frame rates) only move the pitch on.
static void arpStep(int ch, bool attack) {
  Chan &c = chans[ch];
  PoolNote p[2 * MAX_POOL];
  int n = pattern(ch, p);
  if (!n) { stopArp(ch, true); return; }
  int i = c.arpPos % n;
  if (c.arpMode == ARP_RANDOM) {
    i = (int)(random32() % n);
    if (n > 1 && p[i].note == c.arpNote) i = (i + 1) % n;   // never the same note twice running
  }
  c.arpPos++;
  arpNoteOff(ch);
  if (attack) restartMacros(ch);
  c.releasing = false;
  c.arpNote = p[i].note;
  c.arpVel = p[i].vel;
  c.arpOut = clampNote(c.arpNote + c.arpOffset);
  noteOn(SELF, ch, c.arpOut, c.arpVel);
  c.arpSounding = true;
  Rate r = rateOf(c);
  c.gateOff = r.clocks ? now + (uint64_t)(samplesPerClock * r.clocks * 3 / 4) : 0;   // tempo steps sound 3/4 of the step
  if (!c.gateOff) c.framesLeft = r.frames;
}

static bool otherTempoArp(int ch) {
  for (int i = 0; i < CHANNELS; i++)
    if (i != ch && chans[i].arpOn && rateOf(chans[i]).clocks) return true;
  return false;
}

// Where the arpeggio sits on the clock: steps at tempo rates fall on the
// grid of clocks. The first note plays at once; if the grid's next step is
// less than half a step away, that one is left out.
static void placeOnGrid(int ch) {
  Chan &c = chans[ch];
  Rate r = rateOf(c);
  c.skipGrid = false;
  if (!r.clocks) { c.framesLeft = r.frames; c.frameAt = now + FRAME; return; }
  if (!externalClock() && !otherTempoArp(ch)) {        // alone on the internal clock: it starts on this note
    clockCount = 0;
    nextClock = (double)now + samplesPerClock;
    return;
  }
  int64_t into = ((clockCount % r.clocks) + r.clocks) % r.clocks;
  c.skipGrid = (r.clocks - into) * 2 < r.clocks;
}

static void startArp(int ch) {
  Chan &c = chans[ch];
  dropAllSounds(SELF, ch);
  c.arpOn = true;
  c.arpPos = 0;
  placeOnGrid(ch);
  arpStep(ch, true);
}

// letRing: an instrument with a release tail plays it out
static void stopArp(int ch, bool letRing) {
  Chan &c = chans[ch];
  c.arpOn = false;
  c.gateOff = 0;
  if (letRing && c.arpSounding && hasVolRelease(c)) releaseMacros(ch);
  else arpNoteOff(ch);
}

// After a setting changed: the arpeggiator takes over the held keys, or gives them back
static void arpChanged(int ch, bool rateChanged) {
  Chan &c = chans[ch];
  if (arpWanted(c)) {
    if (!c.arpOn && c.nKeys) startArp(ch);
    else if (c.arpOn && rateChanged) placeOnGrid(ch);
  } else if (c.arpOn) {
    stopArp(ch, false);
    for (int k = 0; k < c.nKeys; k++) startSound(SELF, ch, c.keys[k].note, c.keys[k].vel);
  }
}

// ================================================================== the clock
static void clockTick() {
  clockCount++;
  if (clockCount < 0) return;
  for (int ch = 0; ch < CHANNELS; ch++) {
    Chan &c = chans[ch];
    if (!c.arpOn) continue;
    Rate r = rateOf(c);
    if (!r.clocks || clockCount % r.clocks) continue;
    if (c.skipGrid) c.skipGrid = false;
    else arpStep(ch, true);
  }
}

static void externalTick() {
  if (externalClock()) {                               // measure the tempo, so the clock carries on at it if it stops
    double gap = (double)(now - lastExtClock);
    samplesPerClock += (gap - samplesPerClock) * 0.125;
  }
  lastExtClock = now;
  extClockSeen = true;
  nextClock = (double)now + samplesPerClock;
  clockTick();
}

// ================================================================== keys
static void releaseKey(synth_src_t src, int ch, uint8_t key) {
  Chan &c = chans[ch];
  if (c.arpOn) {
    if (!c.nKeys) stopArp(ch, true);
    return;
  }
  for (int i = 0; i < c.nSounds; i++) {
    if (c.sounds[i].key != key) continue;
    if (!c.nKeys && hasVolRelease(c)) releaseMacros(ch);   // the last key: let the instrument fade
    else dropSound(src, ch, i);
    return;
  }
}

static void removeKey(int ch, int i) {
  Chan &c = chans[ch];
  memmove(&c.keys[i], &c.keys[i + 1], (size_t)(c.nKeys - i - 1) * sizeof(Key));
  c.nKeys--;
}

static void keyDown(synth_src_t src, int ch, uint8_t note, uint8_t vel) {
  Chan &c = chans[ch];
  for (int i = 0; i < c.nKeys; i++) {                  // the same key again: start it over
    if (c.keys[i].note != note) continue;
    removeKey(ch, i);
    for (int s = 0; s < c.nSounds; s++) if (c.sounds[s].key == note) { dropSound(src, ch, s); break; }
    break;
  }
  if (c.nKeys == MAX_KEYS) {
    uint8_t oldest = c.keys[0].note;
    removeKey(ch, 0);
    for (int s = 0; s < c.nSounds; s++) if (c.sounds[s].key == oldest) { dropSound(SELF, ch, s); break; }
  }
  c.keys[c.nKeys++] = {note, vel, true};
  if (arpWanted(c)) { if (!c.arpOn) startArp(ch); }
  else startSound(src, ch, note, vel);
}

static void keyUp(synth_src_t src, int ch, uint8_t note) {
  Chan &c = chans[ch];
  for (int i = 0; i < c.nKeys; i++) {
    if (c.keys[i].note != note) continue;
    if (c.pedal) { c.keys[i].down = false; return; }
    removeKey(ch, i);
    releaseKey(src, ch, note);
    return;
  }
}

static void pedalUp(synth_src_t src, int ch) {
  Chan &c = chans[ch];
  c.pedal = false;
  for (int i = c.nKeys - 1; i >= 0; i--) {
    if (c.keys[i].down) continue;
    uint8_t note = c.keys[i].note;
    removeKey(ch, i);
    releaseKey(src, ch, note);
  }
}

// Everything on a channel stops at once: keys, pedal, arpeggio, release tails
static void silenceChannel(int ch) {
  Chan &c = chans[ch];
  c.nKeys = 0;
  c.pedal = false;
  c.arpOn = c.arpSounding = false;
  c.gateOff = 0;
  c.nSounds = 0;
  c.releasing = false;
}

// ================================================================== MIDI in
static void controlChange(synth_src_t src, int ch, uint8_t num, uint8_t val, const uint8_t *bytes) {
  Chan &c = chans[ch];
  const Instrument &in = instrument(c);
  switch (num) {
    case PERFORM_CC_SUSTAIN:
      if (val >= 64) c.pedal = true;
      else if (c.pedal) pedalUp(src, ch);
      return;
    case PERFORM_CC_ARP_MODE: {
      uint8_t m = zone(val, NUM_ARP_MODES);
      if (m != c.arpMode) { c.arpMode = m; arpChanged(ch, true); }
      return;
    }
    case PERFORM_CC_ARP_RATE: {
      uint8_t r = zone(val, NUM_RATES);
      if (r != c.rate) { c.rate = r; arpChanged(ch, true); }
      return;
    }
    case PERFORM_CC_ARP_OCTAVES: c.octaves = (uint8_t)(zone(val, 4) + 1); return;
    case PERFORM_CC_CHORD: {
      uint8_t k = zone(val, NUM_CHORDS);
      if (k != c.chord) { c.chord = k; arpChanged(ch, false); }
      return;
    }
    case PERFORM_CC_SCALE: scaleSel = zone(val, NUM_SCALES); scaleBits = bitsOf(scaleSel); return;
    case PERFORM_CC_ROOT: root = zone(val, 12); return;
    case PERFORM_CC_TEMPO: samplesPerClock = SR * 60.0 / ((val + 60) * PPQN); return;
    case 7:
      c.user7 = val;
      if (in.m[M_VOL].len) { c.sent7 = -1; applyMacros(ch); return; }
      break;
    case 70:
      c.user70 = val;
      if (in.m[M_DUTY].len) return;
      break;
    case 75:
      c.user75 = val;
      if (in.m[M_VOL].len) return;
      break;
    case 120: case 123:
      silenceChannel(ch);
      break;
  }
  chips_midi(src, bytes, 3);
}

static void pitchBend(synth_src_t src, int ch, const uint8_t *bytes) {
  Chan &c = chans[ch];
  c.userBend = (uint16_t)(bytes[1] | bytes[2] << 7);
  if (instrument(c).m[M_PITCH].len) applyMacros(ch);
  else chips_midi(src, bytes, 3);
}

static void midiIn(synth_src_t src, const uint8_t *b, int len) {
  if (len <= 0) return;
  uint8_t b0 = b[0];
  if (b0 >= 0xF8) {                                    // real time: only the clock matters here
    if (b0 == 0xF8) externalTick();
    else if (b0 == 0xFA) {                             // Start: the next clock is the downbeat, arpeggios from the top
      clockCount = -1;
      for (int ch = 0; ch < CHANNELS; ch++) { chans[ch].arpPos = 0; chans[ch].skipGrid = false; }
    }
    return;
  }
  if (b0 < 0x80 || b0 >= 0xF0) { chips_midi(src, b, len); return; }   // SysEx pieces, system common
  uint8_t type = b0 & 0xF0;
  int ch = b0 & 0x0F;
  int needed = (type == 0xC0 || type == 0xD0) ? 2 : 3;
  if (len < needed) return;
  switch (type) {
    case 0x90: if (b[2]) keyDown(src, ch, b[1], b[2]); else keyUp(src, ch, b[1]); break;
    case 0x80: keyUp(src, ch, b[1]); break;
    case 0xB0: controlChange(src, ch, b[1], b[2], b); break;
    case 0xC0: setProgram(ch, b[1]); break;
    case 0xE0: pitchBend(src, ch, b); break;
    default: chips_midi(src, b, len); break;
  }
}

// The on-box knobs set every channel's duty or decay: they become the
// player's setting, and instruments that hold those keep holding them.
static void knob(int k, int value) {
  chips_knob(k, value);
  uint8_t asCC = (uint8_t)(value >> 5);
  for (int ch = 0; ch < CHANNELS; ch++) {
    Chan &c = chans[ch];
    if (k == SYNTH_KNOB_DUTY) c.user70 = asCC;
    if (k == SYNTH_KNOB_DECAY) c.user75 = asCC;
    if (c.program && k != SYNTH_KNOB_VIBRATO) holdInstrument(ch);
  }
}

static void allNotesOff() {
  for (int ch = 0; ch < CHANNELS; ch++) silenceChannel(ch);
  chips_all_notes_off();
}

// ================================================================== audio side
// Whether a channel runs on frames: an instrument, or an arpeggio at a frame rate
static bool framed(const Chan &c) { return c.program || (c.arpOn && !rateOf(c).clocks); }

static void frameTick(int ch) {
  Chan &c = chans[ch];
  if (c.program) {
    const Instrument &in = instrument(c);
    for (int k = 0; k < NUM_MACROS; k++)
      if (advance(in.m[k], c.pos[k], c.released) && k == M_PITCH) addPitch(c, in.m[k].v[c.pos[k]]);
    applyMacros(ch);
    if (c.releasing && volumeEnded(c)) {               // the release tail is over
      c.releasing = false;
      dropAllSounds(SELF, ch);
      arpNoteOff(ch);
    }
  }
  if (c.arpOn && !rateOf(c).clocks && c.arpSounding && --c.framesLeft == 0) arpStep(ch, false);
}

// Whatever is timed, at the sample it falls on: the internal clock, tempo
// steps' ends, frames
static void timers() {
  if (!externalClock() && (double)now >= nextClock) {
    if (nextClock < (double)now - samplesPerClock) nextClock = (double)now;   // the outside clock just stopped
    nextClock += samplesPerClock;
    clockTick();
  }
  for (int ch = 0; ch < CHANNELS; ch++) {
    Chan &c = chans[ch];
    if (c.gateOff && now >= c.gateOff) {               // a tempo step's 3/4 is up
      c.gateOff = 0;
      if (c.arpSounding && hasVolRelease(c)) releaseMacros(ch);
      else arpNoteOff(ch);
    }
    if (framed(c) && now >= c.frameAt) {
      c.frameAt += FRAME;
      if (c.frameAt <= now) c.frameAt = now + FRAME;   // left behind while it wasn't needed
      frameTick(ch);
    }
  }
}

// The next sample timers() has anything to do at, so the samples between cost nothing
static uint64_t due;
static void findDue() {
  uint64_t d = externalClock() ? lastExtClock + CLOCK_TIMEOUT : (uint64_t)ceil(nextClock);
  for (int ch = 0; ch < CHANNELS; ch++) {
    const Chan &c = chans[ch];
    if (c.gateOff && c.gateOff < d) d = c.gateOff;
    if (framed(c) && c.frameAt < d) d = c.frameAt;
  }
  due = d;
}

void perform_render(int32_t *left, int32_t *right) {
  bool changed = false;
  while (qTail != qHead) {
    __sync_synchronize();
    Msg m = queue[qTail % QLEN];
    __sync_synchronize();
    qTail = qTail + 1;
    switch (m.kind) {
      case Q_MIDI: midiIn((synth_src_t)m.src, m.b, m.len); break;
      case Q_RESET: chips_midi_reset((synth_src_t)m.src); break;
      case Q_KNOB: knob(m.src, m.value); break;
      case Q_ALL_OFF: allNotesOff(); break;
    }
    changed = true;
  }
  if (now >= due) { timers(); changed = true; }
  if (changed) findDue();
  chips_render(left, right);
  now++;
}

// ================================================================== control side
bool perform_midi(synth_src_t src, const uint8_t *bytes, int len) {
  Msg m = {Q_MIDI, (uint8_t)src, (uint8_t)(len < 3 ? len : 3), {0, 0, 0}, 0};
  for (int i = 0; i < m.len; i++) m.b[i] = bytes[i];
  return push(m);
}

bool perform_midi_reset(synth_src_t src) { return push({Q_RESET, (uint8_t)src, 0, {0, 0, 0}, 0}); }
bool perform_knob(int k, int value) { return push({Q_KNOB, (uint8_t)k, 0, {0, 0, 0}, (uint16_t)value}); }
bool perform_all_notes_off(void) { return push({Q_ALL_OFF, 0, 0, {0, 0, 0}, 0}); }
void perform_channels(uint8_t *nes, uint8_t *gb) { chips_channels(nes, gb); }

const char *perform_instrument_name(int program) {
  return program >= 0 && program < PERFORM_INSTRUMENTS ? INSTRUMENTS[program].name : nullptr;
}

void perform_init(bool duo, uint8_t nes_channel, uint8_t gb_channel) {
  chips_init(duo, nes_channel, gb_channel);
  for (int l = 0; l < 16; l++) volScale[l] = sqrtf(l / 15.0f);
  for (int ch = 0; ch < CHANNELS; ch++) {
    Chan &c = chans[ch];
    memset(&c, 0, sizeof c);
    c.rate = DEFAULT_RATE;
    c.octaves = 1;
    c.user7 = 127;
    c.user70 = c.user75 = -1;
    c.userBend = 8192;
    c.sent7 = c.sent70 = -1;
    c.sentBend = -1;
  }
  now = 0;
  scaleSel = root = 0;
  scaleBits = 0;
  samplesPerClock = SR * 60.0 / (120 * PPQN);   // 120 bpm
  nextClock = samplesPerClock;
  extClockSeen = false;
  clockCount = 0;
  due = 0;
  qHead = 0;
  qTail = 0;
}
