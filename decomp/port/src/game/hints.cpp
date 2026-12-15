// lego: the hint panel (port). See hints.hpp.
#include "game/frame_end.hpp"
#include "game/main.hpp"
#include "game/hints.hpp"

#include "game/apisave.hpp"
#include "game/camera.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_HINTS") != nullptr;  // (not in the original)
  return on;
}

struct Hint {   // 801DCB5C (16 bytes)
  int id = -1;  // +0 (s16)
  int flags = 0;     // +2 (bit 0: once only)
  float time = 0;    // +4: shown this long (0: until another replaces it)
  float repeat = 0;  // +8: the delay before it may show again
  float delay = 0;   // +0xC: the delay left
};
std::vector<Hint> g_hints;
int g_cur = -1;          // DAT_80409570 (the record's index; -1 null)
float g_alpha = 0.0f;    // DAT_80409578
float g_shown = 0.0f;    // DAT_8040B1E4
int g_queue = -1;        // DAT_80409AC0
float g_queue_t = 0.0f;  // DAT_8040A794

void load() {
  if (!g_hints.empty() || !gc::MemoryReady()) return;
  for (std::uint32_t a = 0x801DCB5C;; a += 16) {
    Hint h;
    h.id = gc::load<std::int16_t>(a);
    if (h.id == -1) break;
    h.flags = gc::load<std::uint16_t>(a + 2);
    h.time = gc::load<float>(a + 4);
    h.repeat = gc::load<float>(a + 8);
    h.delay = gc::load<float>(a + 0xC);
    g_hints.push_back(h);
  }
}

int find(int id) {  // 800D9878 (the record's index)
  load();
  for (int i = 0; i < int(g_hints.size()); ++i)
    if (g_hints[i].id == id) return i;
  return -1;
}

// 803E04A0: the once-only bits by record index (the progress block's +0x208, big-endian words).
bool seen(int i) {
  const std::uint8_t* p = g_progress + 0x208 + (i >> 5) * 4;
  return (p[3 - ((i & 31) >> 3)] >> (i & 7)) & 1;
}
void mark(int i) { g_progress[0x208 + (i >> 5) * 4 + 3 - ((i & 31) >> 3)] |= std::uint8_t(1u << (i & 7)); }

bool has_text(int id) { return 0 <= id && id < 0x4E0 && GameText(id) != nullptr; }  // 803DED88[id]

// 800D9100: the text with its [BUTTON] names replaced by their glyph runs (8009CD4C; unknown names kept).
std::string with_buttons(const char* s) {
  std::string out;
  while (*s) {
    if (*s == '[') {
      int n = 1;
      while (s[n] && s[n] != ']') ++n;
      if (s[n] == ']') {
        const std::string tok(s, std::size_t(n + 1));
        if (const char* g = GameTextButton(tok.c_str())) {
          out += g;
          s += n + 1;
          continue;
        }
      }
    }
    out += *s++;
  }
  return out;
}

float fmod_(float a, float b) {  // 8000B2C4
  return float(double(float(a - double(float(double(float(int(a / b))) * b)))));
}

// The info special (world +0x161C, special 0xEB) at a screen point, scaled 0.4, turned about y (800D0374 order 2),
// in the frame camera's frame, drawn with 80013070.
void icon(const LevelWorld& w, float x, float y, float z, std::uint32_t yaw) {
  const NuSpecial& sp = w.specials[0xEB];
  if (!NuSpecialExists(&sp)) return;
  const float s = 0.4f;  // DAT_8040956C
  if (s == 0.0f) return;
  HudSpecialTurned(w, 0xEB, x, y, z, s, yaw);
}

