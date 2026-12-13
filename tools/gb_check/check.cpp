// PC checks for the Game Boy engine and the chips layer (firmware/main/gb_synth.cpp, chips.cpp).
//   check            run the checks, print ok/FAIL for each
//   nes-direct|nes-chips [volume]
//                    render engine_check's sequences through the NES engine alone, or through
//                    the chips layer, raw samples to stdout: check.sh compares the two
//   demo FILE.wav [FILE.mid]
//                    a short tune on both chips, to listen to; with a second name, also the
//                    MIDI it was played from (a Standard MIDI File), to play into a real one
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "chips.h"
#include "../common/smf.h"

static const int SR = SYNTH_SAMPLE_RATE;
static int fails = 0;

// The demo's messages with their times in ms, while it records
static std::vector<Timed> *recording;
static long recordNow;

static void send(std::initializer_list<int> b) {
  uint8_t m[8] = {}; int n = 0;
  for (int x : b) m[n++] = (uint8_t)x;
  chips_midi(SYNTH_SRC_TRS, m, n);
  if (recording) recording->push_back({recordNow, std::vector<uint8_t>(m, m + n)});
}

struct Stereo { std::vector<float> l, r; };
static Stereo render(int n) {
  Stereo s; s.l.resize(n); s.r.resize(n);
  for (int i = 0; i < n; i++) {
    int32_t l, r; chips_render(&l, &r);
    s.l[i] = l / 2147483648.0f; s.r[i] = r / 2147483648.0f;
  }
  return s;
}

static float rms(const std::vector<float> &v, int from, int to) {
  double a = 0; for (int i = from; i < to; i++) a += (double)v[i] * v[i];
  return (float)std::sqrt(a / (to - from));
}
static float peak(const std::vector<float> &v) { float p = 0; for (float x : v) p = std::fmax(p, std::fabs(x)); return p; }

// Frequency from rising zero crossings (interpolated), first to last, over [from, to)
static float freq(const std::vector<float> &v, int from, int to) {
  double first = -1, last = -1; int n = 0;
  for (int i = from + 1; i < to; i++) {
    if (v[i - 1] < 0 && v[i] >= 0) {
      double t = i - 1 + v[i - 1] / (v[i - 1] - v[i]);
      if (first < 0) first = t; else n++;
      last = t;
    }
  }
  return n > 0 ? (float)(n * SR / (last - first)) : 0.0f;
}

static void expect(bool ok, const char *what, double got) {
  printf("%s %s (%.3f)\n", ok ? "ok  " : "FAIL", what, got);
  if (!ok) fails++;
}

static void silence() { chips_all_notes_off(); render(SR / 4); }

