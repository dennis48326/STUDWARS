// lego: the area's opening crawl on the loading screen (800E2BA4 / 800E2D08 / 800E3278; port).
//
// The long loading screen (800CA4AC) scrolls the area's texts up a tilted plane in front of the camera: the
// episode's two titles, "<Chapter> <n>" and the chapter's name, then five paragraphs from the area record's text
// index, drawn as 3D text through the font copy DAT_80408C88 (GameCrawlFont) in QFont mode 4.
//   Settings (.sdata, no writers): angles DAT_804096B8 / BA / BC (u16: 0x2E38, 0, 0), scale (DAT_804096C0 0.01,
//   DAT_804096C4 0.0125), paragraph width DAT_804096C8 7 and line step DAT_804096CC 1, colour bytes DAT_804096D0 /
//   D4 / D8 (0xFF, 0x6F, 0), on DAT_804096DC (1), held DAT_804096E0 (0). Timer DAT_80408CA0.
#pragma once
#include <string>

namespace lsw {

// 800E2BA4(area, &index, out[4], buf1, buf2): the crawl's texts for an area (record 801DC074 + area x 0x68):
// `index` = +0x30 (s16, the first of 5 paragraph text ids; -1 for area -1); the episode byte +0x3B picks the
// titles (801DC9C4 + episode x 0x10: +0 / +2 text ids); area 0x14 has its own two (ids 0x23B / 0x23C); with the
// chapter byte +0x3C not -1: "%s %i" of text 0x12C and chapter + 1, and +0x2C's text (a copy). Null = none.
struct CrawlTexts {
  int index = -1;
  const char* text[4] = {};
  std::string buf1, buf2;
};
void CrawlTextsOf(int area, CrawlTexts& out);

// 800E3278(reset): the crawl's matrix 802E18B4 = RotX(DAT_804096B8) x RotY(BA) x RotZ(BC) + (0, -1, 10) (801DD100);
// with `reset` the timer = 0 (DAT_801A5D64). Only with the font copy (DAT_80408C88).
void CrawlMatrixSet(bool reset);

// 800E2D08(dt, alpha, area, loop): the crawl. Runs while the timer is under 30 s (DAT_801A5D38), or always with
// `loop` (the timer wraps to 0). The texts rise at 0.75 / s from -5 (DAT_801A5D58 / 5C); the titles are drawn
// while the game hasn't loaded a level since the loading screen (DAT_8040B194 = 0) or in the attract demo; the
// colour fades out from 28 s (0.5 / s). The draw is GX at once (port: after the frame's display lists).
void CrawlDraw(float dt, float alpha, int area, bool loop);

}  // namespace lsw
