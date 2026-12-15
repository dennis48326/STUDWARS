// nu2api nu3d/ngc/nuqfnt_ngc.c + nu3d/nuqfnt.c (port): the "quick font", a bitmap font drawn as one
// textured quad per character.
//
// File <name>.cqf (8002C460), big-endian:
//   +0x10 char-map entry count, +0x14 glyph height (pixels), +0x18 base line, +0x1C space width,
//   +0x24 extra spacing, +0x34 glyph table offset (0xC each: {u, v, width} in texture pixels),
//   +0x38 char map offset (sorted {u16 character, u16 glyph}, 0xFFFF = none; 8002C3A0 binary search).
// The texture is <name>.ctx (nutex 80024DC8: one 0x3C-byte texture header with its image and TLUT).
// At load the game appends a 0x58-byte state (+0x48): +0x00 colour, +0x04 x, +0x08 y, +0x0C z,
// +0x50 / +0x54 the x / y scale (pointed to by +0x2C / +0x30).
//
// Coordinates: 8001FBB0 picks a mode (3 for the game's 2D: x -1..1 left to right, y 1..-1 top to bottom);
// 8002CC74 maps a position to the 640 x 448 screen, and 8002C644 writes the quads in 640 x 224 units (y
// halved), which the 2D projection stretches back to the frame (800378F4 / 800379A0: video size / 640 x 224).
// Glyph index 0x20 is the space: no quad, width from the space-width override (8040 7CC4) when set.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "nu2/ngc_mtl.hpp"

namespace lsw {

struct QFont {
  std::vector<std::uint8_t> file;  // the .cqf
  std::vector<std::uint8_t> tex;   // the .ctx (32-byte aligned copy inside)
  int tex_id = 0;
  std::uint8_t mtl_src[0x11C] = {};  // +0x40: the font's material (numtl 80024BF0(1)), its description
  NuMtl mtl;                          //        and its compiled state (80024CD4)
  std::uint32_t colour = 0xFFFFFFFF;  // state +0x00 (bytes r, g, b, a as the vertex colour, 0x80 = 1.0)
  float x = 0, y = 0, z = 0;          // state +0x04 / +0x08 / +0x0C
  float scale_x = 1, scale_y = 1;     // state +0x50 / +0x54
  float mtx[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // state +0x10 (kind 2's matrix)
  int count() const;                  // +0x10
  float height() const;               // +0x14
  float base() const;                 // +0x18
  float space_width() const;          // +0x1C
  float spacing() const;              // +0x24
  int zero_glyph() const;             // the char map's entry 48 ('0'): its glyph (+0x38 table + 0xC2)
  const std::uint8_t* glyph(int g) const;  // +0x34 table entry
};

// 8002C460: load <name>.cqf and <name>.ctx; null (and the "unable to create QFont" message) on failure.
std::unique_ptr<QFont> QFontCreate(const char* name);
// 8001FBB0: the coordinate mode (2D = 3); returns the previous one.
int QFontSetMode(int mode);
// 800203A4: the space width override (0 = the font's own).
void QFontSetSpaceWidth(float w);
// 8002CD7C -> 8002C3A0: the glyph of a character, 0xFFFF when the font has none.
std::uint16_t QFontGlyph(const QFont& f, std::uint32_t ch);
// 8002CB94: the scale (mode 4 takes it as it is; others by the video / virtual screen sizes).
void QFontSetScale(QFont& f, float sx, float sy);
// 8002CC74: the position (mode units -> screen pixels, base line applied).
void QFontSetPos(QFont& f, float x, float y, float z);
// 8002CD00.
void QFontSetColour(QFont& f, std::uint32_t colour);
// 800203C8: the width of a glyph string in mode units.
float QFontWidth(const QFont& f, const std::uint16_t* glyphs);
// 800203AC: the line height in mode units (negative in mode 3: y grows upward there).
float QFontHeight(const QFont& f);
// 8002CDA8 -> 8002C644 (kind 0): the glyph string's quads at the current position. The original appends
// them to the font material's dynamic list; here they go to GX at once with that material bound (QFontBegin2D).
// 8002CDCC -> 8002C644 kind 2: the same glyphs as triangle strips through the font's matrix (80027834 with
// state +0x10; v flipped: y grows upward there); digits take the width of '0', right-aligned in it (any kind but
// 0). Here at once through GX with the frame camera (see QFontBegin3D).
void QFontDraw(QFont& f, const std::uint16_t* glyphs, int kind = 0);
// 8002CD0C: the kind-2 matrix (state +0x10).
void QFontSetMatrix(QFont& f, const float m[4][4]);
// 800203A4's value (DAT_80407CC4).
float QFontSpaceWidth();
// 8002043C -> 8001FD98: `glyphs` in lines of at most `width` (mode units) from (x, y, z) with scale (sx, sy) and
// colour: words end at spaces (not one before '!' '?' '.' ','), a word wider than the line is cut; every line but
// the last is justified (its spaces widened, or a lone word's x scale stretched to the width). Line n at
// y + n x height x line_step. With a matrix the lines are kind 2 (through it), else kind 0. Returns the lines'
// height (lines x height x line_step).
float QFontDrawWrapped(QFont& f, float x, float y, float z, float sx, float sy, float width, float line_step,
                       const std::uint16_t* glyphs, std::uint32_t colour, const float (*m)[4]);

// Port: the 2D pass state the font's quads need (projection over the frame, the font material's blend:
// alpha mode 1, no depth, texture x vertex colour x 2). Set before a run of QFontDraw calls.
void QFontBegin2D(QFont& f);
// Port: the same state for kind 2, with the frame camera's projection and view (vertices go through the font's
// matrix on the CPU).
void QFontBegin3D(QFont& f);

}  // namespace lsw