static int checks() {
  chips_init(true, 1, 5);
  render(SR / 10);

  // pitch: the pulse register gives 131072 / (2048 - 1750) = 439.84 Hz for A4
  send({0xB4, 75, 127});                       // Game Boy pulses: sustain
  send({0x94, 69, 127});
  Stereo s = render(SR / 2);
  float f = freq(s.l, SR / 5, SR / 2);
  expect(std::fabs(f - 439.84f) < 0.3f, "Game Boy pulse A4 at 439.84 Hz", f);
  float gbPulse = rms(s.l, SR / 5, SR / 2);
  send({0x84, 69, 0});
  silence();

  // the same note on the NES pulse, for loudness
  send({0xB0, 75, 127});
  send({0x90, 69, 127});
  s = render(SR / 2);
  float nesPulse = rms(s.l, SR / 5, SR / 2);
  expect(gbPulse / nesPulse > 0.8f && gbPulse / nesPulse < 1.25f, "Game Boy pulse about as loud as the NES pulse (ratio)", gbPulse / nesPulse);
  send({0x80, 69, 0});
  silence();

  // a note below the pulse range comes out an octave up: C1 -> C2 at 65.4 Hz
  send({0x94, 24, 127});
  s = render(SR);
  f = freq(s.l, SR / 2, SR);
  expect(std::fabs(f - 65.41f) < 0.3f, "Game Boy pulse below its range plays an octave up", f);
  send({0x84, 24, 0});
  silence();

  // wave channel: A3 -> 65536 / (2048 - 1750) = 219.92 Hz, every shape
  for (int shape = 0; shape < 8; shape++) {
    send({0xB6, 70, shape * 16});
    send({0x96, 57, 127});
    s = render(SR / 2);
    f = freq(s.l, SR / 5, SR / 2);
    char what[64]; snprintf(what, sizeof what, "wave shape %d: A3 at 219.92 Hz", shape);
    bool hollow = shape == 7;                  // crosses zero more than once a cycle: no pitch by crossings
    if (!hollow) expect(std::fabs(f - 219.92f) < 0.3f, what, f);
    else expect(rms(s.l, SR / 5, SR / 2) > 0.01f, "wave shape 7 sounds", rms(s.l, SR / 5, SR / 2));
    send({0x86, 57, 0});
    silence();
  }
  send({0xB6, 70, 0});

  // panning: pulse hard left
  send({0xB4, 10, 0});
  send({0x94, 69, 127});
  s = render(SR / 2);
  float L = rms(s.l, SR / 5, SR / 2), R = rms(s.r, SR / 5, SR / 2);
  expect(R < L * 0.01f, "CC10 0 puts the pulse on the left only (right/left)", R / L);
  send({0x84, 69, 0});
  silence();
  send({0xB4, 10, 64});
  render(SR / 2);                              // the moved DC settles

  // sweep up: pitch rises, then the register overflows and the channel stops
  send({0xB4, 78, 100});
  send({0x94, 60, 127});
  s = render(SR);
  float f0 = freq(s.l, SR / 200, SR / 50), f1 = freq(s.l, SR / 25, SR / 12);
  expect(f1 > f0 * 1.05f, "sweep up raises the pitch (later/earlier)", f1 / f0);
  expect(rms(s.l, SR / 2, SR) < 0.001f, "sweep up ends in silence, as the hardware's overflow", rms(s.l, SR / 2, SR));
  send({0x84, 60, 0});
  send({0xB4, 78, 64});
  silence();

  // sweep down: pitch falls and keeps sounding
  send({0xB4, 78, 20});
  send({0x94, 72, 127});
  s = render(SR);
  f0 = freq(s.l, SR / 100, SR / 20); f1 = freq(s.l, SR / 2, SR);
  expect(f1 < f0 * 0.9f && rms(s.l, SR / 2, SR) > 0.01f, "sweep down lowers the pitch and keeps playing (later/earlier)", f1 / f0);
  send({0x84, 72, 0});
  send({0xB4, 78, 64});
  silence();

  // noise: long mode hisses; short mode repeats every 127 LFSR steps
  send({0xB7, 75, 127});
  send({0x97, 40, 127});
  s = render(SR / 2);
  expect(rms(s.l, SR / 10, SR / 2) > 0.02f, "noise long mode sounds", rms(s.l, SR / 10, SR / 2));
  send({0x87, 40, 0});
  silence();
  send({0x97, 60, 127});                       // slot 24: short mode, 512 clock cycles a step
  s = render(SR / 2);
  double lag = 127.0 * 512 * SR / 4194304.0;   // 744.1 samples
  int a = SR / 10, k = (int)std::lround(lag);
  double num = 0, d1 = 0, d2 = 0;
  for (int i = a; i < a + 8000; i++) { num += s.l[i] * s.l[i + k]; d1 += s.l[i] * s.l[i]; d2 += s.l[i + k] * s.l[i + k]; }
  float corr = (float)(num / std::sqrt(d1 * d2));
  expect(corr > 0.8f, "noise short mode repeats every 127 steps (correlation)", corr);
  send({0x87, 60, 0});
  silence();

  // decay: the envelope falls to nothing
  send({0xB4, 75, 0});
  send({0x94, 69, 127});
  s = render(SR);
  expect(rms(s.l, SR / 2, SR) < rms(s.l, 0, SR / 20) * 0.05f, "fastest decay has died away by 0.5 s", rms(s.l, SR / 2, SR));
  send({0x84, 69, 0});
  send({0xB4, 75, 127});
  silence();

  // channel CCs: Game Boy onto 1-4 with the NES off, then both off
  send({0xBF, CHIPS_CC_NES_CHANNEL, 0});
  send({0xBF, CHIPS_CC_GB_CHANNEL, 1});
  send({0xB0, 75, 127});
  send({0x90, 69, 127});
  s = render(SR / 2);
  f = freq(s.l, SR / 5, SR / 2);
  expect(std::fabs(f - 439.84f) < 0.3f, "CC103 1 moves the Game Boy to channel 1 (its pitch, not the NES's)", f);
  send({0x80, 69, 0});
  silence();
  send({0xBF, CHIPS_CC_GB_CHANNEL, 0});
  send({0x90, 69, 127});
  s = render(SR / 2);
  expect(peak(s.l) == 0.0f, "both engines off: silence", peak(s.l));
  send({0x80, 69, 0});
  send({0xB0, CHIPS_CC_NES_CHANNEL, 1});
  send({0xB0, CHIPS_CC_GB_CHANNEL, 1});       // layered
  send({0x90, 69, 127});
  s = render(SR / 2);
  float layered = rms(s.l, SR / 5, SR / 2);
  expect(layered > nesPulse * 1.3f, "both on channel 1 play together (layer/NES alone)", layered / nesPulse);
  send({0x80, 69, 0});
  silence();
  send({0xB0, CHIPS_CC_GB_CHANNEL, 5});
  uint8_t nc, gc; chips_channels(&nc, &gc);
  expect(nc == 1 && gc == 5, "chips_channels reports NES 1, Game Boy 5", nc * 10 + gc);
  send({0xB0, CHIPS_CC_GB_CHANNEL, 127});
  chips_channels(&nc, &gc);
  expect(gc == CHIPS_MAX_CHANNEL, "values past 13 mean 13", gc);
  send({0xB0, CHIPS_CC_GB_CHANNEL, 5});

  // a note held when its engine moves is released
  send({0x94, 69, 127});
  send({0xB0, CHIPS_CC_GB_CHANNEL, 9});
  s = render(SR / 2);
  expect(rms(s.l, SR / 4, SR / 2) < 0.001f, "moving an engine releases its notes", rms(s.l, SR / 4, SR / 2));
  send({0xB0, CHIPS_CC_GB_CHANNEL, 5});

  // master volume SysEx reaches the Game Boy engine
  send({0xF0, 0x7F, 0x7F, 0x04, 0x01, 0x00, 0x00, 0xF7});
  send({0x94, 69, 127});
  s = render(SR / 4);
  expect(peak(s.l) < 1e-6f, "master volume 0 silences the Game Boy engine", peak(s.l));
  send({0x84, 69, 0});
  send({0xF0, 0x7F, 0x7F, 0x04, 0x01, 0x7F, 0x7F, 0xF7});
  silence();

  // everything at full on both chips: how close to clipping
  for (int ch = 0; ch < 8; ch++) send({0xB0 | ch, 75, 127});
  send({0x90, 60, 127}); send({0x90, 64, 127}); send({0x92, 48, 127}); send({0x93, 40, 127});
  send({0x94, 67, 127}); send({0x94, 72, 127}); send({0x96, 36, 127}); send({0x97, 40, 127});
  s = render(SR);
  printf("info peak with all eight voices at full: %.3f (1.0 clips)\n", peak(s.l));

  // cost on this PC: each engine with all four voices sounding
  auto t0 = std::chrono::steady_clock::now();
  render(SR * 10);
  double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / (SR * 10);
  printf("info both engines, all voices: %.3f us per sample on this PC (budget at 48 kHz: 20.8)\n", us);
  silence();
  return fails;
}

