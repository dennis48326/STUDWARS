// ChapterInfoLoad 800AD48C: every area's chapter text (Levels\<dir>\<name>.txt) into the area table. TOT-only
// (LSW1 had no chapter files). Called from 80035C74 at boot.
#include "game/chapter.hpp"

#include "game/tables.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nustring.hpp"

#include <cstring>
#include <string>

namespace tot {

namespace {

constexpr int kBufSize = 0x11800;
char g_buf[kBufSize + 1];  // DAT_8033E9D4

// 80068A70 (music id by name in the music list from audio\music.txt): not ported yet.
int music_id(const char* name) {
  stub_hit(0x80068A70, "music id by name (audio\\music.txt not loaded)");
  return -1;
}

// The character table's index by name (APICharacterSysInit's 240 records of 0x48 bytes, name at +0x0C): not
// loaded yet, so no name is found.
int character_index(const char* name) {
  stub_hit(0x800AD48C, "character table not loaded: chapter characters are not matched");
  return -1;
}

// A name after `key` (letters, digits, '_', up to 0x3E characters or a '"').
int read_name(const char* p, char* out) {
  int n = 0;
  unsigned c = static_cast<unsigned char>(*p);
  if (c != '"')
    while (c - 'a' < 26 || c - 'A' < 26 || c - '0' < 10 || c == '_') {
      out[n] = p[n];
      ++n;
      if (n > 0x3E || (c = static_cast<unsigned char>(p[n])) == '"') break;
    }
  out[n] = 0;
  return n;
}

// "<key><number>": the number (an optional '-' then digits) into *value; true when the key is there. A key
// followed by no number leaves *value as it was (the original's shared local: kept across fields and areas).
bool read_number(const char* key, int* value) {
  const char* at = NuStrIStr(g_buf, key);  // (DAT_80401430)
  if (!at) return false;
  const char* p = at + std::strlen(key);
  char num[0x20];
  int n = 0;
  unsigned c = static_cast<unsigned char>(*p);
  if (c - '0' < 10 || c == '-') {
    do num[n] = p[n], ++n, c = static_cast<unsigned char>(p[n]);
    while (c - '0' < 10 && n < int(sizeof num) - 1);
  }
  if (n) num[n] = 0, *value = NuStrAToI(num);
  return true;
}

}  // namespace

int g_chapterFilesRead = 0;

void ChapterInfoLoad() {  // 800AD48C
  static int value = 0;  // (local_68: never initialised in the original; only reached through a bare key)
  for (int a = 0; a < kAreaCount - 1; ++a) {  // (the last area, the map, is skipped)
    AreaEntry& ar = Area(a);
    ar.characters.clear();
    const std::uint8_t f = ar.raw[0x2A];
    if (f & 2) continue;
    const std::string path = std::string("levels\\") + ar.dir + "\\" + ar.name + ".txt";
    const int size = NuFileLoadBuffer(path.c_str(), g_buf, kBufSize);
    if (size <= 0) continue;
    ++g_chapterFilesRead;
    g_buf[size] = 0;
    // Comments (';' or "//" to the end of the line) removed in place. A '/' not followed by '/' is dropped too
    // (the original steps over it before testing the next character).
    {
      const int len = int(std::strlen(g_buf));
      char *dst = g_buf, *src = g_buf, *last = g_buf;
      int count = 0;
      do {
        if (*src == ';' || (*src == '/' && *++src == '/')) {
          ++src;
          while (*src != '\r' && *src != '\n' && *src) ++src;
        }
        last = dst + 1;
        ++count;
        *dst = *src++;
        dst = last;
      } while (src <= g_buf + len);
      *last = 0;
      g_buf[count] = 0;
    }
    // characters_start ... characters_end: character="<name>",resident entries become the area's list (+0x64).
    if (const char* start = NuStrIStr(g_buf, "characters_start")) {
      char* body = const_cast<char*>(start) + std::strlen("characters_start");
      const char* again = NuStrIStr(body, "characters_start");
      char* end = const_cast<char*>(NuStrIStr(body, "characters_end"));
      if (end && (!again || end <= again)) {
        const char saved = *end;
        *end = 0;
        const char* key = "character=\"";
        const int keyLen = int(std::strlen(key));
        const char* p = body;
        while (const char* at = NuStrIStr(p, key)) {
          const char* nameAt = at + keyLen;
          char name[0x40];
          const int n = read_name(nameAt, name);
          if (n < 1) {
            p += keyLen;  // (the original advances its search start by the key's length, not past the match)
            continue;
          }
          const int ch = character_index(name);
          p = nameAt + n + 1;
          if (ch != -1 && NuStrIStr(p, ",resident") == p) {
            ar.characters.push_back(std::int16_t(ch));
            p = nameAt + n + 10;
          }
        }
        *end = saved;
      }
    }
    if (!ar.characters.empty()) ar.characters.push_back(-1);
    if (read_number("story_coins=", &value)) put_be32(ar.raw + 0x2C, std::uint32_t(value));
    if (read_number("freeplay_coins=", &value)) put_be32(ar.raw + 0x30, std::uint32_t(value));
    if (read_number("timetrial_time=", &value)) put_be16(ar.raw + 0x34, std::uint16_t(value));
    if (const char* at = NuStrIStr(g_buf, "music=\"")) {
      char name[0x40];
      if (read_name(at + std::strlen("music=\""), name) > 0) {
        const int id = music_id(name);
        put_be16(ar.raw + 0x68, std::uint16_t(id));
        if (id != -1)
          for (int k = 0; k < ar.level_count(); ++k) {
            LevelEntry& lv = Level(ar.list[k]);
            if ((lv.flags() & 0x462) == 2) put_be16(lv.raw + 0x2C, std::uint16_t(id)), put_be16(lv.raw + 0x4E, std::uint16_t(id));
          }
      }
    }
  }
}

}  // namespace tot
