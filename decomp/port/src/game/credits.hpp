// gameapi credits.c (port): the credits' text buffer (CreditBufferAlloc 8010BD44), the credits level's start
// (8010C8C8) and the fade-colour reset 800B9B6C.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lsw {

// One line of the credits (0x18 bytes in the original, from the buffer at DAT_8040B0EC):
// +0x00 the text (null for none), +0x04 x, +0x08 y, +0x0C the size, +0x10..+0x13 colour bytes, +0x14 the line type.
struct CreditLine {
  bool filled = false;      // (the record's fields written: a line with a type and a text word)
  std::string text;         // +0x00
  bool has_text = false;    // (+0x00 != 0: a non-empty text)
  float x = 0.0f;           // +0x04
  float y = 0.0f;           // +0x08
  float size = 0.0f;        // +0x0C
  std::uint8_t c[4] = {};   // +0x10..+0x13
  int type = -1;            // +0x14 (signed byte; -1 here when the line had no first word)
};

struct CreditsState {
  std::vector<CreditLine> lines;  // DAT_8040B0EC (the record block, 0x30000 bytes)
  bool buffer = false;            // (DAT_8040B0EC != 0)
  float total = 0.0f;             // DAT_8040A750: the last line's y + 2.2
  float scroll = 0.0f;            // DAT_8040B0E0
  float fade = 1.0f;              // DAT_8040B0E4
  float end_clock = 0.0f;         // DAT_8040B0E8
};
CreditsState& Credits();

// CreditBufferAlloc (8010BD44): "stuff\<language>_credits.txt" read into the line records.
void CreditBufferAlloc();
// 8010C8C8: the credits level's start (before menu 0x1A): the buffer, 800B9B6C unless the previous level
// (DAT_804093B4) was 0x7A (Bonus_Status), the clocks 0 / 1 / 0.
void CreditsStart();

// 800B9B6C: the fade colours DAT_80409178..8C = 0 (DAT_801A19CC), DAT_80409190 = 1e-4, then 800B57DC: six random
// floats 0..16 (DAT_80409160..74) from the shared generator (DAT_80409134, 800B9ED4's).
void FadeColoursReset();

struct MenuRecord;
// The credits menu (26, 801D5934): draw 800B370C (8010C570) and update 800B2BB4.
void CreditsDraw(MenuRecord* m);
void CreditsUpdate(MenuRecord* m);
extern float g_fade_randoms[6];  // DAT_80409160..74

}  // namespace lsw
