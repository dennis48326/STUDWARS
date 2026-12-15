// See nuqfnt.hpp.
#include "nu2/nuqfnt.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "platform/pc_frame.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "platform/pc_gfx.hpp"

namespace lsw {

namespace {

// 8001FBB0's globals: DAT_80407CC0 mode, CA8 / CAC position scales, CB0 / CB4 offsets, CB8 / CBC width /
// height to mode units, CC4 space width.
int g_mode = 0;
float g_pos_sx = 1, g_pos_sy = 1, g_pos_ox = 0, g_pos_oy = 0, g_unit_x = 1, g_unit_y = 1;
float g_space = 0.0f;
// DAT_8040AD20 / AD24: the virtual screen (640 x 224); AD28 / AD2C (= AD4C / AD50): the video size.
constexpr float kVirtW = 640.0f, kVirtH = 224.0f, kVideoW = 640.0f, kVideoH = 448.0f;

}  // namespace

int QFont::count() const { return int(be32(file.data() + 0x10)); }
float QFont::height() const { return bef32(file.data() + 0x14); }
float QFont::base() const { return bef32(file.data() + 0x18); }
float QFont::space_width() const { return bef32(file.data() + 0x1C); }
int QFont::zero_glyph() const { return be16(file.data() + be32(file.data() + 0x38) + 0xC2); }
float QFont::spacing() const { return bef32(file.data() + 0x24); }
const std::uint8_t* QFont::glyph(int g) const { return file.data() + be32(file.data() + 0x34) + std::size_t(g) * 0xC; }

std::unique_ptr<QFont> QFontCreate(const char* name) {  // 8002C460
  auto f = std::make_unique<QFont>();
  const std::string cqf = std::string(name) + ".cqf";
  const int size = NuFileSize(cqf.c_str());
  bool ok = size > 0x50;
  if (ok) {
    f->file.resize(std::size_t(size));
    ok = NuFileLoadBuffer(cqf.c_str(), f->file.data(), size) == size;
  }
  if (ok) {  // nutex 80024DC8: "<name>" with its extension changed to .ctx
    const std::string ctx = std::string(name) + ".ctx";
    const int tsize = NuFileSize(ctx.c_str());
    ok = tsize > 0x40;
    if (ok) {
      f->tex.resize(std::size_t(tsize) + 32);
      std::uint8_t* at = f->tex.data() + ((32 - (reinterpret_cast<std::uintptr_t>(f->tex.data()) & 31)) & 31);
      ok = NuFileLoadBuffer(ctx.c_str(), at, tsize) == tsize;
      if (ok) f->tex_id = NuTexCreate(at);  // ngc_mtl 80033F30 (+1)
      ok = ok && f->tex_id > 0;
    }
  }
  if (!ok) {
    std::fprintf(stderr, "[nuqfnt] unable to create QFont %s\n", name);  // ngc_ob... line 0x3DC
    return nullptr;
  }
  // The font's material: numtl 80024BF0(1) = 80024A34(1, DAT_80407D20 = 0, not dynamic), the cleared record with
  // its defaults (as the fade materials', letterbox.cpp), then colour +0xD0 / D4 / D8 and +0xF0 = 1.0 (DAT_80191DD0),
  // +0xBD 2, +0xBE 3, alpha mode 1 (+0xB8), +0xC0 1, texture +0xF4 = the .ctx's id; compiled (80024CD4).
  std::uint8_t* m = f->mtl_src;
  m[0xB9] = 1, m[0xC2] = 1, m[0xC7] = 1, m[0xBF] = 2;
  m[0xBE] = 3, m[0xBB] = 1, m[0xBC] = 1, m[0xC0] = 1;
  for (int off : {0xD0, 0xD4, 0xD8, 0xF0}) m[off] = 0x3F, m[off + 1] = 0x80, m[off + 2] = 0, m[off + 3] = 0;
  m[0xBD] = 2, m[0xBE] = 3, m[0xB8] = 1, m[0xC0] = 1;
  f->mtl = NuMtl{};
  f->mtl.src = m;
  f->mtl.tid = f->tex_id;
  NuMtlCompile(f->mtl);
  return f;
}

int QFontSetMode(int mode) {  // 8001FBB0
  const int old = g_mode;
  g_mode = mode;
  if (mode == 2) {
    g_pos_sx = 1.0f / kVirtW, g_unit_y = 1.0f, g_unit_x = 1.0f;
    g_pos_oy = g_pos_ox = 1.0f, g_pos_sy = 0.5f / kVirtH;
  } else if (mode == 3) {
    g_pos_sx = 0.5f, g_pos_sy = -0.5f, g_pos_ox = 0.0f, g_pos_oy = 0.0f;
    g_unit_x = 2.0f / kVideoW, g_unit_y = -2.0f / kVideoH;
  } else if (mode == 4) {
    g_unit_x = 1.0f, g_unit_y = -1.0f;
  } else {
    g_pos_sx = 0.0625f / kVirtW, g_unit_x = 16.0f, g_unit_y = 4.0f;
    g_pos_oy = g_pos_ox = 1.0f, g_pos_sy = 0.125f / kVirtH;
  }
  return old;
}

void QFontSetSpaceWidth(float w) { g_space = w; }  // 800203A4

std::uint16_t QFontGlyph(const QFont& f, std::uint32_t ch) {  // 8002C3A0
  const std::uint8_t* map = f.file.data() + be32(f.file.data() + 0x38);
  const int n = f.count();
  auto chr = [&](int i) { return std::uint32_t(be16(map + i * 4)); };
  if (n <= 0 || chr(n - 1) < ch) return 0xFFFF;
  int lo = 0, hi = n - 1, mid = n / 2;
  for (;;) {
    const std::uint32_t c = chr(mid);
    if (c == ch) return be16(map + mid * 4 + 2);
    if (hi == lo + 1) {
      if (chr(hi) == ch) return be16(map + hi * 4 + 2);
      if (chr(lo) == ch) return be16(map + lo * 4 + 2);
      return 0xFFFF;
    }
    if (ch < c) hi = mid;
    else if (c < ch) lo = mid;
    else if (hi == lo) return 0xFFFF;
    mid = (lo + hi) >> 1;
  }
}

void QFontSetScale(QFont& f, float sx, float sy) {  // 8002CB94
  if (g_mode == 4) {
    f.scale_x = sx, f.scale_y = sy;
  } else {
    f.scale_x = sx * kVideoW / kVirtW;
    f.scale_y = sy * 0.5f * kVideoH / kVirtH;
  }
}

void QFontSetPos(QFont& f, float x, float y, float z) {  // 8002CC74
  if (g_mode != 4) {
    x = x * 640.0f * g_pos_sx + (320.0f - g_pos_ox * 320.0f);
    y = (y * 448.0f * g_pos_sy + (224.0f - g_pos_oy * 224.0f)) - f.base() * f.scale_y;
  }
  f.x = x, f.y = y, f.z = z;
}

void QFontSetColour(QFont& f, std::uint32_t colour) { f.colour = colour; }  // 8002CD00

float QFontWidth(const QFont& f, const std::uint16_t* g) {  // 800203C8
  float w = 0.0f;
  for (; *g; ++g) {
    float gw = bef32(f.glyph(*g) + 8);
    if (*g == 0x20 && g_space != 0.0f) gw = g_space;
    w += (gw + f.spacing()) * f.scale_x;
  }
  return w * g_unit_x;
}

float QFontHeight(const QFont& f) { return f.scale_y * f.height() * g_unit_y; }  // 800203AC

namespace {
// The font material's state (shared by the 2D and 3D passes).
void font_state(QFont& f) {
  // 8002C644's quads go through 800374C8 with the font's material (+0x40): its compiled state (texture, TEV
  // stages, blend, z, alpha test, cull) is what draws them.
  NuMtlBind(f.mtl);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
}
}  // namespace

void QFontBegin2D(QFont& f) {
  if (PcHeadless()) return;
  Mtx44 proj;
  // 640 x 224 units over the whole frame (PC: kept 4:3 in the middle of a widescreen frame, pc_gfx.hpp)
  PcOrtho43(proj, 0.0f, kVirtH, 0.0f, kVirtW, -1.0f, 1.0f);
  GXSetProjection(proj, GX_ORTHOGRAPHIC);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  font_state(f);
}

void QFontBegin3D(QFont& f) {
  if (PcHeadless()) return;
  Mtx44 proj;
  std::memcpy(proj, NuMtlProjection(), sizeof proj);  // the frame camera's (GameCameraApply)
  GXSetProjection(proj, GX_PERSPECTIVE);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx view;
  std::memcpy(view, NuDlCurrentCamera().view, sizeof view);
  GXLoadPosMtxImm(view, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  font_state(f);
}

void QFontSetMatrix(QFont& f, const float m[4][4]) { std::memcpy(f.mtx, m, sizeof f.mtx); }  // 8002CD0C

float QFontSpaceWidth() { return g_space; }

void QFontDraw(QFont& f, const std::uint16_t* g, int kind) {  // 8002C644
  float pen = f.x;  // DAT_8040ADA4
  const float top = f.y;  // DAT_8040ADA0
  const float h = f.height();
  const std::uint8_t r = std::uint8_t(f.colour), gc = std::uint8_t(f.colour >> 8), b = std::uint8_t(f.colour >> 16),
                     a = std::uint8_t(f.colour >> 24);  // (80037788: the low byte is the first channel)
  for (; *g; ++g) {
    const std::uint8_t* gl = f.glyph(*g);
    const float gw = bef32(gl + 8);
    // The space: the override's width, else the font's own (+0x1C), x the x scale; any other glyph its width.
    float adv;
    if (*g == 0x20) adv = (g_space == 0.0f ? f.space_width() : g_space) * f.scale_x;
    else adv = gw * f.scale_x;
    float x0 = pen, x1 = pen + adv;
    if (kind != 0 && 0x30 <= *g && *g <= 0x39) {  // a digit: in the width of '0', right-aligned
      const float w0 = bef32(f.glyph(f.zero_glyph()) + 8) * f.scale_x;
      x0 = pen + (w0 - adv);
      x1 = x0 + adv;
      adv = w0;
    }
    if (*g != 0x20 && !PcHeadless()) {
      // x 16 x 0.0625 (DAT_80191DD4 / DC), y x 0.5 more (DAT_80191DE4); UVs / 512 (DAT_80191DE0).
      const float y0 = top * 0.5f, y1 = (top + h * f.scale_y) * 0.5f;
      const float u0 = bef32(gl) / 512.0f, v0 = bef32(gl + 4) / 512.0f;
      const float u1 = (bef32(gl) + gw) / 512.0f, v1 = (bef32(gl + 4) + h) / 512.0f;
      if (kind == 2) {
        // 80027834(4 vertices of 0x24 bytes: position, normal (unset), colour, UV, matrix state +0x10, material):
        // a strip (x0, y0) (x0, y1) (x1, y0) (x1, y1) with v flipped, at the state's z.
        const float p[4][5] = {{x0, y0, u0, v1}, {x0, y1, u0, v0}, {x1, y0, u1, v1}, {x1, y1, u1, v0}};
        const float(&m)[4][4] = f.mtx;
        GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT7, 4);
        for (const auto& q : p) {
          const float lx = q[0], ly = q[1], lz = f.z;
          GXPosition3f32(lx * m[0][0] + ly * m[1][0] + lz * m[2][0] + m[3][0],
                         lx * m[0][1] + ly * m[1][1] + lz * m[2][1] + m[3][1],
                         lx * m[0][2] + ly * m[1][2] + lz * m[2][2] + m[3][2]);
          GXColor4u8(r, gc, b, a), GXTexCoord2f32(q[2], q[3]);
        }
        GXEnd();
      } else {
        GXBegin(GX_QUADS, GX_VTXFMT7, 4);
        GXPosition3f32(x0, y0, 0.0f), GXColor4u8(r, gc, b, a), GXTexCoord2f32(u0, v0);
        GXPosition3f32(x1, y0, 0.0f), GXColor4u8(r, gc, b, a), GXTexCoord2f32(u1, v0);
        GXPosition3f32(x1, y1, 0.0f), GXColor4u8(r, gc, b, a), GXTexCoord2f32(u1, v1);
        GXPosition3f32(x0, y1, 0.0f), GXColor4u8(r, gc, b, a), GXTexCoord2f32(u0, v1);
        GXEnd();
      }
    }
    pen += f.spacing() * f.scale_x + adv;  // (the pen is DAT_8040ADA4, not the state)
  }
}

float QFontDrawWrapped(QFont& f, float x, float y, float z, float sx, float sy, float width, float line_step,
                       const std::uint16_t* text, std::uint32_t colour, const float (*m)[4]) {  // 8001FD98
  const float saved = g_space;                          // fVar9 (DAT_80407CC4)
  const float sw = g_space == 0.0f ? f.space_width() : g_space;  // fVar2
  f.colour = colour;                                    // 8002CB54
  QFontSetScale(f, sx, sy);                             // 8002C9E4
  g_space = sw;
  const std::uint16_t sp[2] = {0x20, 0};
  const float space_w = QFontWidth(f, sp);  // fVar6: one space with fVar2, x the x scale, x DAT_80407CB8
  if (m) QFontSetMatrix(f, m);  // 8002CD0C
  const float lineh = f.scale_y * f.height() * g_unit_y;  // fVar7 (DAT_80407CBC)
  std::uint16_t word[0x102];
  std::uint16_t line[0x102];
  for (int n = 0;; ++n) {
    float lw = 0.0f;  // dVar23
    int words = 0, punct = 0;  // iVar20, iVar19
    QFontSetScale(f, sx, sy);
    const std::uint16_t* p = text;  // puVar14
    const std::uint16_t* q;         // puVar22
    do {
      int len = 0, attached = 0;  // iVar16, iVar21
      for (q = p; *q; ++q) {
        if (*q == 0x20) {
          const std::uint16_t c = q[1];
          if (c != 0x21 && c != 0x3F && c != 0x2E && c != 0x2C) break;  // ! ? . ,
          ++attached;  // (a space before punctuation stays in the word, unmeasured)
        } else {
          if (len >= 0x100) {  // ("Wordbuff overflow", nu2api ngc_obj line 0x17A: fatal in the original)
            std::fprintf(stderr, "[nuqfnt] Wordbuff overflow\n");
            break;
          }
          word[len] = *q, word[len + 1] = 0;
          if (width < QFontWidth(f, word)) {  // wider than the line: cut before it
            word[len] = 0;
            break;
          }
          ++len;
        }
      }
      word[len] = 0;
      while (*q == 0x20) ++q;
      const float w = QFontWidth(f, word);
      if (words != 0 && width < space_w * float(words + punct + attached) + (lw + w)) break;
      lw += w;
      punct += attached;
      ++words;
      p = q;
    } while (*q != 0);
    // The line [text, p) with each run of spaces as one.
    int k = 0;
    while (text < p && k < 0x100) {
      if (*text == 0x20) {
        line[k] = 0x20;
        ++text;
        while (*text == 0x20) ++text;
      } else {
        line[k] = *text++;
      }
      ++k;
    }
    line[k] = 0;
    // Justification (every line but the last): a lone word stretched in x, else the spaces widened.
    float s = sw;
    if (*p != 0) {
      if (words == 1) QFontSetScale(f, sx * (width / lw), sy);
      else {
        int gaps = words + punct - 1;
        if (gaps < 0) gaps = 0;
        s = sw * (width - lw) / (space_w * float(gaps));
      }
    }
    g_space = s;
    QFontSetPos(f, x, float(n) * lineh * line_step + y, z);  // 8002CAC8 (= 8002CC74)
    QFontDraw(f, line, m ? 2 : 0);  // 8002CB60 -> 8002C644
    text = p;
    if (*p == 0) {
      g_space = saved;
      return float(n + 1) * lineh * line_step;
    }
  }
}

}  // namespace lsw
