// PC checks for the perform layer's MIDI logic (firmware/main/perform.cpp), against a stand-in for
// the chips that records what reaches it and when: pass-through, sustain pedal, scale, chords,
// the arpeggiator on the internal clock and on MIDI clock, instruments and their macros.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "perform.h"
#include "spy_chips.h"

static const int SR = SYNTH_SAMPLE_RATE;
static const int FRAME = SR / 60;
static int fails = 0;

static void expect(bool ok, const char *what, const std::string &got = "") {
  printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what, got.empty() ? "" : "  got: ", got.c_str());
  if (!ok) fails++;
}

static void in(std::initializer_list<int> b, synth_src_t src = SYNTH_SRC_TRS) {
  uint8_t m[3] = {}; int n = 0;
  for (int x : b) m[n++] = (uint8_t)x;
  perform_midi(src, m, n);
}
static void run(long n) { int32_t l, r; for (long i = 0; i < n; i++) perform_render(&l, &r); }
static void step() { run(1); }   // the queue is read at the start of the next sample

// zone i of n, as perform.cpp reads a CC
static int z(int i, int n) { return (i * 128 + n - 1) / n; }

struct Note { long at; bool on; int ch, note, vel; };
static std::vector<Note> notes(long from = 0) {
  std::vector<Note> v;
  for (const SpyEvent &e : spy) {
    if (e.kind != SpyEvent::MIDI || e.at < from) continue;
    int t = e.b[0] & 0xF0;
    if (t == 0x90 && e.b[2]) v.push_back({e.at, true, e.b[0] & 15, e.b[1], e.b[2]});
    else if (t == 0x80 || t == 0x90) v.push_back({e.at, false, e.b[0] & 15, e.b[1], 0});
  }
  return v;
}
static std::string show(const std::vector<Note> &v) {
  std::string s;
  for (const Note &n : v) s += std::to_string(n.at) + (n.on ? " on " : " off ") + std::to_string(n.note) + ", ";
  return s;
}
// note-ons only, as "note@time", time counted from t0
static std::string ons(const std::vector<Note> &v, long t0 = 0) {
  std::string s;
  for (const Note &n : v) if (n.on) s += std::to_string(n.note) + "@" + std::to_string(n.at - t0) + " ";
  return s;
}
static std::vector<int> ccValues(int ch, int num, long from = 0) {
  std::vector<int> v;
  for (const SpyEvent &e : spy)
    if (e.kind == SpyEvent::MIDI && e.at >= from && e.b[0] == (0xB0 | ch) && e.b[1] == num) v.push_back(e.b[2]);
  return v;
}
static std::string list(const std::vector<int> &v) { std::string s; for (int x : v) s += std::to_string(x) + " "; return s; }

static void fresh() { perform_init(true, 1, 5); spy_clear(); }

