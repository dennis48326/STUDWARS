#include "game/crawl.hpp"

#include "game/camera.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/main.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuqfnt.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

namespace {

constexpr bool kAttract = false;  // DAT_80408FE0 (the attract demo: 0)
constexpr std::uint16_t kAngle[3] = {0x2E38, 0, 0};  // DAT_804096B8 / BA / BC
constexpr float kOffset[3] = {0.0f, -1.0f, 10.0f};   // 801DD100
constexpr float kScaleX = 0.01f, kScaleY = 0.0125f;  // DAT_804096C0 / C4
constexpr float kWidth = 7.0f, kLineStep = 1.0f;     // DAT_804096C8 / CC
constexpr std::uint32_t kRed = 0xFF, kGreen = 0x6F, kBlue = 0;  // DAT_804096D0 / D4 / D8
constexpr bool kOn = true, kHeld = false;            // DAT_804096DC (1) / DAT_804096E0 (0)

float g_mtx[4][4] = {};  // 802E18B4
float g_timer = 0.0f;    // DAT_80408CA0

template <class T>
T rec(int area, int off) {
  return gc::load<T>(std::uint32_t(0x801DC074 + area * 0x68 + off));
}

}  // namespace

void CrawlTextsOf(int area, CrawlTexts& out) {  // 800E2BA4
  int episode, chapter;
  out = CrawlTexts{};
  if (area == -1 || !gc::InitMemory()) {
    out.index = -1;
    episode = chapter = -1;
  } else {
    episode = rec<std::int8_t>(area, 0x3B);
    chapter = rec<std::int8_t>(area, 0x3C);
    out.index = rec<std::int16_t>(area, 0x30);
  }
  if (area == 0x14) {
    out.text[0] = GameText(0x23B);  // DAT_803DF674
    out.text[1] = GameText(0x23C);  // DAT_803DF678
  } else if (episode != -1) {
    const std::uint32_t e = 0x801DC9C4u + std::uint32_t(episode) * 0x10u;
    const std::int16_t t0 = gc::load<std::int16_t>(e), t1 = gc::load<std::int16_t>(e + 2);
    if (t0 != -1) out.text[0] = GameText(t0);
    if (t1 != -1) out.text[1] = GameText(t1);
    if (chapter != -1) {
      char b[0x400];
      const char* word = GameText(0x12C);  // DAT_803DF238
      std::snprintf(b, sizeof b, "%s %i", word ? word : "(null)", chapter + 1);  // 801541B4(buf1, "%s %i", ..)
      out.buf1 = b;
      out.text[2] = out.buf1.c_str();
      const std::int16_t t3 = rec<std::int16_t>(area, 0x2C);
      if (t3 != -1) {
        const char* s = GameText(t3);
        out.buf2 = s ? s : "";  // 80007F00 (strcpy)
        out.text[3] = out.buf2.c_str();
      }
    }
  }
}

void CrawlMatrixSet(bool reset) {  // 800E3278
  if (!GameCrawlFont()) return;
  // 8000DD40: RotX(a) as a whole matrix (rows (1 0 0 0) (0 c s 0) (0 -s c 0) (0 0 0 1)), then 8000E3C0 / 8000E540
  // (x RotY / x RotZ) and 8000DEF0 (+ translation).
  const float c = NuCos(kAngle[0]), s = NuSin(kAngle[0]);
  const float m[4][4] = {{1, 0, 0, 0}, {0, c, s, 0}, {0, -s, c, 0}, {0, 0, 0, 1}};
  std::memcpy(g_mtx, m, sizeof g_mtx);
  NuMtxRotateY(g_mtx, kAngle[1]);
  NuMtxRotateZ(g_mtx, kAngle[2]);
  for (int k = 0; k < 3; ++k) g_mtx[3][k] += kOffset[k];
  if (reset) g_timer = 0.0f;  // DAT_801A5D64
}

void CrawlDraw(float dt, float alpha, int area, bool loop) {  // 800E2D08
  QFont* f = GameCrawlFont();
  if (!f || !kOn) return;
  float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // 801B0F08
  if (!loop && !(g_timer < 30.0f)) return;  // DAT_801A5D38
  CrawlTexts t;
  CrawlTextsOf(area, t);
  if (!kHeld) g_timer += dt;
  if (loop && 30.0f <= g_timer) g_timer = 0.0f;  // DAT_801A5D34
  NuMtxMul(m, g_mtx, GameCameraApplied().mtx);  // 8000D134(m, 802E18B4, 80023D8C())
  // 8002CB8C (the current font), 8002CD0C (its matrix), 8001FBB0(4).
  QFontSetMatrix(*f, m);
  QFontSetMode(4);
  QFontBegin3D(*f);
  float a = 128.0f;  // DAT_801A5D3C
  std::uint32_t g = kGreen, b = kBlue;
  if (!loop) {
    if (30.0f <= g_timer) return;
    if (28.0f <= g_timer) {  // DAT_801A5D40: fade over the last 2 s
      const float k = 1.0f - (g_timer - 28.0f) * 0.5f;  // DAT_801A5D48 / 44
      g = std::uint32_t(int(float(kGreen) * k));
      a = k * a;
      b = std::uint32_t(int(float(kBlue) * k));
    }
  }
  const std::uint32_t colour = std::uint32_t(int(a * alpha)) << 24 | (b & 0xFF) << 16 | (g & 0xFF) << 8 | (kRed & 0xFF);
  float y = g_timer * 0.75f - 5.0f;  // DAT_801A5D58 / 5C
  QFontSetColour(*f, colour);
  static const bool trace = std::getenv("LSW_TRACE_CRAWL") != nullptr;  // (not in the original)
  // One centred line: scale, glyphs (8007BD64), x = -width / 2 (DAT_801A5D44), kind 2 (8002CDCC), y += height x 1.75.
  auto line = [&](const char* s, float sy) {
    QFontSetScale(*f, kScaleX, sy);
    const std::vector<std::uint16_t> gl = GameTextGlyphs(s);
    const float w = QFontWidth(*f, gl.data());
    QFontSetPos(*f, -w * 0.5f, y, 0.0f);
    QFontDraw(*f, gl.data(), 2);
    if (trace) std::fprintf(stderr, "[crawl] t %.2f y %.3f w %.3f: %s\n", g_timer, y, w, s);
    y = QFontHeight(*f) * 1.75f + y;  // DAT_801A5D60
  };
  if (kAttract || GameAfterLoading() == 0) {
    if (t.text[0]) line(t.text[0], kScaleY);
    if (t.text[1]) line(t.text[1], kScaleY + kScaleY);
  }
  if (t.text[2]) line(t.text[2], kScaleY);
  if (t.text[3]) line(t.text[3], kScaleY + kScaleY);
  if (t.index != -1) {
    QFontSetScale(*f, kScaleX, kScaleY);
    for (int i = 0; i < 5; ++i, ++t.index) {
      const char* s = GameText(t.index);
      if (!s) continue;
      const std::vector<std::uint16_t> gl = GameTextGlyphs(s);
      const float h = QFontDrawWrapped(*f, -kWidth * 0.5f, y, 0.0f, kScaleX, kScaleY, kWidth, kLineStep, gl.data(),
                                       colour, m);  // 8002043C
      if (trace) std::fprintf(stderr, "[crawl] t %.2f y %.3f paragraph %d: %.3f\n", g_timer, y, t.index, h);
      y = (y + h) + QFontHeight(*f);
    }
  }
}

}  // namespace lsw
