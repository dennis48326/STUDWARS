// See gametext.hpp.
#include "game/gametext.hpp"
#include "game/gcmem.hpp"

#include "game/level.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nuqfnt.hpp"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace lsw {

int g_text_counting = 0;  // DAT_80408A20

namespace {

constexpr int kTextIds = 0x4E0;
const char* g_text[kTextIds] = {};  // 803DED88
std::vector<std::string> g_store;   // (the strings: DAT_80408F6C's arena)
std::unique_ptr<QFont> g_font;      // DAT_80408C7C
std::unique_ptr<QFont> g_crawl_font;  // DAT_80408C88 (800E3300's copy)
bool g_font_ready = false;          // DAT_80408CA4

// nustring 800081CC: one UTF-8 character (1..3 bytes).
const char* utf8(const char* s, std::uint32_t& c) {
  const auto* p = reinterpret_cast<const std::uint8_t*>(s);
  const std::uint8_t b = *p++;
  if (b < 0x80) c = b;
  else if ((b & 0xE0) == 0xC0) c = std::uint32_t((b & 0x1F) << 6) | (*p++ & 0x3F);
  else if ((b & 0xF0) == 0xE0) c = std::uint32_t(b << 12) | std::uint32_t((p[0] & 0x3F) << 6) | (p[1] & 0x3F), p += 2;
  else std::fprintf(stderr, "[text] UTF8 character out of unicode range\n"), c = b;  // (8000995C)
  return reinterpret_cast<const char*>(p);
}

// The glyphs of a run (8007BD64 pattern): "~" + one character skipped, unknown characters as '?'.
std::vector<std::uint16_t> glyphs(const char* s) {
  std::vector<std::uint16_t> out;
  while (*s) {
    std::uint32_t c;
    s = utf8(s, c);
    if (c == '~') {
      if (!*s) break;
      s = utf8(s, c);
      continue;
    }
    std::uint16_t g = QFontGlyph(*g_font, c);
    if (g == 0xFFFF) g = QFontGlyph(*g_font, '?');
    out.push_back(g);
  }
  out.push_back(0);
  return out;
}

// The line reader (80006398) and tokenizer (800068F4) of nufpar, for this file's use.
struct Parser {
  const std::vector<char>& d;
  std::size_t at = 0;
  std::string line;
  std::size_t tok = 0;
  bool next_line() {  // true when a line with content was read
    for (;;) {
      if (at >= d.size()) return false;
      line.clear(), tok = 0;
      bool content = false, quote = false;
      for (;;) {
        const char c = at < d.size() ? d[at++] : '\0';
        if (c == '\0') return content;
        if (c == '\r') {
          if (at < d.size()) ++at;  // (the '\n' after it)
          break;
        }
        if (c == '\n') break;
        if (c == '"') quote = !quote, content = true, line += c;
        else if (c == ';' && !quote) {  // comment: the rest of the line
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

}  // namespace

void GameTextLoad() {
  // 800E333C: cleared, then the language names (ids 0..8: "English" ... from 8040969C..).
  std::memset(g_text, 0, sizeof g_text);
  g_store.clear();
  g_store.reserve(2048);
  static const char* const kNames[9] = {"?", "?", "English", "Fran\xC3\xA7" "ais", "Deutsch", "Italiano",
                                        "Espa\xC3\xB1" "ol", "Dansk", "Nederlands"};  // 801A5A7C.., 801DD000, 801DD080
  for (int i = 0; i < 9; ++i) g_text[i] = kNames[i];
  // 800E2944.
  static const char* const kFiles[8] = {"stuff\\english.txt", "stuff\\french.txt",  "stuff\\german.txt",
                                        "stuff\\italian.txt", "stuff\\spanish.txt", "stuff\\danish.txt",
                                        "stuff\\dutch.txt",   "stuff\\japanese.txt"};
  const int lang = (g_language >= 0 && g_language < 8) ? g_language : 0;
  const char* name = kFiles[lang];
  const int size = NuFileSize(name);
  if (size <= 0) {
    std::fprintf(stderr, "[text] %s not found\n", name);
    return;
  }
  std::vector<char> data(static_cast<std::size_t>(size));
  NuFileLoadBuffer(name, data.data(), size);
  Parser p{data};
  int count = 0;
  while (p.next_line()) {
    const std::string id_tok = p.token();
    if (id_tok.empty()) continue;
    const int id = atoi_nu(id_tok.c_str());
    if (unsigned(id - 1) >= 0x4DFu) continue;
    const std::string text = p.token();
    if (!g_text[id]) {
      g_store.push_back(text);
      g_text[id] = g_store.back().c_str();
      ++count;
    }
  }
  std::fprintf(stderr, "[text] %s: %d texts\n", name, count);
}

const char* GameText(int id) { return id >= 0 && id < kTextIds ? g_text[id] : nullptr; }

void GameFontLoad(const char* name) {  // 800E3300 -> 8007BC74
  g_font = QFontCreate(name);
  // 800E3300 sets DAT_80408C98 = 1, so 8007BC74 makes DAT_80408C88 = 8002CDF0(the font, 0x18): a copy of the font
  // (the file copied, flag 1 at +6) with its own material (80024C18(1), the font material's +0xB8..+0xC8 / +0xF4 /
  // +0xF8 copied: the same texture and state), for the crawl's 3D text (800E2D08). (DAT_80408C90 / C94 / C9C: 0.)
  if (g_font) g_crawl_font = std::make_unique<QFont>(*g_font);
  g_font_ready = g_font != nullptr;  // DAT_80408CA4
}

QFont* GameCrawlFont() { return g_crawl_font.get(); }

std::vector<std::uint16_t> GameTextGlyphs(const char* text) { return glyphs(text); }  // 8007BD64

bool GameFontReady() { return g_font_ready; }

void GameTextMode() {  // 8007BF24
  // (The port: its text draws at once, after the display lists ran, so the konst alpha the last list item left
  // (DAT_8040ADE1, NuMtlAlphaCmd) is set back to 0xFF first; the original's text items carry their own.)
  NuMtlAlphaCmd(nullptr);
  QFontSetMode(3);
  QFontSetSpaceWidth(12.0f);  // DAT_8019BC44
  if (g_font) QFontBegin2D(*g_font);
}

int g_text_keep_colour = 0;  // DAT_80408CB0
float g_lines_width = 0.0f;  // DAT_8040AF2C: 8007B298's widest line (at most its width)
bool g_lines_measure = false;  // (the port's measure-only call)

void GameTextDraw(float x, float y, float z, float sx, float sy, const char* text, unsigned flags, unsigned r,
                  unsigned g, unsigned b, unsigned a) {  // 8007AC80
  if (!g_font_ready || !text || !*text || g_text_counting) return;
  QFont& f = *g_font;
  const std::vector<std::uint16_t> all = glyphs(text);
  QFontSetScale(f, sx * 1.0f, sy * 1.0f);  // x DAT_80408CA8
  const float w = QFontWidth(f, all.data());   // DAT_8040AF24
  const float h = QFontHeight(f);              // DAT_8040AF20
  const float half = h * 0.5f;
  float ty = y - half;
  if (flags & 4) ty -= half;
  else if (flags & 1) ty += half;
  if (!(flags & 2)) x -= (flags & 8) ? w : w * 0.5f;
  // The runs: "~" + c ends a run; the next one's colour from the tables by c ("~~" = the given colour). The tables
  // 801BBFEC (red) / 801BBFF8 (green) / 801BC004 (blue) are indexed by the raw byte: their first 12 bytes are zero,
  // and the digits read the data after them (from 801BC01C): '0' white, '1' red, '2' green, '3' blue, '4' cyan,
  // '5' magenta, ... at 0x80 (the font's full colour). The button glyphs are drawn in "~0" (8009CD4C).
  const std::uint32_t base = (a << 24) | ((b >> 1) << 16) | ((g >> 1) << 8) | (r >> 1);
  std::vector<std::string> runs(1);
  std::vector<std::uint32_t> colours{base};
  for (std::size_t i = 0; text[i]; ++i) {
    if (text[i] == '~') {
      ++i;
      if (runs.size() < 8) {
        const std::uint8_t c = std::uint8_t(text[i]);
        runs.emplace_back();
        colours.push_back(c == '~' ? base
                                   : (a << 24) | (std::uint32_t(gc::load<std::uint8_t>(0x801BC004u + c)) << 16) |
                                         (std::uint32_t(gc::load<std::uint8_t>(0x801BBFF8u + c)) << 8) |
                                         gc::load<std::uint8_t>(0x801BBFECu + c));
      }
      if (!text[i]) break;
    } else if (runs.back().size() < 0x7F) {
      runs.back() += text[i];
    }
  }
  for (std::size_t k = 0; k < runs.size(); ++k) {
    const std::vector<std::uint16_t> gl = glyphs(runs[k].c_str());
    const float rw = QFontWidth(f, gl.data());
    if (x <= 1.0f && -1.0f <= x + rw && -1.0f <= ty && ty <= 1.0f - h) {
      if (k != 0 || !g_text_keep_colour) QFontSetColour(f, colours[k]);  // (DAT_80408CB0: 8007B298's later lines)
      QFontSetPos(f, x, ty, z);
      QFontDraw(f, gl.data());
      x += rw;
    }
  }
}

namespace {

bool cont(char c) { return std::uint8_t(c + 0x80) < 0x40; }  // a UTF-8 continuation byte

// 8007B0C4: a break near character `at` of `t`: up to 11 steps forward and back for ' ' (not before '!' / '?'),
// '.' (not before '.'), ',' or '-'; else `at`, moved off "~" colour codes.
int find_break(const char* t, int at) {
  while (cont(t[at])) --at;
  const int len = int(std::strlen(t));
  const char* fw = t + at;
  const char* bk = fw;
  int f = at, b = at;
  auto is_break = [](const char* p) {
    const unsigned c = std::uint8_t(*p);
    if (c == ' ' && p[1] != '!' && p[1] != '?') return true;
    if (c == '.' && p[1] != '.') return true;
    return c - 0x2Cu < 2u;  // ',' '-'
  };
  for (int i = 0; i < 11; ++i) {
    if (f < len && is_break(fw)) return f;
    if (f < len - 1) ++fw, ++f;
    const char* back = bk;
    while (cont(*fw)) ++fw, ++f;
    if (b >= 0) {
      if (is_break(back)) return b;
      if (b > 0) --bk, --b;
    }
    while (cont(*bk)) --bk, --b;
  }
  if (t[at] == '~') {
    if (at < 1 || t[at - 1] != '~') return at;
  } else {
    if (at < 1 || t[at - 1] != '~') return at;
    if (at < 2 || t[at - 2] == '~') return at;
  }
  return at - 1;
}

float text_width(QFont& f, const char* s) {
  const std::vector<std::uint16_t> g = glyphs(s);
  return QFontWidth(f, g.data());
}

}  // namespace

float GameTextLinesWidth() { return g_lines_width; }
void GameTextLinesMeasure(float sx, float sy, float width, const char* text, unsigned flags, int maxlines) {
  g_lines_measure = true;
  GameTextDrawLines(0.0f, 0.0f, 1.0f, sx, sy, width, text, flags, 0, 0, 0, maxlines, 0);
  g_lines_measure = false;
}

float GameTextWidth(float sx, float sy, const char* text) {  // 8007AC80's DAT_8040AF24 (0 when nothing is drawn)
  if (!g_font_ready || !text || !*text || g_text_counting) return 0.0f;
  QFont& f = *g_font;
  QFontSetScale(f, sx * 1.0f, sy * 1.0f);
  return text_width(f, text);
}

void GameTextDrawLines(float x, float y, float z, float sx, float sy, float width, const char* text,
                       unsigned flags, unsigned r, unsigned g, unsigned b, int maxlines, unsigned a) {  // 8007B298
  if (!g_font_ready || !text || !*text || g_text_counting) return;
  QFont& f = *g_font;
  QFontSetScale(f, sx * 1.0f, sy * 1.0f);  // x DAT_80408CA8
  float widest = text_width(f, text);
  const float h = QFontHeight(f);
  if (width <= 0.0f) width = 1.5f;  // DAT_80408CAC
  int n = int(widest / width);  // the last line's index
  if (maxlines > 8) maxlines = 8;
  if (maxlines > 0 && maxlines < n + 1) n = maxlines - 1;
  const int len = int(std::strlen(text));
  std::string lines[9];
  if (n >= 1) {
    widest = 0.0f;
    if (flags != 0) {
      // The word fill (non-zero flags): each line from after the last one's end (spaces skipped); the last line
      // takes the rest, the others grow word by word (a word ends at a space, '-', '.' or ','; the delimiter is
      // kept unless a space) while the measured part is narrower than `width`, ending at the last fitting end.
      int prev_end = 0;
      for (int i = 0; i <= n; ++i) {
        int st = i == 0 ? 0 : prev_end + 1;
        while (text[st] == ' ') ++st;
        int e;
        if (i == n) {
          e = len - 1;
        } else {
          float cur = 0.0f;
          int k = st;
          e = st;
          while (cur < width) {
            const int at = k;
            do ++k;
            while (text[k] == ' ');
            if (k < len) {
              char c = text[k];
              bool end = false;
              while (c == ' ') {
                if (len <= ++k) {
                  end = true;
                  break;
                }
                c = text[k];
              }
              if (!end)
                for (; k < len && (c = text[k], c != ' ') && c != '-' && c != '.' && c != ','; ++k) {
                }
            }
            if (k == len) {
              e = k - 1;
              break;
            }
            while (text[k] == ' ') --k;
            int cnt = k - st + 1;
            if (cnt > 0xFF) cnt = 0xFF;
            cur = text_width(f, std::string(text + st, std::size_t(cnt < 0 ? 0 : cnt)).c_str());
            e = at;
          }
        }
        int cnt = e - st + 1;
        if (cnt > 0xFF) cnt = 0xFF;
        lines[i] = cnt > 0 ? std::string(text + st, strnlen(text + st, std::size_t(cnt))) : std::string();
        const float w = text_width(f, lines[i].c_str());
        if (widest < w) widest = w;
        prev_end = e;
      }
    }
    for (int i = 0; flags == 0 && i <= n; ++i) {
      int s = i == 0 ? 0 : find_break(text, i * (len / (n + 1)));
      int e = i == n ? len : find_break(text, (i + 1) * (len / (n + 1)));
      char c = text[s];
      if (int(std::uint8_t(text[e])) - 0x2C > 2)  // a break inside a word: the line ends before it
        do --e;
        while (cont(text[e]));
      while (text[e] == ' ') --e;
      while (c == ' ' || c == '-' || c == '.' || c == ',') c = text[++s];
      int cnt = e - s + 1;
      if (cnt > 0xFF) cnt = 0xFF;
      lines[i] = cnt > 0 ? std::string(text + s, strnlen(text + s, std::size_t(cnt))) : std::string();
      const float w = text_width(f, lines[i].c_str());
      if (widest < w) widest = w;
    }
  }
  if (width < widest) sx *= width / widest;
  g_lines_width = width < widest ? width : widest;  // DAT_8040AF2C
  if (g_lines_measure) return;
  g_text_keep_colour = 0;
  if (n < 1) {
    GameTextDraw(x, y, z, sx, sy, text, flags, r, g, b, a);
  } else {
    for (int i = 0; i <= n; ++i) {
      float ly;
      if (flags & 1) ly = float(i) * h + y;
      else if (flags & 4) ly = float(i) * h + (y - float(n) * h);
      else ly = float(i) * h + (y - float(n) * 0.5f * h);  // DAT_8019BC40
      if (i != 0) g_text_keep_colour = 1;
      GameTextDraw(x, ly, z, sx, sy, lines[i].c_str(), flags, r, g, b, a);
    }
  }
  g_text_keep_colour = 0;
}

}  // namespace lsw
