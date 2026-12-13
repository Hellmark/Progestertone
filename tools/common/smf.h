// WAV and Standard MIDI File helpers for the PC tools, header-only.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

// 16-bit stereo, interleaved
static inline bool writeWav(const char *path, const std::vector<int16_t> &out, uint32_t sr) {
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); return false; }
  uint32_t data = (uint32_t)out.size() * 2, br = sr * 4, riff = 36 + data;
  uint16_t pcm = 1, ch = 2, align = 4, bits = 16; uint32_t fmt = 16;
  fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
  fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
  fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
  fwrite(out.data(), 2, out.size(), f);
  fclose(f);
  printf("wrote %s (%.1f s)\n", path, out.size() / 2.0 / sr);
  return true;
}

// A message and when it happens: ms when writing, samples when read
struct Timed { long at; std::vector<uint8_t> b; };

// Format 0, one tick a millisecond: 500 ticks a quarter note at 120 bpm, so a 16th is 125 ticks
static inline bool writeMidi(const char *path, const char *name, const std::vector<Timed> &ev) {
  std::vector<uint8_t> t;
  auto vlq = [&](uint32_t v) {
    uint8_t b[5]; int n = 0;
    do { b[n++] = v & 0x7F; v >>= 7; } while (v);
    while (n--) t.push_back((uint8_t)(b[n] | (n ? 0x80 : 0)));
  };
  size_t nameLen = strlen(name);
  vlq(0); t.insert(t.end(), {0xFF, 0x03, (uint8_t)nameLen}); t.insert(t.end(), name, name + nameLen);
  vlq(0); t.insert(t.end(), {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20});      // 500000 us a quarter note
  long at = 0;
  for (const Timed &e : ev) {
    vlq((uint32_t)(e.at - at)); at = e.at;
    if (e.b[0] == 0xF0) { t.push_back(0xF0); vlq((uint32_t)e.b.size() - 1); t.insert(t.end(), e.b.begin() + 1, e.b.end()); }
    else t.insert(t.end(), e.b.begin(), e.b.end());
  }
  vlq(0); t.insert(t.end(), {0xFF, 0x2F, 0x00});
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); return false; }
  const uint8_t head[] = {'M','T','h','d', 0,0,0,6, 0,0, 0,1, 0x01,0xF4, 'M','T','r','k'};
  uint32_t n = (uint32_t)t.size();
  const uint8_t len[] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n};
  fwrite(head, 1, sizeof head, f); fwrite(len, 1, 4, f); fwrite(t.data(), 1, t.size(), f);
  fclose(f);
  printf("wrote %s (%zu messages)\n", path, ev.size());
  return true;
}

// Every track of a Standard MIDI File (format 0 or 1) merged, with times in
// samples at rate sr, tempo changes followed. Meta events are left out.
static inline bool readMidi(const char *path, uint32_t sr, std::vector<Timed> &out) {
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); return false; }
  std::vector<uint8_t> d;
  for (int c; (c = fgetc(f)) != EOF;) d.push_back((uint8_t)c);
  fclose(f);
  auto be = [&](size_t at, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | d[at + i]; return v; };
  if (d.size() < 14 || memcmp(d.data(), "MThd", 4)) { fprintf(stderr, "%s: not a MIDI file\n", path); return false; }
  int tracks = (int)be(10, 2), division = (int)be(12, 2);
  if (division & 0x8000) { fprintf(stderr, "%s: SMPTE time isn't supported\n", path); return false; }
  struct Ev { uint64_t tick; std::vector<uint8_t> b; uint32_t tempo; };   // tempo != 0: a tempo change
  std::vector<Ev> ev;
  size_t at = 8 + be(4, 4);
  for (int t = 0; t < tracks && at + 8 <= d.size(); t++) {
    size_t end = at + 8 + be(at + 4, 4), p = at + 8;
    bool ok = !memcmp(&d[at], "MTrk", 4) && end <= d.size();
    uint64_t tick = 0; uint8_t status = 0;
    auto vlq = [&]() { uint32_t v = 0; uint8_t c; do { c = d[p++]; v = v << 7 | (c & 0x7F); } while ((c & 0x80) && p < end); return v; };
    while (ok && p < end) {
      tick += vlq();
      uint8_t b = d[p];
      if (b == 0xFF) {                                    // meta: only tempo matters
        uint8_t type = d[p + 1]; p += 2; uint32_t n = vlq();
        if (type == 0x51 && n == 3) ev.push_back({tick, {}, (uint32_t)be(p, 3)});
        p += n;
      } else if (b == 0xF0 || b == 0xF7) {                // SysEx, whole (an F7 escape as it is)
        p++; uint32_t n = vlq();
        std::vector<uint8_t> m; if (b == 0xF0) m.push_back(0xF0);
        m.insert(m.end(), d.begin() + p, d.begin() + p + n); p += n;
        ev.push_back({tick, m, 0});
      } else {
        if (b & 0x80) { status = b; p++; }
        int need = ((status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0) ? 1 : 2;
        std::vector<uint8_t> m = {status};
        for (int i = 0; i < need; i++) m.push_back(d[p++]);
        ev.push_back({tick, m, 0});
      }
    }
    at = end;
  }
  std::stable_sort(ev.begin(), ev.end(), [](const Ev &a, const Ev &b) { return a.tick < b.tick; });
  double usPerTick = 500000.0 / division, now = 0;
  uint64_t lastTick = 0;
  for (const Ev &e : ev) {
    now += (e.tick - lastTick) * usPerTick * sr / 1e6; lastTick = e.tick;
    if (e.tempo) { usPerTick = (double)e.tempo / division; continue; }
    out.push_back({std::lround(now), e.b});
  }
  return true;
}
