// See credits.hpp.
#include "game/credits.hpp"

#include "game/force.hpp"
#include "game/frame_end.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "nu2/numath.hpp"
#include "game/level_cbs.hpp"
#include "game/music.hpp"
#include "game/options.hpp"
#include "game/sfx.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "nu2/nufile.hpp"

#include <cstdio>
#include <cstdlib>

namespace lsw {

float g_fade_randoms[6] = {};  // DAT_80409160..74

namespace {

CreditsState g_credits;

// nufpar's line reader (80006398) and word reader (800068F4), as gametext.cpp's: lines with content only, ';' starts
// a comment, blanks and commas separate words, quotes group and are dropped.
struct Parser {
  const std::vector<char>& d;
  std::size_t at = 0;
  std::string line;
  std::size_t tok = 0;
  bool next_line() {
    for (;;) {
      if (at >= d.size()) return false;
      line.clear(), tok = 0;
      bool content = false, quote = false;
      for (;;) {
        const char c = at < d.size() ? d[at++] : '\0';
        if (c == '\0') return content;
        if (c == '\r') {
          if (at < d.size()) ++at;
          break;
        }
        if (c == '\n') break;
        if (c == '"') quote = !quote, content = true, line += c;
        else if (c == ';' && !quote) {
          while (at < d.size() && d[at] != '\n') ++at;
          if (at < d.size()) ++at;
          break;
        } else {
          if (c != ' ' && c != '\t') content = true;
          line += c;
        }
      }
      if (content) return true;
    }
  }
  std::string token() {
    std::string out;
    bool quote = false, seen = false;
    while (tok < line.size()) {
      const char c = line[tok];
      if ((c == ' ' || c == '\t' || c == ',') && !quote) {
        if (!out.empty() || seen) return out;
      } else if (c == '"') {
        quote = !quote, seen = true;
      } else {
        out += c;
      }
      ++tok;
    }
    return out;
  }
};

int atoi_nu(const char* s) {  // nustring 80007FF8
  int sign = 0, v = 0;
  if (*s == '-') sign = -1, ++s;
  while (unsigned(*s - '0') < 10) v = v * 10 + (*s++ - '0');
  return sign ? v * sign : v;
}

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_CREDITS") != nullptr;  // (not in the original)
  return t;
}

}  // namespace

CreditsState& Credits() { return g_credits; }

// CreditBufferAlloc (8010BD44, credits.c): the file by DAT_8040B100 (3 italian, 1 french, 4 spanish, 6 dutch, else
// english). Per line (80006398) with a first word (800068F4, +0x30A): the record's type byte (+0x14) = 80007FF8(word);
// the first line's record is the 0x30000-byte block's start (world +0x184 .. +0x188: "Buffer not big enough" / "No
// buffer" otherwise), each next one 0x18 bytes on (a line without a first word still takes a slot). With a second word,
// by type (y = the running height, from 0.0, DAT_801AA2B0):
//   0 (heading): y += 0.1333 unless the previous slot's type is 1; text, x 0.0, size 0.4, colour ff bf 00 01; then
//      y += 0.1333 + 0.1;
//   1 (name): y += 0.2 when the previous slot's type isn't 0; text, x 0.0, size 0.6, colour 00 ff 00 01; y += 0.2;
//   2: text, x -0.015, size 0.35, colour 00 7f ff 09; y unchanged;
//   3: text, x 0.015, size 0.4, colour ff ff 00 03; y += 0.1333;
//   4: text, x 0.0, size 0.45, colour 00 ff ff 01; y += 0.15;
//   others: nothing.
// The text is a copy in the buffer (16-aligned, 80007BFC + 1 bytes), none (0) when empty. After every line
// DAT_8040A750 = y + 2.2 (the scroll's length).
void CreditBufferAlloc() {
  CreditsState& cs = g_credits;
  cs.lines.clear();
  cs.buffer = false;
  const char* name = g_language == 3   ? "stuff\\italian_credits.txt"
                     : g_language == 1 ? "stuff\\french_credits.txt"
                     : g_language == 4 ? "stuff\\spanish_credits.txt"
                     : g_language == 6 ? "stuff\\dutch_credits.txt"
                                       : "stuff\\english_credits.txt";
  const int size = NuFileSize(name);  // (80006C78: nufpar open; none: nothing)
  if (size <= 0) {
    if (trace()) std::fprintf(stderr, "[credits] %s not found\n", name);
    return;
  }
  std::vector<char> data(std::size_t(size), '\0');
  NuFileLoadBuffer(name, data.data(), size);
  Parser p{data};
  float y = 0.0f;       // fVar3 (DAT_801AA2B0)
  cs.total = 0.0f;      // (DAT_8040A750 = fVar2 = 0.0 before the first line)
  while (p.next_line()) {
    cs.buffer = true;  // (the block taken at the first line: the world's 0x30000 bytes, assumed enough)
    cs.lines.emplace_back();
    CreditLine& r = cs.lines.back();
    const CreditLine* prev = cs.lines.size() > 1 ? &cs.lines[cs.lines.size() - 2] : nullptr;  // puVar14
    const std::string first = p.token();
    if (!first.empty()) {
      r.type = int(std::int8_t(atoi_nu(first.c_str())));
      const std::string text = p.token();
      if (!text.empty()) {
        float step = 0.0f;
        bool advance = true;
        auto fill = [&](float x, float sz, std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d) {
          r.filled = true;
          r.text = text, r.has_text = !text.empty();
          r.x = x, r.y = y, r.size = sz;
          r.c[0] = a, r.c[1] = b, r.c[2] = c, r.c[3] = d;
        };
        switch (r.type) {
          case 0:
            if (!prev || prev->type != 1) y += 0.13333333f;  // DAT_801AA2B4
            fill(0.0f, 0.4f, 0xFF, 0xBF, 0x00, 1);
            y += 0.13333333f + 0.1f;  // (+ DAT_801AA2BC)
            advance = false;
            break;
          case 1:
            if (prev && prev->type != 0) y += 0.2f;  // DAT_801AA2C0
            fill(0.0f, 0.6f, 0x00, 0xFF, 0x00, 1);
            step = 0.2f;
            break;
          case 2:
            fill(-0.015f, 0.35f, 0x00, 0x7F, 0xFF, 9);
            advance = false;
            break;
          case 3:
            fill(0.015f, 0.4f, 0xFF, 0xFF, 0x00, 3);
            step = 0.13333333f;
            break;
          case 4:
            fill(0.0f, 0.45f, 0x00, 0xFF, 0xFF, 1);
            step = 0.15f;  // DAT_801AA2D8
            break;
          default:
            advance = false;
        }
        if (advance) y += step;
      }
    }
    cs.total = y + 2.2f;  // DAT_8040A750 (DAT_801AA2DC)
  }
  if (trace()) {
    int filled = 0;
    for (const CreditLine& l : cs.lines) filled += l.filled;
    std::fprintf(stderr, "[credits] %s: %d lines (%d with text), length %.3f\n", name, int(cs.lines.size()), filled,
                 cs.total);
    if (std::getenv("LSW_TRACE_CREDITS")[0] == '2')
      for (const CreditLine& l : cs.lines)
        std::fprintf(stderr, "[credits]   type %d y %.3f x %.3f size %.2f %02X%02X%02X%02X \"%s\"\n", l.type, l.y, l.x,
                     l.size, l.c[0], l.c[1], l.c[2], l.c[3], l.text.c_str());
  }
}

