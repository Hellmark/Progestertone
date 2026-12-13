// PC checks for the perform layer's MIDI logic (firmware/main/perform.cpp), against a stand-in for
// the chips that records what reaches it and when: pass-through, sustain pedal, scale, chords,
// the arpeggiator on the internal clock and on MIDI clock, instruments and their macros, the kit
// of drums and effects, and presets.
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

static void fresh() { perform_init(true, 1, 5, 10); spy_clear(); }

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
  in({0xB0, PERFORM_CC_SAVE, 127}); in({0xB0, PERFORM_CC_KIT_CHANNEL, 10});
  step();
  expect(spy.empty(), "nor CC111 and CC112");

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

  // ---- the kit, on channel 10: drums on the triangle and noise, effects on the pulses
  auto onsOn = [](int ch, long t0) {
    std::string s;
    for (const Note &n : notes(t0)) if (n.on && n.ch == ch) s += std::to_string(n.note) + "@" + std::to_string(n.at - t0) + " ";
    return s;
  };
  auto wasDefaulted = [](int ch, int num) {
    for (const SpyEvent &e : spy) if (e.kind == SpyEvent::DEFAULT_CC && e.b[0] == ch && e.b[1] == num) return true;
    return false;
  };
  fresh();
  in({0x99, 36, 127}); run(12 * FRAME);
  expect(onsOn(2, 0) == "52@0 46@800 41@1600 37@2400 34@3200 32@4800 ", "kick: the triangle drops a note a frame", onsOn(2, 0));
  expect(onsOn(3, 0) == "47@0 " && ccValues(3, 7).size() && ccValues(3, 7)[0] == 98, "kick: a click of noise at level 9", onsOn(3, 0));
  expect(list(ccValues(2, 75)) == "127 " && list(ccValues(2, 1)) == "0 ", "the kit holds its voice's envelope at full, vibrato off");
  v = notes();
  bool ended = !v.back().on && v.back().ch == 2 && v.back().note == 32 && v.back().at == 8000;
  expect(ended && wasDefaulted(2, 75) && wasDefaulted(3, 75) && wasDefaulted(3, 70), "when it ends, the voices get the player's settings back (here the engines' own)", show(v));
  expect(ccValues(9, 7).empty() && onsOn(9, 0).empty(), "nothing on the kit's own channel reaches the chips");

  fresh();
  in({0x99, 42, 127}); run(4 * FRAME); in({0x99, 42, 64}); run(4 * FRAME);
  expect(list(ccValues(3, 7)) == "104 98 93 127 52 50 47 127 ", "closed hat: the level falls a step a frame, velocity scales it", list(ccValues(3, 7)));
  in({0xB9, 7, 64}); in({0x99, 42, 127}); run(4 * FRAME);
  expect(ccValues(3, 7)[8] == 52, "CC7 on the kit's channel is the kit's volume", list(ccValues(3, 7)));

  fresh();
  in({0x99, 49, 127}); run(FRAME); in({0x99, 36, 127}); in({0x99, 38, 127}); run(FRAME);
  expect(onsOn(3, 0) == "50@0 47@800 ", "a kick's click doesn't cut a crash short; a snare does", onsOn(3, 0));
  expect(onsOn(2, 0) == "52@800 ", "and a snare's thump doesn't cut the kick", onsOn(2, 0));
  fresh();
  in({0x92, 45, 100}); in({0x99, 36, 127}); step(); in({0x92, 48, 100}); run(12 * FRAME);
  v = notes();
  std::string tri;
  for (const Note &n : v) if (n.ch == 2) tri += std::string(n.on ? "on " : "off ") + std::to_string(n.note) + "@" + std::to_string(n.at) + " ";
  expect(tri == "on 45@0 off 45@0 on 52@0 off 52@800 on 46@800 off 46@1600 on 41@1600 off 41@2400 on 37@2400 off 37@3200 on 34@3200 "
                "off 34@4800 on 32@4800 off 32@8000 on 45@8000 on 48@8000 ",
         "the kick borrows the triangle: the bass stops, keys played meanwhile wait, and all come back after", tri);

  fresh();
  in({0xC9, 1}); in({0x99, 38, 127}); run(2 * FRAME);
  expect(onsOn(6, 0) == "55@0 50@800 " && onsOn(7, 0) == "47@0 " && onsOn(2, 0).empty(), "kit program 1: the drums play on the Game Boy's wave and noise", onsOn(6, 0));
  expect(list(ccValues(6, 70)) == "64 ", "and the wave plays a sine for them");

  fresh();
  in({0x99, 60, 127}); run(6 * FRAME); in({0x99, 72, 127}); run(6 * FRAME);
  expect(onsOn(0, 0) == "81@0 88@3200 93@4800 100@8000 ", "coin on the pulses, and an octave up one octave higher", onsOn(0, 0));
  perform_init(false, 1, 5, 10); spy_clear();
  in({0x99, 62, 127}); run(2 * FRAME);
  expect(onsOn(1, 0) == "96@0 93@800 " && onsOn(0, 0).empty(), "with duo mode off, effects play on pulse 2", onsOn(1, 0));

  fresh();
  in({0xB0, PERFORM_CC_KIT_CHANNEL, 0}); in({0x99, 36, 100}); step();
  expect(spy.size() == 1 && spy[0].b[0] == 0x99, "CC111 0: no kit, channel 10 passes through");
  in({0xB3, PERFORM_CC_KIT_CHANNEL, 12}); spy_clear(); long tk = spy_now(); in({0x9B, 42, 127}); in({0x99, 42, 127}); step();
  expect(onsOn(3, tk) == "50@0 " && notes().size() == 2 && notes()[1].ch == 9, "CC111 12 on any channel: the kit moves to 12, 10 plays as before", show(notes()));
  in({0x90, 60, 100}); run(4 * FRAME); spy_clear(); in({0xB0, PERFORM_CC_KIT_CHANNEL, 1}); step();
  v = notes();
  expect(v.size() == 1 && !v[0].on && v[0].note == 60 && v[0].ch == 0, "a channel becoming the kit's lets its notes go first", show(v));

  fresh();
  in({0x99, 49, 127}); run(FRAME); spy_clear();
  in({0xB0, CHIPS_CC_NES_CHANNEL, 9}); step();
  bool before = spy.size() > 2 && spy.back().b[1] == CHIPS_CC_NES_CHANNEL && list(ccValues(3, 7)) == "127 ";
  expect(before, "moving an engine ends the kit's sounds and gives the voices back first");
  fresh();
  in({0x99, 49, 127}); run(FRAME); perform_all_notes_off(); step(); spy_clear(); run(20 * FRAME);
  expect(spy.empty(), "all notes off stops the kit for good");
  fresh();
  in({0x99, 49, 127}); run(FRAME); spy_clear();
  perform_knob(SYNTH_KNOB_DECAY, 1000); step();
  expect(spy[0].kind == SpyEvent::KNOB && list(ccValues(3, 75)) == "127 ", "the decay knob doesn't reach a sounding kit voice");
  bool namesOk = !strcmp(perform_drum_name(36), "Kick") && !strcmp(perform_drum_name(48), "High mid tom") &&
                 !strcmp(perform_drum_name(24), "High mid tom") && !strcmp(perform_drum_name(60), "Coin") && !strcmp(perform_drum_name(74), "Laser");
  expect(namesOk, "kit names: General MIDI drums, lower keys two octaves up, effects every octave");

  // ---- presets: programs 16-31
  fresh();
  in({0xC0, 1}); in({0xB0, 70, 32}); in({0xB0, 75, 100}); in({0xB0, PERFORM_CC_ARP_MODE, z(1, 6)}); in({0xB0, PERFORM_CC_CHORD, z(2, 14)});
  in({0xB0, PERFORM_CC_SAVE, 127}); step();
  int slot; uint8_t saved[PERFORM_PRESET_SIZE];
  expect(!perform_preset_saved(&slot, saved), "CC112 saves nothing until a preset has been chosen");
  spy_clear();
  in({0xB0, PERFORM_CC_SAVE, 0}); in({0xC0, 16}); step();
  expect(spy.empty(), "an empty preset keeps the settings as they are");
  in({0xB0, PERFORM_CC_SAVE, 127}); in({0xB0, PERFORM_CC_SAVE, 127}); step();
  const uint8_t want[PERFORM_PRESET_SIZE] = {1, 1, 1, 3, 1, 2, 0xFF, 127, 0xFF, 32, 100, 0xFF, 0xFF, 0, 0, 0};
  bool got = perform_preset_saved(&slot, saved);
  expect(got && slot == 0 && !memcmp(saved, want, sizeof want), "CC112 saves the channel's settings into it, for the flash");
  expect(!perform_preset_saved(&slot, saved), "held down, it saves once");
  in({0xC0, 2}); in({0xB0, PERFORM_CC_SAVE, 0}); in({0xB0, PERFORM_CC_SAVE, 127}); step();
  expect(perform_preset_saved(&slot, saved) && slot == 0 && saved[1] == 2, "choosing an instrument keeps the preset chosen: saving again changes it");

  fresh();
  perform_preset_load(3, want);
  uint8_t bad[PERFORM_PRESET_SIZE] = {1, 40};
  perform_preset_load(4, bad);
  in({0xC4, 19}); step();
  expect(list(ccValues(4, 70)) == "32 " && list(ccValues(4, 75)) == "127 ", "program 19 on channel 5: preset 4 from the flash (Pluck, duty 12.5 %)",
         list(ccValues(4, 70)) + "| " + list(ccValues(4, 75)));
  spy_clear(); long tq = spy_now(); in({0x94, 60, 100}); run(6000 + 10);
  expect(ons(notes(), tq) == "60@0 63@6000 ", "and its arpeggio on a minor chord", ons(notes(), tq));
  in({0x84, 60, 0}); run(6000); spy_clear();
  in({0xC4, 20}); step();
  expect(spy.empty(), "a preset with bad data is left empty");
  in({0xC4, 0}); step(); spy_clear();
  in({0xC4, 19}); in({0x94, 60, 100}); step();
  expect(!ccValues(4, 7).empty() && list(ccValues(4, 75)) == "127 ", "chosen again later, it comes back", list(ccValues(4, 75)));

  // ---- the view a display reads
  fresh();
  perform_view_t pv;
  perform_view(&pv);
  expect(pv.ch[0].cc7 == 127 && pv.ch[0].cc75 == 64 && pv.ch[0].preset == -1 && pv.ch[0].octaves == 1 && pv.bpm == 120 &&
         pv.kit_channel == 10 && pv.nes_channel == 1 && pv.gb_channel == 5, "view at power-on; unset CCs as the engine starts");
  in({0xB2, 7, 90}); in({0xB2, 104, z(2, 6)}); in({0xB2, 108, z(3, 11)}); in({0xB2, 110, 40}); in({0xC2, 18});
  in({0xB9, 7, 33}); in({0xC9, 2}); in({0xB0, 102, 3});
  step();
  perform_view(&pv);
  expect(pv.ch[2].cc7 == 90 && pv.ch[2].arp == 2 && pv.scale == 3 && pv.bpm == 100 && pv.ch[2].program == 18 && pv.ch[2].preset == 2 &&
         pv.kit_volume == 33 && pv.kit_program == 2 && pv.nes_channel == 3,
         "view after the player's messages: volume, arp, scale, tempo, preset, kit, NES channel");
  in({0xB2, 112, 127}); in({0xB2, 112, 0}); step();
  perform_view(&pv);
  expect(pv.presets_set == 0x0004, "and the preset saved into shows as set");

  printf(fails ? "%d FAILED\n" : "all logic checks passed\n", fails);
  return fails;
}