// ---- engine_check's two sequences (The_SynthNES's host_sim), for the NES bit-exact check
static int nesRender(bool viaChips, bool vol) {
  struct E { int s; std::vector<uint8_t> b; };
  std::vector<E> ev = {{0,{0x92,45,100}},{40000,{0x82,45,0}},{48000,{0x93,40,127}},{60000,{0x83,40,0}},{62000,{0x93,60,127}},{74000,{0x83,60,0}},{76000,{0x90,72,100}},{76000,{0x92,48,100}},{76000,{0x93,38,90}}};
  if (vol) ev = {{0,{0xB0,75,127}},{0,{0x90,69,127}},{20000,{0xB0,7,64}},{40000,{0xB0,7,0}},{60000,{0xB0,7,127}},
                 {80000,{0xF0,0x7F,0x7F,0x04,0x01,0x00,0x40,0xF7}},{100000,{0xF0,0x7F,0x00,0x04,0x01,0x7F,0x7F,0xF7}}};
  int total = vol ? 120000 : 110000;
  if (viaChips) chips_init(true, 1, 5); else synth_init(true);
  size_t ei = 0;
  std::vector<int32_t> buf;
  for (int n = 0; n < total; n++) {
    while (ei < ev.size() && ev[ei].s <= n) {
      const std::vector<uint8_t> &b = ev[ei].b;
      if (viaChips) chips_midi(SYNTH_SRC_TRS, b.data(), (int)b.size());
      else synth_midi(SYNTH_SRC_TRS, b.data(), (int)b.size());
      ei++;
    }
    if (viaChips) { int32_t l, r; chips_render(&l, &r); buf.push_back(l); buf.push_back(r); }
    else { int32_t s = synth_render(); buf.push_back(s); buf.push_back(s); }
  }
  fwrite(buf.data(), 4, buf.size(), stdout);
  return 0;
}

