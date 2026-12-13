// PC checks for the perform layer in front of the real sound chips, as the firmware runs them.
//   chain            run the checks
//   play IN.mid OUT.wav
//                    plays a Standard MIDI File (format 0 or 1) through the whole chain into a WAV:
//                    arpeggiator, instruments and all, as the synth would play it
//   demo OUT.wav [OUT.mid]
//                    a tune using the arpeggiator, chords, the scale and instruments
//   kit-demo OUT.wav [OUT.mid]
//                    a tune with the kit's drums and sound effects, on both chips
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>
#include "perform.h"
#include "../common/smf.h"

static const int SR = SYNTH_SAMPLE_RATE;
static int fails = 0;

static void expect(bool ok, const char *what, double got) {
  printf("%s %s (%.4g)\n", ok ? "ok  " : "FAIL", what, got);
  if (!ok) fails++;
}

static void renderInto(bool viaPerform, std::vector<int32_t> &out, long n) {
  for (long i = 0; i < n; i++) {
    int32_t l, r;
    if (viaPerform) perform_render(&l, &r); else chips_render(&l, &r);
    out.push_back(l); out.push_back(r);
  }
}

// A run of timed messages through either the chips alone or perform then the chips. The
// engines start once per program (their audio side keeps state that init doesn't reset), so
// each run is made in a child process of its own and the samples come back over a pipe.
static std::vector<int32_t> runOnce(bool viaPerform, const std::vector<Timed> &ev, long total);
static std::vector<int32_t> play(bool viaPerform, const std::vector<Timed> &ev, long total) {
  int fd[2];
  if (pipe(fd)) { perror("pipe"); exit(2); }
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    close(fd[0]);
    std::vector<int32_t> out = runOnce(viaPerform, ev, total);
    const char *p = (const char *)out.data();
    for (size_t left = out.size() * 4; left;) { ssize_t n = write(fd[1], p, left); if (n <= 0) _exit(1); p += n; left -= (size_t)n; }
    _exit(0);
  }
  close(fd[1]);
  std::vector<int32_t> out((size_t)total * 2);
  char *p = (char *)out.data();
  size_t got = 0;
  for (ssize_t n; got < out.size() * 4 && (n = read(fd[0], p + got, out.size() * 4 - got)) > 0;) got += (size_t)n;
  close(fd[0]);
  int status;
  waitpid(pid, &status, 0);
  if (got != out.size() * 4) { fprintf(stderr, "a render failed\n"); exit(2); }
  return out;
}

static std::vector<int32_t> runOnce(bool viaPerform, const std::vector<Timed> &ev, long total) {
  if (viaPerform) perform_init(true, 1, 5, 10); else chips_init(true, 1, 5);
  std::vector<int32_t> out;
  long done = 0;
  for (const Timed &e : ev) {
    if (e.at > done) { renderInto(viaPerform, out, e.at - done); done = e.at; }
    for (size_t i = 0; i < e.b.size(); i += 3) {                  // in pieces, as midi_parser gives them
      int n = (int)std::min<size_t>(3, e.b.size() - i);
      if (viaPerform) perform_midi(SYNTH_SRC_TRS, &e.b[i], n); else chips_midi(SYNTH_SRC_TRS, &e.b[i], n);
    }
  }
  renderInto(viaPerform, out, total - done);
  return out;
}

static double rms(const std::vector<int32_t> &v, size_t from, size_t to) {
  double a = 0;
  for (size_t i = from; i < to; i++) a += (double)v[i] * v[i];
  return std::sqrt(a / (to - from)) / 2147483648.0;
}