void draw(const LevelWorld& w, const Hint& h, int phase) {
  if (WipeValue() != -0.1f) return;  // (DAT_80408F00 == DAT_801A54B4: no wipe)
  float a = 1.0f;
  if (0.0f < h.time) {
    const float from = h.time - 0.5f;  // DAT_801A54C0
    if (from <= g_shown) a = 1.0f - (g_shown - from) / (h.time - from);
  }
  a *= g_alpha;
  if (!(0.0f < a)) return;
  const std::uint32_t flags = w.entry ? w.entry->flags() : 0;
  int align;
  float x, y;
  if (!(flags & 0x4000)) align = 2, x = -0.775f + 0.09f, y = -0.7f;  // DAT_804094DC, DAT_80409564 / 60
  else align = 0, x = 0.0f, y = 0.0f;  // (the status screens; DAT_80409594)
  const float z = 1.0f;
  float edge = -0.775f;  // -DAT_804094DC
  if (const char* t = GameText(h.id)) {
    const std::string s = with_buttons(t);
    // Blue to white and back twice a second: (0, 0x7F, 0xFF) .. (0x7F, 0xFF, 0xFF) (DAT_8040957C.. / 88..) by
    // sin(fmod(803E839C, 0.5) x 2 x 65536) x 0.5 + 0.5.
    const float f = NuSin(std::uint32_t(int(fmod_(MenuFlashClock(), 0.5f) * 2.0f * 65536.0f))) * 0.5f + 0.5f;
    const unsigned r = unsigned(float(0x7F - 0) * f + 0.0f) & 0xFF, g = unsigned(float(0xFF - 0x7F) * f + 127.0f) & 0xFF;
    const unsigned b = unsigned(float(0xFF - 0xFF) * f + 255.0f) & 0xFF;
    const unsigned al = unsigned(int(a * 128.0f));
    if (align == 0) {
      if (phase == 1) GameTextDrawLines(x, y, z, 0.4f, 0.4f, 1.4f, s.c_str(), 0, r, g, b, 3, al);  // DAT_80409568, DAT_801A54D4
      else GameTextLinesMeasure(0.4f, 0.4f, 1.4f, s.c_str(), 0, 3);
      edge = -(GameTextLinesWidth() * 0.5f) - 0.075f;  // DAT_8040AF2C, DAT_801A54D8
    } else if (phase == 1) {
      GameTextDrawLines(x, y, z, 0.4f, 0.4f, (2.0f - (x + 1.0f)) - 0.15f, s.c_str(), 2, r, g, b, 3, al);  // DAT_801A54DC / E0
    }
  }
  if (phase != 0) return;
  // The icon slides in from -1.1 with the alpha (sin(a x 16384)) to the text's left edge, turning once in 2.5 s.
  const float ix = (edge - -1.1f) * NuSin(std::uint32_t(int(a * 16384.0f))) + -1.1f;  // DAT_801A54E4 / E8
  const std::uint32_t yaw = std::uint32_t(int(fmod_(g_mode_time, 2.5f) / 2.5f * 65536.0f)) & 0xFFFF;  // DAT_801A54EC
  icon(w, ix, y, z, yaw);
  if (align == 0) icon(w, -ix, y, z, yaw);
}

}  // namespace

void HintShow(int id, bool force) {  // 800D875C
  load();
  if (g_cur != -1 && g_hints[g_cur].id == id) return;
  if (!has_text(id)) {
    g_cur = -1;
    return;
  }
  const int i = find(id);
  if (i < 0) return;
  Hint& h = g_hints[i];
  if (!force) {
    if (seen(i)) return;
    if (0.0f < h.delay) return;  // DAT_801A54A4
  }
  g_alpha = 0.0f;
  g_shown = 0.0f;
  g_cur = i;
  if (!force && (h.flags & 1)) mark(i);
  h.delay = h.repeat;
  if (trace()) std::fprintf(stderr, "[hints] show 0x%X%s: \"%s\"\n", id, force ? " (forced)" : "", GameText(id));
}