void CreditsStart() {  // 8010C8C8
  CreditBufferAlloc();  // (world +0x184 / +0x188)
  if (GamePrevLevel() != 0x7A) FadeColoursReset();  // (DAT_804093B4)
  g_credits.end_clock = 0.0f;  // DAT_8040B0E8 = DAT_801AA318
  g_credits.fade = 1.0f;       // DAT_8040B0E4 = DAT_801AA314
  g_credits.scroll = 0.0f;     // DAT_8040B0E0 = DAT_801AA318
}

// The credits menu (26): draw 800B370C = 8010C570(DAT_8040B0E0, DAT_8040B0EC), update 800B2BB4. The phase is the level
// end states' first byte (DAT_8040B060[0]): 0 the scroll, 1..3 the closing texts.
namespace {
constexpr float kCreditsTime = 120.0f;  // DAT_80409920 (the scroll's length in seconds)
float music_volume() {  // 800B9D44(803E029C): +3 / 10 x +4 / 10 (DAT_801A19E8 10)
  return float(g_options.b[3]) / 10.0f * (float(g_options.b[4]) / 10.0f);
}
}  // namespace

// 8010C570(t, records): alpha = (uint)(DAT_8040B0E4 x 128). Phase 0: the scroll position p = DAT_8040A750 x t / 120;
// each record (until a null text) with y <= p <= y + 2.2 drawn by 8007B298 at (x, -1 - (y - p), 1), scale = size
// (both), width 0.825 for types 2 / 3 ((type - 2) unsigned <= 1), else 1.65, flags +0x13, colour +0x10..+0x12, one line.
// Phases 1..3: texts 0x23D / 0x23E / 0x23F (803DF67C..84) at (0, 0.25 / 0 / -0.25), scale 0.7, width 1.7, colour
// FF BF 00, alpha x 0.25 unless episode 0 / 1 / 2 is done (800CC764).
void CreditsDraw(MenuRecord*) {  // 800B370C
  const CreditsState& cs = g_credits;
  const unsigned alpha = unsigned(int(cs.fade * 128.0f));  // DAT_801AA2E0
  if (LevelEndStates()[0] == 0) {
    const float pos = cs.total * (cs.scroll / kCreditsTime);
    for (const CreditLine& l : cs.lines) {
      if (!l.has_text) break;  // (the loop ends at a record whose text is 0)
      if (!(l.y <= pos && pos <= l.y + 2.2f)) continue;  // DAT_801AA2E4
      const float width = unsigned(l.type - 2) <= 1u ? 0.825f : 1.65f;  // DAT_801AA2EC / F0
      GameTextDrawLines(l.x, -1.0f - (l.y - pos), 1.0f, l.size, l.size, width, l.text.c_str(), l.c[3], l.c[0], l.c[1],
                        l.c[2], 1, alpha);
    }
    return;
  }
  static const float ys[3] = {0.25f, 0.0f, -0.25f};  // DAT_801AA300 / 304 / 310
  for (int i = 0; i < 3; ++i) {
    const unsigned a = EpisodeDone(i) ? alpha : unsigned(int(float(int(alpha)) * 0.25f));
    GameTextDrawLines(0.0f, ys[i], 1.0f, 0.7f, 0.7f, 1.7f, GameText(0x23D + i), 0, 0xFF, 0xBF, 0x00, 1, a);
  }
}