static int checks() {
  // ---- with nothing set, the chain sounds exactly as the chips alone: engine_check's
  // sequences, both chips and their CCs, a SysEx, and the channel CCs
  std::vector<std::vector<Timed>> seqs = {
    {{0, {0x92, 45, 100}}, {40000, {0x82, 45, 0}}, {48000, {0x93, 40, 127}}, {60000, {0x83, 40, 0}}, {62000, {0x93, 60, 127}},
     {74000, {0x83, 60, 0}}, {76000, {0x90, 72, 100}}, {76000, {0x92, 48, 100}}, {76000, {0x93, 38, 90}}},
    {{0, {0xB0, 75, 127}}, {0, {0x90, 69, 127}}, {20000, {0xB0, 7, 64}}, {40000, {0xB0, 7, 0}}, {60000, {0xB0, 7, 127}},
     {80000, {0xF0, 0x7F, 0x7F, 0x04, 0x01, 0x00, 0x40, 0xF7}}, {100000, {0xF0, 0x7F, 0x00, 0x04, 0x01, 0x7F, 0x7F, 0xF7}}},
    {{0, {0xB4, 70, 32}}, {0, {0x94, 72, 110}}, {0, {0x94, 76, 100}}, {0, {0xB6, 70, 64}}, {100, {0x96, 45, 127}},
     {200, {0x97, 60, 90}}, {9000, {0xE4, 0, 80}}, {12000, {0xB4, 78, 100}}, {15000, {0x84, 72, 0}}, {20000, {0xB0, 103, 1}},
     {20000, {0x90, 64, 100}}, {30000, {0xB0, 102, 0}}, {33000, {0xB6, 10, 0}}, {40000, {0xB0, 123, 0}}},
  };
  const char *names[] = {"engine_check default", "engine_check volume", "both chips, CCs, channel moves"};
  for (size_t s = 0; s < seqs.size(); s++) {
    std::vector<int32_t> a = play(false, seqs[s], 120000), b = play(true, seqs[s], 120000);
    char what[96]; snprintf(what, sizeof what, "nothing set: the same samples as the chips alone (%s)", names[s]);
    expect(a == b, what, (double)a.size());
  }

  // ---- after an instrument, the engines are back where they started: a note sounds as on a fresh synth
  std::vector<Timed> setup = {{0, {0xC0, 1}}, {0, {0xC4, 3}}, {0, {0xC6, 8}}, {0, {0xC7, 7}}, {4000, {0xC0, 0}},
                              {4000, {0xC4, 0}}, {4000, {0xC6, 0}}, {4000, {0xC7, 0}}};
  std::vector<Timed> notes = {{8000, {0x90, 69, 100}}, {8000, {0x94, 69, 100}}, {8000, {0x96, 57, 100}}, {8000, {0x97, 50, 100}},
                              {30000, {0x80, 69, 0}}, {30000, {0x84, 69, 0}}};
  std::vector<Timed> withInst = setup;
  withInst.insert(withInst.end(), notes.begin(), notes.end());
  std::vector<int32_t> a = play(true, notes, 40000), b = play(true, withInst, 40000);
  expect(a == b, "Pluck, PWM, Shapes and Tremolo chosen and put back: a note sounds as on a fresh synth", (double)a.size());

  // ---- an instrument actually changes the sound: Pluck is quieter after it falls
  std::vector<Timed> pluck = {{0, {0xC4, 1}}, {0, {0x94, 69, 127}}};
  std::vector<Timed> plain = {{0, {0xB4, 75, 127}}, {0, {0x94, 69, 127}}};
  a = play(true, plain, SR); b = play(true, pluck, SR);
  double ratio = rms(b, SR, 2 * SR) / rms(a, SR, 2 * SR);
  expect(ratio > 0.24 && ratio < 0.3, "Pluck holds at volume 4 of 15 (0.267 of a held note, by RMS)", ratio);

  // ---- the kit sounds on both chips, and the voices it borrowed sound afterwards as they did before:
  // its envelope, volume and duty are put back. (The noise and the wave carry on from where the
  // kit left them, so this compares loudness, not samples. On the NES, the triangle stops where it
  // is in its wave, and the mixer passes the noise louder or softer for it, as the chip does after
  // any triangle note: so the NES noise is checked after drums without the triangle.)
  std::vector<Timed> kit = {{0, {0xB0, 75, 30}}, {0, {0xB6, 70, 100}}, {0, {0x99, 36, 127}}, {0, {0x99, 62, 127}},
                            {100, {0xC9, 1}}, {100, {0x99, 36, 127}}, {100, {0x99, 62, 127}}};
  const std::vector<std::vector<Timed>> after = {
    {{20000, {0x90, 69, 100}}}, {{20000, {0x92, 45, 100}}}, {{20000, {0x93, 40, 127}}},
    {{20000, {0x94, 69, 100}}}, {{20000, {0x96, 57, 127}}}, {{20000, {0x97, 40, 127}}},
  };
  const char *voices[] = {"NES pulses", "NES triangle", "NES noise", "Game Boy pulses", "Game Boy wave", "Game Boy noise"};
  std::vector<Timed> kitOnly = {{0, {0x99, 36, 127}}, {0, {0x99, 62, 127}}};
  a = play(true, kitOnly, 12000);
  double nesKit = rms(a, 0, 24000);
  kitOnly.insert(kitOnly.begin(), {0, {0xC9, 1}});
  a = play(true, kitOnly, 12000);
  expect(nesKit > 0.05 && rms(a, 0, 24000) > 0.05, "a kick and a laser sound on the NES, and on the Game Boy (RMS)", std::min(nesKit, rms(a, 0, 24000)));
  for (size_t i = 0; i < after.size(); i++) {
    std::vector<Timed> plainRun = {{0, {0xB0, 75, 30}}, {0, {0xB6, 70, 100}}};
    plainRun.insert(plainRun.end(), after[i].begin(), after[i].end());
    std::vector<Timed> kitRun = kit;
    if (i == 2) kitRun = {{0, {0x99, 42, 127}}, {0, {0x99, 67, 127}}};   // closed hat, shoot
    kitRun.insert(kitRun.end(), after[i].begin(), after[i].end());
    a = play(true, plainRun, 60000); b = play(true, kitRun, 60000);
    double r = rms(b, 40000, 120000) / rms(a, 40000, 120000);
    char what[96]; snprintf(what, sizeof what, "after the kit, a note on the %s is as loud as without it (ratio)", voices[i]);
    expect(r > 0.95 && r < 1.05, what, r);
  }

  // ---- cost: four arpeggios and four instruments running, against the chips alone
  std::vector<Timed> busy;
  for (uint8_t ch : {0, 2, 4, 6}) {
    uint8_t pc = (uint8_t)(0xC0 | ch), cc = (uint8_t)(0xB0 | ch), on = (uint8_t)(0x90 | ch);
    busy.push_back({0, {pc, (uint8_t)(ch == 0 ? 1 : ch == 2 ? 5 : ch == 4 ? 3 : 8)}});
    busy.push_back({0, {cc, PERFORM_CC_ARP_MODE, 22}});
    busy.push_back({0, {cc, PERFORM_CC_ARP_RATE, 127}});
    busy.push_back({0, {cc, PERFORM_CC_CHORD, 64}});
    busy.push_back({0, {on, 60, 100}}); busy.push_back({0, {on, 67, 100}});
  }
  auto t0 = std::chrono::steady_clock::now();
  play(false, busy, SR * 10);
  double chipsUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / (SR * 10);
  t0 = std::chrono::steady_clock::now();
  play(true, busy, SR * 10);
  double allUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / (SR * 10);
  printf("info four arpeggios and instruments: %.3f us per sample, chips alone %.3f (the layer adds %.0f %%)\n",
         allUs, chipsUs, (allUs / chipsUs - 1) * 100);
  return fails;
}

