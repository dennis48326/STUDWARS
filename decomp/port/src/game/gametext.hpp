// lego: the game's text table and its text drawing (port).
//
// Text table 803DED88 (0x4E0 char pointers by text id): 800E333C clears it and puts the language names at
// ids 0..8, then 800E2944 reads stuff\<language>.txt: lines of tokens (space / tab / ',' separated, '"'
// quotes, ';' starts a comment outside quotes); the first token is the id (1..0x4DF), the second the text
// (UTF-8). The first text for an id wins. (english.txt starts with a UTF-8 byte-order mark, so its first
// line's id reads as 0 and is dropped, as on the console.) The language-name fix-ups at the end of
// 800E2944 (table 801A5B4C) are not ported.
//
// The font: stuff\lego_font_06 (8014C20C -> 800E3300 -> 8007BC74 -> QFontCreate).
#pragma once
#include <cstdint>
#include <vector>

namespace lsw {

// 800E333C + 800E2944 for the current language (DAT_8040B100 = g_language).
void GameTextLoad();
// 803DED88[id], null when none.
const char* GameText(int id);
// 800E3300(name) -> 8007BC74: the game font (DAT_80408C7C); DAT_80408CA4 = 1 when loaded.
void GameFontLoad(const char* name);
bool GameFontReady();
// DAT_80408C88: the font's copy for the crawl's 3D text (null before GameFontLoad).
struct QFont;
QFont* GameCrawlFont();
// 8007BD64: a text's glyphs (0-ended; "~" + a character skipped, unknown characters as '?').
std::vector<std::uint16_t> GameTextGlyphs(const char* text);

// 8007BF24: the 2D text mode: 8001FBB0(3) (the QFont mode), 8002CB8C(DAT_80408C7C) (the current font DAT_80407EC8 =
// the game font; the port's QFontBegin2D sets the GX state its at-once text draws need instead),
// 800203A4(12.0) (the space width DAT_80407CC4 = DAT_8019BC44; r3 is not read). Called by the logos 8014C20C, loading 8009D5D0 /
// 800CA4AC, the main frame 800A0844, the 2D pass 800D8038 and the frame text 8014BEB0.
void GameTextMode();
// 8007AC80: one line of text centred at (x, y) (mode-3 units: x -1..1, y 1 top .. -1 bottom), scale
// (sx, sy), flags (1 / 4 move it down / up half a line, 2 / 8 left / right-align at x), colour (r, g, b
// 0..255, alpha 0..0x80). "~" + a byte switches the colour (801BBFEC.. tables; "~~" back to the given one),
// up to 8 runs. Nothing while a menu counts its items (DAT_80408A20).
void GameTextDraw(float x, float y, float z, float sx, float sy, const char* text, unsigned flags, unsigned r,
                  unsigned g, unsigned b, unsigned a);
// The width 8007AC80 leaves in DAT_8040AF24 for this text and scale (0 when it would draw nothing).
float GameTextWidth(float sx, float sy, const char* text);
// 8007B298: `text` split into up to `maxlines` lines (8 at most, <= 0 = as many as needed) of about `width`
// each (<= 0: 1.5), centred on y (flags 0: split by characters near spaces / punctuation, 8007B0C4), each line
// with GameTextDraw; the x scale shrinks so the widest line fits `width`. (The box / measure-only outputs are not ported: unused.)
// Non-zero flags fill the lines word by word up to `width`.
void GameTextDrawLines(float x, float y, float z, float sx, float sy, float width, const char* text,
                       unsigned flags, unsigned r, unsigned g, unsigned b, int maxlines, unsigned a);
// DAT_8040AF2C: the last GameTextDrawLines' widest line (at most its width).
float GameTextLinesWidth();
// GameTextDrawLines' split and widest line without drawing (the port's phase 0 needs the width before the text).
void GameTextLinesMeasure(float sx, float sy, float width, const char* text, unsigned flags, int maxlines);
// DAT_80408A20 (set by the menu set-up while it counts items).
extern int g_text_counting;

}  // namespace lsw