// 800B2BB4. Phase 0: with no screen wipe (DAT_80408F00 == -0.1) the scroll clock DAT_8040B0E0 += dt; the end clock
// DAT_8040B0E8 starts (0.001) on a press of 0x10 (the record's +0x44) or when the scroll reaches 120 s; once started
// it runs: at 1.1 s phase 1 with the fade and scroll 0; the fade DAT_8040B0E4 drops by dt (not below 0); the music
// volume = the options' x the fade (8006DF68). Phase 1..3: music 0, the scroll clock (now the phase's) += dt;
// 1: crossing 0.1 the sounds stop (8006E1EC), at 0.5 phase 2 with "StatusAward" (8006DCD4), fade target 2t;
// 2: target 1, at 4 s phase 3 with the clock 0; 3: at 0.6 s the next level is the map (DAT_804093B0 = 0x7B) and the
// music volume back, target 1 - 2t (not below 0). The fade = sin(target x 16384) (8000B080).
void CreditsUpdate(MenuRecord* m) {  // 800B2BB4
  CreditsState& cs = g_credits;
  const float vol = music_volume();
  const float dt = g_frame_dt;  // DAT_80408E9C
  std::uint8_t& phase = LevelEndStates()[0];  // DAT_8040B060
  const float before = cs.scroll;
  if (phase == 0) {
    if (WipeValue() == -0.1f) cs.scroll += dt;  // (DAT_801A03E0)
    if (cs.end_clock <= 0.0f) {
      if ((m && (m->pressed & 0x10u)) || kCreditsTime <= cs.scroll) cs.end_clock = 0.001f;
    } else {
      cs.end_clock += dt;
      if (1.1f <= cs.end_clock) {
        cs.fade = 0.0f;
        phase = 1;
        cs.scroll = 0.0f;
        if (trace()) std::fprintf(stderr, "[credits] scroll ended: phase 1\n");
      }
      if (0.0f < cs.fade) {
        cs.fade -= dt;
        if (cs.fade < 0.0f) cs.fade = 0.0f;
      }
    }
    MusicSetVolume(vol * cs.fade);
    return;
  }
  MusicSetVolume(0.0f);
  cs.scroll += dt;
  float target;
  if (phase == 1) {
    if (before < 0.1f && 0.1f <= cs.scroll) MusicStopAll();  // 8006E1EC
    if (0.5f <= cs.scroll) {
      phase = 2;
      SfxPlayName("StatusAward", nullptr);
      target = 1.0f;
      if (trace()) std::fprintf(stderr, "[credits] phase 2 (StatusAward)\n");
    } else {
      target = cs.scroll + cs.scroll;
    }
  } else if (phase == 2) {
    target = 1.0f;
    if (4.0f <= cs.scroll) {
      phase = 3;
      cs.scroll = 0.0f;
      if (trace()) std::fprintf(stderr, "[credits] phase 3\n");
    }
  } else {
    if (0.6f <= cs.scroll) {
      GameSetNextLevel(kLevelMap);  // DAT_804093B0 = 0x7B
      MusicSetVolume(vol);
      if (trace()) std::fprintf(stderr, "[credits] to the map\n");
    }
    target = 1.0f - (cs.scroll + cs.scroll);
    if (target < 0.0f) target = 0.0f;
  }
  cs.fade = NuSin(std::uint32_t(int(target * 16384.0f)));  // 8000B080 (DAT_801A03DC 16384)
}

void FadeColoursReset() {  // 800B9B6C
  // The fade colours DAT_80409178..8C = 0.0 (DAT_801A19CC) and DAT_80409190 = 1e-4 (DAT_801A19D0): the port keeps
  // them as those constants (frame_end.cpp / main.cpp read 0); then 800B57DC.
  for (float& f : g_fade_randoms)  // 800B57DC: x 1/65535 (DAT_801A1780) x 16 (DAT_801A1784), seed advanced 6 times
    f = float(GameRand()) * 1.5259022e-05f * 16.0f;
}

}  // namespace lsw