static void toPcm(const std::vector<int32_t> &v, std::vector<int16_t> &out) {
  for (int32_t x : v) out.push_back((int16_t)(x >> 16));
}

static int playFile(const char *in, const char *wav) {
  std::vector<Timed> ev;
  if (!readMidi(in, SR, ev)) return 1;
  long end = ev.empty() ? 0 : ev.back().at;
  std::vector<int16_t> out;
  toPcm(play(true, ev, end + 2 * SR), out);   // two seconds for the last notes to ring out
  return writeWav(wav, out, SR) ? 0 : 1;
}

// ---- the demo: A minor, 120 bpm, a bar is 2000 ms
static int demo(const char *wav, const char *mid) {
  std::vector<Timed> ev;                      // times in ms
  auto at = [&](long ms, std::initializer_list<int> b) { std::vector<uint8_t> m; for (int x : b) m.push_back((uint8_t)x); ev.push_back({ms, m}); };
  auto note = [&](long ms, long len, int ch, int n, int vel) { at(ms, {0x90 | ch, n, vel}); at(ms + len, {0x80 | ch, n, 0}); };

  at(0, {0xB0, CHIPS_CC_NES_CHANNEL, 1}); at(0, {0xB0, CHIPS_CC_GB_CHANNEL, 5});
  at(0, {0xB0, PERFORM_CC_SCALE, 24}); at(0, {0xB0, PERFORM_CC_ROOT, 96});      // A minor
  at(0, {0xB0, PERFORM_CC_TEMPO, 60});                                         // 120 bpm
  // NES pulses: chip chords from the scale, plucked, on the offbeats
  at(0, {0xC0, 1}); at(0, {0xB0, 70, 32}); at(0, {0xB0, PERFORM_CC_CHORD, 110});
  // Game Boy pulses: the arpeggiator over held triads, up and down two octaves, plucked, a little left
  at(0, {0xC4, 1}); at(0, {0xB4, 70, 0}); at(0, {0xB4, 10, 30});
  at(0, {0xB4, PERFORM_CC_ARP_MODE, 64}); at(0, {0xB4, PERFORM_CC_ARP_OCTAVES, 32}); at(0, {0xB4, PERFORM_CC_ARP_RATE, 39});
  // Game Boy wave: a sine with delayed vibrato for the tune; noise: short, a little right
  at(0, {0xC6, 5}); at(0, {0xB6, 70, 64}); at(0, {0xB7, 75, 0}); at(0, {0xB7, 10, 100});

  const int roots[] = {45, 41, 48, 43};                         // A F C G, in the bass
  const int triads[4][3] = {{57, 60, 64}, {53, 57, 60}, {55, 60, 64}, {55, 59, 62}};
  const int stabs[] = {69, 65, 72, 67};
  for (int bar = 0; bar < 8; bar++) {
    long b = bar * 2000L;
    int c = bar % 4;
    for (int k = 0; k < 3; k++) note(b, 1995, 4, triads[c][k], 100);
    for (int e = 0; e < 8; e++) {
      note(b + e * 250, 220, 2, roots[c] + (e % 2 ? 12 : 0), 100);          // triangle bass, octaves
      if (e % 2) note(b + e * 250, 200, 0, stabs[c], 90);                 // offbeat chords
      if (bar) note(b + e * 250, 60, 7, e % 4 == 2 ? 46 : 62, e % 4 == 2 ? 127 : 50);   // snare on 2 and 4, hats
    }
  }
  // the tune on the wave, second time round
  const int tune[][3] = {{76, 0, 1000}, {74, 1000, 500}, {72, 1500, 500}, {72, 2000, 1000}, {69, 3000, 1000},
                         {67, 4000, 1000}, {72, 5000, 500}, {76, 5500, 500}, {74, 6000, 2000}};
  for (auto &t : tune) note(8000 + t[1], t[2] - 30, 6, t[0], 127);
  // the end: a held chip chord with tremolo, let go to fade
  at(16000, {0xC0, 7}); at(16000, {0xB0, 70, 64}); note(16000, 1500, 0, 69, 110); note(16000, 1500, 2, 45, 100);

  std::stable_sort(ev.begin(), ev.end(), [](const Timed &x, const Timed &y) { return x.at < y.at; });
  std::vector<Timed> samples = ev;
  for (Timed &t : samples) t.at = t.at * SR / 1000;
  std::vector<int16_t> out;
  toPcm(play(true, samples, 19 * SR), out);
  if (!writeWav(wav, out, SR)) return 1;
  return mid && !writeMidi(mid, "Progestertone arpeggio demo", ev) ? 1 : 0;
}