// ---- a short tune: Game Boy lead, wave bass and noise hats, NES triangle and pulse joining halfway
static void appendRender(std::vector<int16_t> &out, long samples) {
  Stereo s = render((int)samples);
  for (size_t i = 0; i < s.l.size(); i++) { out.push_back((int16_t)lrintf(s.l[i] * 32767)); out.push_back((int16_t)lrintf(s.r[i] * 32767)); }
}

static int demo(const char *path, const char *midiPath) {
  chips_init(true, 1, 5);
  std::vector<Timed> events;
  recording = &events; recordNow = 0;
  std::vector<int16_t> out;
  auto run = [&](int ms) { recordNow += ms; appendRender(out, SR * ms / 1000); };
  send({0xB0, CHIPS_CC_NES_CHANNEL, 1}); send({0xB0, CHIPS_CC_GB_CHANNEL, 5});   // where the tune expects the chips
  send({0xB4, 70, 32});  send({0xB4, 75, 32});  send({0xB4, 10, 30});  send({0xB4, 1, 20}); send({0xB4, 76, 70});
  send({0xB6, 70, 16});  send({0xB6, 10, 64});                             // saw bass, both sides
  send({0xB7, 75, 0});   send({0xB7, 10, 100});                            // short hats, right
  send({0xB0, 70, 64});  send({0xB0, 75, 40});
  const int lead[] = {72, 76, 79, 84, 79, 76, 74, 77, 81, 86, 81, 77, 71, 74, 79, 83, 79, 74, 72, 76, 79, 84, 88, 91};
  const int bass[] = {48, 48, 50, 50, 43, 43, 48, 48};
  const int step = 125;
  for (int bar = 0; bar < 2; bar++) {
    for (int i = 0; i < 24; i++) {
      int n = lead[i];
      if (i % 3 == 0) { send({0x96, bass[(i / 3) % 8], 127}); if (bar) send({0x92, bass[(i / 3) % 8] - 12 + 24, 100}); }
      send({0x94, n, 110});
      send({0x97, (i % 2) ? 60 : 63, i % 6 == 0 ? 127 : 70});
      if (bar && i % 6 == 0) send({0x90, n - 12, 90});
      run(step - 20);
      send({0x84, n, 0}); send({0x87, (i % 2) ? 60 : 63, 0});
      if (bar && i % 6 == 0) send({0x80, n - 12, 0});
      if (i % 3 == 2) { send({0x86, bass[(i / 3) % 8], 0}); if (bar) send({0x82, bass[(i / 3) % 8] - 12 + 24, 0}); }
      run(20);
    }
  }
  send({0xB4, 78, 110}); send({0x94, 60, 127}); run(600); send({0x84, 60, 0});   // a sweep up to finish
  run(400);
  recording = nullptr;
  if (!writeWav(path, out, SR)) return 1;
  return midiPath && !writeMidi(midiPath, "Progestertone chip demo", events) ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "nes-direct")) return nesRender(false, argc > 2);
  if (argc > 1 && !strcmp(argv[1], "nes-chips")) return nesRender(true, argc > 2);
  if (argc > 2 && !strcmp(argv[1], "demo")) return demo(argv[2], argc > 3 ? argv[3] : nullptr);
  return checks();
}