void HintHide() {  // 800D9A60
  if (g_cur == -1) return;
  Hint& h = g_hints[g_cur];
  if (h.time != 0.0f && g_shown < h.time - 0.5f) g_shown = h.time - 0.5f;  // DAT_801A553C / 40
  h.delay = 0.0f;
}

bool HintCanShow(int id) {  // 800D8664
  if (g_cur != -1 && g_hints[g_cur].id == id) return false;
  if (!has_text(id)) return false;
  const int i = find(id);
  if (i < 0 || seen(i)) return false;
  return g_hints[i].delay <= 0.0f;  // DAT_801A54A0
}

bool HintSeen(int id) {  // 800D98F0
  if (!has_text(id)) return false;
  const int i = find(id);
  return 0 <= i && seen(i);
}

void HintMarkSeen(int id) {  // 800D99C8
  const int i = find(id);
  if (0 <= i) mark(i);
}

int HintCurrent() { return g_cur == -1 ? -1 : g_hints[g_cur].id; }  // 800D99AC

void HintModeStart() {
  HintShow(-1, false);  // 800D875C(-1, 0)
  load();               // 800D98B4
  for (Hint& h : g_hints) h.delay = 0.0f;
  g_cur = -1;
}

void HintQueue(int id, float delay) { g_queue = id, g_queue_t = delay; }

void HintUpdate(const LevelWorld& w) {  // 800D88B8
  load();
  // Free play (DAT_804091F8), not paused (DAT_8040AFAC), no held camera cut (DAT_8040AFA8 != 2), an area: the free-play
  // hint 600 once (DAT_80409574 its record). Free play is not ported: never.
  const bool kFreePlay = GameFreePlay();  // DAT_804091F8
  if (g_cur == -1 && kFreePlay && GameCameraCut() != 2 && w.area != -1) {
    const int i = find(600);
    if (0 <= i && !seen(i)) {
      HintShow(600, false);
      mark(i);
    }
  }
  // 80141DEC: the queued hint once its delay is over, nothing is shown and the fade is full.
  if (g_queue != -1) {
    if (g_queue_t <= 0.0f) {  // DAT_801AF204
      if (g_alpha == 1.0f && HintCurrent() == -1) HintShow(g_queue, false);  // DAT_801AF208
    } else {
      g_queue_t -= g_frame_dt;
    }
  }
  for (int i = 0; i < int(g_hints.size()); ++i)
    if (i != g_cur && 0.0f < g_hints[i].delay) g_hints[i].delay -= g_frame_dt;
  // The fade: toward 1 at 3 a second (DAT_801A54AC / B0), toward 0 while the minikit count is up (DAT_8040A6C0).
  const float want = 0.0f < HudKitsShow() ? 0.0f : 1.0f;
  if (want < g_alpha) {
    g_alpha -= g_frame_dt * 3.0f;
    if (g_alpha < want) g_alpha = want;
  } else if (g_alpha < want) {
    g_alpha += g_frame_dt * 3.0f;
    if (want < g_alpha) g_alpha = want;
  }
  if (g_cur != -1) {
    g_shown += g_frame_dt;
    const Hint& h = g_hints[g_cur];
    if (0.0f < h.time && h.time <= g_shown) {
      if (trace()) std::fprintf(stderr, "[hints] 0x%X done\n", h.id);
      g_cur = -1;
    }
  }
}

void HintDraw(const LevelWorld& w, int phase) {  // 800D8B70
  if (g_cur != -1) draw(w, g_hints[g_cur], phase);
}

void HintDrawRecord(const LevelWorld& w, int id, float alpha, int phase) {
  const int i = find(id);  // 800D9878
  if (i < 0) return;
  g_cur = i, g_alpha = alpha;  // DAT_80409570 / 78
  draw(w, g_hints[i], phase);
  g_alpha = 0.0f, g_cur = -1;  // DAT_801A5768, then DAT_80409570 = 0
}

void HintAlphaReset() { g_alpha = 0.0f; }  // (8009EC80)

}  // namespace lsw