// ---- the kit demo: C major, 120 bpm, Game Boy drums for four bars, then NES drums for four
static int kitDemo(const char *wav, const char *mid) {
  std::vector<Timed> ev;                      // times in ms
  auto at = [&](long ms, std::initializer_list<int> b) { std::vector<uint8_t> m; for (int x : b) m.push_back((uint8_t)x); ev.push_back({ms, m}); };
  auto note = [&](long ms, long len, int ch, int n, int vel) { at(ms, {0x90 | ch, n, vel}); at(ms + len, {0x80 | ch, n, 0}); };
  auto hit = [&](long ms, int key, int vel) { note(ms, 50, 9, key, vel); };

  at(0, {0xB0, CHIPS_CC_NES_CHANNEL, 1}); at(0, {0xB0, CHIPS_CC_GB_CHANNEL, 5}); at(0, {0xB0, PERFORM_CC_KIT_CHANNEL, 10});
  at(0, {0xB0, PERFORM_CC_TEMPO, 60});                                         // 120 bpm
  at(0, {0xC9, 1});                                                            // kit: all on the Game Boy
  // Game Boy pulses: an arpeggio up over held chords, plucked, 25 %, a little left
  at(0, {0xC4, 1}); at(0, {0xB4, 70, 32}); at(0, {0xB4, 10, 30});
  at(0, {0xB4, PERFORM_CC_ARP_MODE, 22}); at(0, {0xB4, PERFORM_CC_ARP_OCTAVES, 32});
  // NES pulses: the lead, Blip; Game Boy wave: a sine with vibrato, from bar 5
  at(0, {0xC0, 4}); at(0, {0xB0, 70, 32});
  at(0, {0xC6, 5}); at(0, {0xB6, 70, 64}); at(0, {0xB6, 10, 100});

  const int roots[] = {48, 45, 41, 43};                         // C Am F G
  const int chords[4][3] = {{60, 64, 67}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62}};
  for (int bar = 0; bar < 8; bar++) {
    long b = bar * 2000L;
    int c = bar % 4;
    if (bar == 4) at(b, {0xC9, 0});                              // kit: all on the NES
    for (int k = 0; k < 3; k++) note(b, 1990, 4, chords[c][k], 100);
    for (int e = 0; e < 8; e++) note(b + e * 250, 230, 2, roots[c] + (e % 2 ? 12 : 0), 100);   // triangle bass
    // drums: kick on 1, the and of 2, and 3; snare on 2 and 4; hats on the eighths; a tom fill every fourth bar
    bool fill = bar % 4 == 3;
    for (long t : {0L, 750L, 1000L}) hit(b + t, 36, 127);
    if (bar % 4 == 0) hit(b, 49, 110);
    hit(b + 500, 38, 120);
    if (!fill) hit(b + 1500, 38, 120);
    for (int e = 0; e < 8; e++) if (!(fill && e >= 6) && !(bar % 4 == 0 && e == 0)) hit(b + e * 250 + 1, e == 7 && bar % 2 ? 46 : 42, e % 2 ? 70 : 100);
    if (fill) { hit(b + 1500, 50, 120); hit(b + 1625, 48, 120); hit(b + 1750, 45, 120); hit(b + 1875, 43, 127); }
  }
  // the lead, bars 3-4 and 7-8
  const int lead[][3] = {{76, 0, 500}, {79, 500, 250}, {81, 750, 250}, {79, 1000, 500}, {76, 1500, 500},
                         {77, 2000, 500}, {76, 2500, 250}, {74, 2750, 250}, {72, 3000, 1000}};
  for (long start : {4000L, 12000L}) for (auto &l : lead) note(start + l[1], l[2] - 20, 0, l[0], 110);
  // the wave's tune over the NES drums
  const int wave[][3] = {{67, 0, 1500}, {69, 2000, 1500}, {65, 4000, 1500}, {67, 6000, 1900}};
  for (auto &w : wave) note(8000 + w[1], w[2], 6, w[0], 127);
  // sound effects on the kit's top keys: Game Boy pulses first, then the NES's
  hit(3250, 60, 120);                                            // coin
  hit(4500, 61, 110);                                            // jump
  hit(9000, 63, 110);                                            // power up
  hit(11250, 62, 120);                                           // laser
  // the end: a crash, the fanfare, and the chord held
  hit(16000, 49, 127); hit(16000, 36, 127); hit(16000, 64, 120);
  for (int k = 0; k < 3; k++) note(16000, 2500, 4, chords[0][k], 100);
  note(16000, 2500, 2, 36, 100);

  std::stable_sort(ev.begin(), ev.end(), [](const Timed &x, const Timed &y) { return x.at < y.at; });
  std::vector<Timed> samples = ev;
  for (Timed &t : samples) t.at = t.at * SR / 1000;
  std::vector<int16_t> out;
  toPcm(play(true, samples, 20 * SR), out);
  if (!writeWav(wav, out, SR)) return 1;
  return mid && !writeMidi(mid, "Progestertone kit demo", ev) ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc > 2 && !strcmp(argv[1], "kit-demo")) return kitDemo(argv[2], argc > 3 ? argv[3] : nullptr);
  if (argc > 3 && !strcmp(argv[1], "play")) return playFile(argv[2], argv[3]);
  if (argc > 2 && !strcmp(argv[1], "demo")) return demo(argv[2], argc > 3 ? argv[3] : nullptr);
  return checks();
}