int main() {
  // ---- pass-through: with nothing set, what comes in goes out as it came, from the same source
  fresh();
  in({0x90, 60, 100}, SYNTH_SRC_BLE); in({0xB0, 74, 33}); in({0xE0, 0, 70}); in({0xF0, 0x7F, 0x7F}); in({0x04, 0x01, 0x00});
  in({0x80, 60, 64}, SYNTH_SRC_BLE);
  step();
  bool same = spy.size() == 6 && spy[0].b == std::vector<uint8_t>{0x90, 60, 100} && spy[0].src == SYNTH_SRC_BLE &&
              spy[1].b == std::vector<uint8_t>{0xB0, 74, 33} && spy[2].b == std::vector<uint8_t>{0xE0, 0, 70} &&
              spy[3].b == std::vector<uint8_t>{0xF0, 0x7F, 0x7F} && spy[5].b[0] == 0x80 && spy[5].b[1] == 60 && spy[5].src == SYNTH_SRC_BLE;
  expect(same, "with nothing set, MIDI passes through from its own source");
  in({0xB0, PERFORM_CC_ARP_MODE, 0}); in({0xB0, PERFORM_CC_SCALE, 0}); in({0xB0, PERFORM_CC_TEMPO, 60}); in({0xC0, 0});
  in({0xF8}); in({0xFA});
  spy_clear(); step();
  expect(spy.empty(), "CC104-110, Program Change and clock are not passed on");

  // ---- sustain pedal
  fresh();
  in({0x90, 60, 100}); in({0xB0, 64, 127}); in({0x80, 60, 0}); run(100);
  bool held = notes().size() == 1;
  in({0xB0, 64, 0}); step();
  std::vector<Note> v = notes();
  expect(held && v.size() == 2 && !v[1].on && v[1].note == 60, "sustain pedal holds a released key until it lifts", show(v));
  in({0xB0, 64, 127}); in({0x90, 62, 100}); in({0x80, 62, 0}); in({0x90, 62, 90}); step();
  v = notes();
  expect(v.size() == 5 && !v[3].on && v[4].on && v[4].note == 62, "a held key played again starts over", show(v));
  in({0xB0, 64, 0}); in({0x80, 62, 0}); step();

  // ---- scale: D major; keys outside it go to the nearest note in it, a tie going down
  fresh();
  in({0xB0, PERFORM_CC_SCALE, z(1, 11)}); in({0xB0, PERFORM_CC_ROOT, z(2, 12)});
  in({0x90, 60, 100}); in({0x80, 60, 0}); in({0x90, 65, 100}); in({0x80, 65, 0}); in({0x90, 66, 100}); in({0x80, 66, 0});
  in({0x93, 61, 100}); in({0x83, 61, 0});            // channel 4 is the NES noise: notes are rates there
  step();
  expect(ons(notes()) == "59@0 64@0 66@0 61@0 ", "D major: C->B, F->E, F# stays; noise channel untouched", ons(notes()));
  v = notes();
  expect(!v[1].on && v[1].note == 59, "the key's note-off goes to the note it was moved to", show(v));
  in({0xB0, PERFORM_CC_SCALE, z(9, 11)}); in({0xB0, PERFORM_CC_ROOT, 0});   // C minor pentatonic: C Eb F G Bb
  spy_clear(); long tp = spy_now();
  for (int k = 60; k < 72; k++) { in({0x90, k, 100}); in({0x80, k, 0}); }
  step();
  expect(ons(notes(), tp) == "60@0 60@0 63@0 63@0 63@0 65@0 65@0 67@0 67@0 70@0 70@0 70@0 ", "C minor pentatonic over an octave", ons(notes(), tp));

  // ---- chord with the arpeggiator off: the chip chord, a note a frame, tied
  fresh();
  in({0xB0, PERFORM_CC_CHORD, z(1, 14)});            // major
  in({0x90, 60, 100}); run(4 * FRAME + 10);
  expect(ons(notes()) == "60@0 64@800 67@1600 60@2400 64@3200 ", "major chord on C: C E G a frame each", ons(notes()));
  v = notes();
  bool tied = true;
  for (size_t i = 1; i + 1 < v.size(); i += 2) tied &= !v[i].on && v[i + 1].on && v[i].at == v[i + 1].at;
  expect(tied, "each step lets the last note go as the next starts");
  in({0x80, 60, 0}); step();
  v = notes();
  expect(!v.back().on && v.back().note == 64, "letting go stops the chord", show(v));
  fresh();
  in({0xB0, PERFORM_CC_CHORD, z(12, 14)});           // scale triad, C major (no scale chosen)
  in({0x90, 62, 100}); run(2 * FRAME + 10); in({0x80, 62, 0}); step();
  expect(ons(notes()) == "62@0 65@800 69@1600 ", "scale triad on D in C major: D F A", ons(notes()));

  // ---- arpeggiator on the internal clock, 120 bpm: a 1/16 is 6 clocks of 1000 samples
  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(1, 6)});          // up
  in({0x90, 60, 100}); run(10); in({0x90, 64, 100}); run(3 * 6000 + 10);
  v = notes();
  expect(ons(v) == "60@0 64@6000 60@12000 64@18000 ", "up, 1/16 at 120 bpm: a step every 6000 samples, from the first key", ons(v));
  expect(!v[1].on && v[1].at == 4500, "a tempo step sounds for 3/4 of the step", show(v));
  long tr = spy_now();
  in({0x80, 60, 0}); in({0x80, 64, 0}); run(12000);
  expect(ons(notes(tr)).empty() && !notes().back().on, "letting go of every key stops the arpeggio", show(notes(tr)));

  fresh();
  in({0x90, 60, 100}); in({0x90, 64, 100}); in({0x90, 67, 100}); step();
  long t0 = spy_now();
  in({0xB0, PERFORM_CC_ARP_MODE, z(3, 6)});          // up and down, turned on with keys held
  run(5 * 6000 + 10);
  v = notes(t0);
  expect(ons(v, t0) == "60@0 64@6000 67@12000 64@18000 60@24000 64@30000 ", "up and down over held keys, the ends once", ons(v, t0));
  expect(v.size() >= 3 && !v[0].on && !v[1].on && !v[2].on, "turning the arpeggiator on stops the held keys sounding first", show(v));
  t0 = spy_now();
  in({0xB0, PERFORM_CC_ARP_MODE, 0}); step();
  v = notes(t0);
  expect(ons(v, t0) == "60@0 64@0 67@0 ", "turning it off gives the held keys back", ons(v, t0));

  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(5, 6)});          // as played
  in({0xB0, PERFORM_CC_ARP_OCTAVES, z(1, 4)});       // two octaves
  in({0xB0, 64, 127}); in({0x90, 67, 100}); in({0x90, 60, 100}); in({0x90, 64, 100});
  in({0x80, 67, 0}); in({0x80, 60, 0}); in({0x80, 64, 0});   // the pedal keeps them
  run(6 * 6000 + 10);
  expect(ons(notes()) == "67@0 60@6000 64@12000 79@18000 72@24000 76@30000 67@36000 ", "as played, two octaves, latched by the pedal", ons(notes()));
  in({0xB0, 64, 0}); run(12000);
  v = notes();
  expect(!v.back().on, "lifting the pedal stops it", show(v));

  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(2, 6)});          // down
  in({0xB0, PERFORM_CC_TEMPO, 0});                   // 60 bpm: a 1/16 is 12000
  in({0xB0, PERFORM_CC_ARP_RATE, z(1, 10)});         // 1/8: 24000
  in({0x90, 60, 100}); run(24000 + 10); in({0x90, 72, 100}); run(2 * 24000 + 10);
  expect(ons(notes()) == "60@0 60@24000 72@48000 60@72000 ", "down, 1/8 at 60 bpm, and a key added mid-way", ons(notes()));

  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(4, 6)});          // random
  in({0xB0, PERFORM_CC_ARP_RATE, z(9, 10)});         // every frame
  in({0x90, 60, 100}); in({0x90, 62, 100}); in({0x90, 64, 100}); in({0x90, 65, 100}); run(40 * FRAME);
  v = notes();
  bool okRandom = true; int last = -1, count = 0;
  for (const Note &n : v) if (n.on) { okRandom &= n.note != last && (n.note == 60 || n.note == 62 || n.note == 64 || n.note == 65); last = n.note; count++; }
  expect(okRandom && count >= 40, "random, every frame: only held notes, never one twice running", std::to_string(count));

  // ---- arpeggiator on MIDI clock: 240 bpm (500 samples a clock), Start, a 1/8 is 12 clocks
  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(1, 6)});
  in({0xB0, PERFORM_CC_ARP_RATE, z(1, 10)});
  long t = 0, stopAt = 40000;
  auto until = [&](long end) {
    while (t < end) {
      if (t % 500 == 0 && t < stopAt) in({0xF8});
      if (t == 10250) in({0xFA});
      if (t == 10300) { in({0x90, 60, 100}); in({0x90, 67, 100}); }
      step(); t++;
    }
  };
  until(10300); t0 = spy_now(); until(40000);
  expect(ons(notes(), t0) == "60@0 67@6200 60@12200 67@18200 60@24200 ", "on MIDI clock after Start: plays at once, skips a downbeat too close, then on the 1/8 grid", ons(notes(), t0));
  until(70000);
  v = notes(t0 + 30000);
  bool okFree = v.size() >= 4;
  long prev = -1;
  for (const Note &n : v) if (n.on) { if (prev >= 0) okFree &= std::labs(n.at - prev - 6000) <= 30; prev = n.at; }
  expect(okFree, "when the clock stops, the arpeggio carries on at the tempo it had", ons(v, t0));

  // ---- instruments
  fresh();
  in({0xB0, 75, 100});
  in({0xC0, 1}); step();                             // Pluck
  expect(list(ccValues(0, 75)) == "100 127 ", "an instrument with a volume macro holds the hardware envelope at sustain", list(ccValues(0, 75)));
  t0 = spy_now(); spy_clear();
  in({0x90, 69, 100}); run(14 * FRAME + 10);
  expect(list(ccValues(0, 7)) == "123 114 104 98 93 87 80 73 66 ", "Pluck: the volume macro falls to a quarter and holds", list(ccValues(0, 7)));
  spy_clear(); t0 = spy_now();
  in({0xB0, 75, 30}); in({0x80, 69, 0}); run(6 * FRAME);
  v = notes();
  expect(list(ccValues(0, 7)) == "57 46 33 0 " && v.size() == 1 && !v[0].on && v[0].at - t0 > 2 * FRAME && v[0].at - t0 <= 4 * FRAME,
         "when the key is let go, Pluck fades out and then the note stops", list(ccValues(0, 7)) + "| " + show(v));
  expect(ccValues(0, 75).empty(), "CC75 sent during an instrument is kept for later, not sent");
  spy_clear();
  in({0xC0, 0}); step();
  expect(list(ccValues(0, 7)) == "127 " && list(ccValues(0, 75)) == "30 ", "back to no instrument: the player's volume and decay come back", list(ccValues(0, 7)) + "| " + list(ccValues(0, 75)));
  in({0xC4, 3}); step(); spy_clear();               // PWM on channel 5, never given a duty
  in({0xC4, 0}); step();
  bool defaulted = spy.size() == 1 && spy[0].kind == SpyEvent::DEFAULT_CC && spy[0].b[0] == 4 && spy[0].b[1] == 70;
  expect(defaulted, "a duty the player never set goes back to each engine's own");

  fresh();
  in({0xC0, 6}); in({0x90, 60, 100}); step(); long tn = spy_now() - 1; run(12 * FRAME);
  std::vector<int> bends;
  for (const SpyEvent &e : spy) if (e.kind == SpyEvent::MIDI && e.b[0] == 0xE0 && e.at >= tn) bends.push_back(e.b[1] | e.b[2] << 7);
  expect(list(bends) == "0 1024 2048 3072 4096 5120 6144 7168 8192 ", "Rise: the pitch macro slides up two semitones into the note and stops", list(bends));
  spy_clear();
  in({0xE0, 0, 96}); step();                         // the player bends up a semitone: added to the macro
  bends.clear();
  for (const SpyEvent &e : spy) if (e.kind == SpyEvent::MIDI && e.b[0] == 0xE0) bends.push_back(e.b[1] | e.b[2] << 7);
  expect(list(bends) == "12288 ", "the player's bend adds to the pitch macro", list(bends));

  fresh();
  in({0xC0, 4}); in({0x90, 60, 100}); run(4 * FRAME);
  expect(ons(notes()) == "72@0 60@1600 ", "Blip: an octave up for two frames, then the note", ons(notes()));

  fresh();
  in({0xC0, 1});
  in({0xB0, PERFORM_CC_ARP_MODE, z(1, 6)});
  in({0x90, 60, 100}); in({0x90, 64, 100}); run(6000 + 100);
  std::vector<int> vol = ccValues(0, 7);
  int restarts = 0;
  for (size_t i = 1; i < vol.size(); i++) if (vol[i] == 127 && vol[i - 1] < 127) restarts++;
  expect(restarts == 1, "each tempo step of the arpeggio starts the instrument again", list(vol));

  fresh();
  in({0xC0, 1}); step(); spy_clear();
  perform_knob(SYNTH_KNOB_DECAY, 2000); step();
  bool knobOk = spy.size() >= 2 && spy[0].kind == SpyEvent::KNOB && list(ccValues(0, 75)) == "127 ";
  expect(knobOk, "the decay knob doesn't undo an instrument's held envelope");
  in({0xC0, 0}); spy_clear(); step();
  expect(list(ccValues(0, 75)) == std::to_string(2000 >> 5) + " ", "after the instrument, the knob's decay comes back", list(ccValues(0, 75)));

  // ---- stopping everything
  fresh();
  in({0xB0, PERFORM_CC_ARP_MODE, z(1, 6)}); in({0xB0, 64, 127}); in({0x90, 60, 100}); in({0x80, 60, 0}); run(100);
  perform_all_notes_off(); step(); spy_clear(); run(20000);
  expect(notes().empty(), "all notes off stops a latched arpeggio for good");
  in({0x90, 60, 100}); in({0xB0, 123, 0}); step(); spy_clear(); run(20000);
  expect(notes().empty(), "CC123 stops the channel's arpeggio");

  printf(fails ? "%d FAILED\n" : "all logic checks passed\n", fails);
  return fails;
}
