// gameapi ai/aisys/aisys.c (port): the level's .ai2 and its spawn records. See aisys.hpp.
#include "game/aisys.hpp"
#include "game/parts.hpp"
#include "game/aiaware.hpp"
#include "game/aimove.hpp"
#include "game/aiscript.hpp"
#include "game/apisave.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/level.hpp"
#include "game/pathcnx.hpp"
#include "game/pickups.hpp"
#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/numath.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <cctype>
#ifndef _WIN32
#include <strings.h>
#endif

namespace lsw {

namespace {

std::unique_ptr<AiSys> g_aisys;            // world +0x2E8 (one world is played at a time in the port)
const LevelWorld* g_aisys_world = nullptr;

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_AI") != nullptr;
  return t;
}

int stricmp_(const std::string& a, const std::string& b) {  // nustring_80007DA4
#ifdef _WIN32
  return _stricmp(a.c_str(), b.c_str());
#else
  return strcasecmp(a.c_str(), b.c_str());
#endif
}

// The stream readers (8006F0BC opens, 0x1000-byte buffer): 8006F28C float, 8006F37C int, 8006F55C int16 (signed),
// 8006F71C int8 (signed), 8006F7E8 bytes. Byte-swapped (8006F8A8(1)): the file is little-endian. Past the end the
// port reads zeros (the original's buffer would hold stale bytes; no disc file reaches it).
struct Stream {
  std::vector<std::uint8_t> b;
  std::size_t p = 0;
  std::uint8_t byte() { return p < b.size() ? b[p++] : (++p, 0); }
  std::int32_t i32() {
    std::uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v |= std::uint32_t(byte()) << (8 * k);
    return std::int32_t(v);
  }
  std::int32_t i16() {
    std::uint32_t v = byte();
    v |= std::uint32_t(byte()) << 8;
    return std::int16_t(v);
  }
  std::int32_t i8() { return std::int8_t(byte()); }
  float f32() {
    const std::uint32_t v = std::uint32_t(i32());
    float f;
    std::memcpy(&f, &v, 4);
    return f;
  }
  std::vector<std::uint8_t> bytes(int n) {
    std::vector<std::uint8_t> v;
    for (int k = 0; k < n; ++k) v.push_back(byte());
    return v;
  }
  std::string str(int n) {
    std::string s;
    bool end = false;
    for (int k = 0; k < n; ++k) {
      const char ch = char(byte());
      if (!ch) end = true;
      if (!end) s += ch;
    }
    return s;
  }
};

// 80085A50: the paths.
void read_paths(Stream& r, int ver, std::vector<AiPath>& out) {
  const int n = r.i32() & 0xFF;  // (kept in a byte, path list +0)
  for (int i = 0; i < n; ++i) {
    AiPath p;
    p.name = r.str(0x10);
    const int nnodes = r.i8() & 0xFF;  // +0x10
    p.x11 = std::uint8_t(r.i8());
    const int nlinks = (ver == 1 ? r.i8() : r.i16()) & 0xFFFF;  // +0x12
    for (int k = 0; k < nlinks; ++k) {
      AiLink l;
      l.a = std::uint8_t(r.i8());
      l.b = std::uint8_t(r.i8());
      if (ver < 9) l.f4 = r.i8(), l.f8 = r.i8();
      else if (ver < 0xC) l.f4 = r.i16(), l.f8 = r.i16();
      else l.f4 = r.i32(), l.f8 = r.i32();
      l.x14 = std::int16_t(r.i16());
      l.x16 = std::int16_t(r.i16());
      l.x18 = r.f32();
      l.x1c = r.f32();
      p.links.push_back(l);
    }
    if (ver == 1) r.i8();
    for (int k = 0; k < nnodes; ++k) {
      AiNode d;
      const int len = r.i32();
      if (len) d.name = r.str(len);
      d.pos[0] = r.f32(), d.pos[1] = r.f32(), d.pos[2] = r.f32();
      d.r = r.f32();
      d.r2 = d.r * d.r;
      if (ver < 8) d.ylo = d.pos[1] - 0.2f, d.yhi = d.pos[1] + 0.2f;  // DAT_80408CDC
      else d.ylo = r.f32(), d.yhi = r.f32();
      d.x1c = d.ylo - d.pos[1], d.x24 = d.yhi - d.pos[1];
      d.nlinks = std::uint8_t(r.i8());
      d.x29 = std::uint8_t(r.i8());
      r.i8();
      d.x2b = std::uint8_t(r.i8());
      d.x2c = std::int16_t(r.i16());
      r.i8();
      const int sl = r.i8();
      if (sl != 0) {
        d.special = r.str(sl);  // (looked up in AISysLoad: 80012D00 -> +0x3C, +0x2A found)
        d.special_v[0] = r.f32(), d.special_v[1] = r.f32(), d.special_v[2] = r.f32();
      }
      if (!p.links.empty() && d.nlinks) {
        for (int m = 0; m < d.nlinks; ++m) d.links.push_back(r.i16());
        if (d.nlinks & 1) r.i16();  // (word +0x28 & 0x1000000: an odd count's padding)
      }
      if (ver > 4) d.x54 = std::int16_t(r.i16()), d.x56 = std::int16_t(r.i16());
      p.nodes.push_back(std::move(d));
    }
    for (int k = 0; k < nnodes; ++k) p.table.push_back(r.bytes(nnodes));
    if (ver > 4) {
      const int ns = r.i8() & 0xFF;  // +0x14
      for (int k = 0; k < ns; ++k) {
        AiPathSet t;
        const int len = r.i8();
        if (len != 0) {
          t.name = r.str(len);
          t.n10 = std::uint8_t(r.i8());
          t.n11 = std::uint8_t(r.i8());
          r.i8(), r.i8();
          if (nnodes && t.n10) {
            t.b4 = r.bytes(nnodes);
            t.b8 = r.bytes(t.n10);
            for (int m = 0; m < t.n10; ++m) t.rows.push_back(r.bytes(t.n10));
            if (t.n11) t.bc = r.bytes(t.n11);
          }
        }
        // The set's users (80085A50): each name through DAT_80408D08 (8012CD50, CharScriptIndex: the level's type
        // list, "Everyone" 0x40, none 0xFF): below 0x40 that bit in both 64-bit masks (+0x18 / +0x20), else +0x18
        // all ones and +0x20's top bit.
        for (int m = r.i8(); 0 < m; --m) {
          const std::string user = r.str(r.i8());
          const int k = CharScriptIndex(user.c_str());
          if (k < 0x40) {
            const std::uint64_t b = std::uint64_t(1) << k;
            t.mask[0] |= std::uint32_t(b >> 32), t.mask[1] |= std::uint32_t(b);
            t.mask[2] |= std::uint32_t(b >> 32), t.mask[3] |= std::uint32_t(b);
          } else {
            t.mask[0] = t.mask[1] = 0xFFFFFFFFu;
            t.mask[2] |= 0x80000000u;
          }
        }
        p.sets.push_back(std::move(t));
      }
    }
    out.push_back(std::move(p));
  }
}

// 8012CE74 (DAT_80408D14): a character name -> its type, 0xFF none.
std::uint8_t char_type(const std::string& name) {
  for (int t = 0; t < kCharTypes; ++t) {
    const CharEntry& e = Char(t);
    if (e.file && stricmp_(name, e.file) == 0) return std::uint8_t(t);
  }
  return 0xFF;
}

template <class T>
int by_name(const std::vector<T>& v, const std::string& name) {
  for (std::size_t i = 0; i < v.size(); ++i)
    if (stricmp_(v[i].name, name) == 0) return int(i);
  return -1;
}

// 8012A138 (DAT_80408D34, v > 6): link flags converted (v < 12), then a name (<= 8 bytes); "LEGO" -> an int and an
// 8008F0C8 buffer (+0x137C). The files store the name's length as an int: the byte read is 5, the 5 bytes are
// "\0\0\0LE", so nothing more is read (as on the console).
void read_tail(Stream& r, AiSys& s) {
  if (s.version < 0xC) {
    for (AiPath& p : s.paths)
      for (AiLink& l : p.links)
        for (std::int32_t* w : {&l.f4, &l.f8}) {
          const std::uint32_t v = std::uint32_t(*w);
          std::uint32_t o = 0;
          if (v & 1) o = 1;
          if (v & 2) o |= 2;
          if (v & 8) o |= 0x40000000u;
          if (v & 0x10) o |= 0x80000000u;
          if (v & 0x20) o |= 4;
          if (v & 0x40) o |= 8;
          if (v & 0x80) o |= 0x10;
          if (v & 0x100) o |= 0x20;
          *w = std::int32_t(o);
        }
  }
  // Test hook (not in the original): LSW_LINK_SURVEY=1 lists the links' flag words (per direction) by value.
  if (std::getenv("LSW_LINK_SURVEY")) {
    std::map<std::uint32_t, int> seen;
    for (const AiPath& p : s.paths)
      for (const AiLink& l : p.links) ++seen[std::uint32_t(l.f4)], ++seen[std::uint32_t(l.f8)];
    for (const auto& [v, k] : seen)
      if (v) std::fprintf(stderr, "[linksurvey] flags 0x%08X x%d\n", v, k);
  }
  const int n = r.i8();
  if (n != 0 && n < 9) {
    const std::string name = r.str(n);
    if (name == "LEGO") {  // DAT_801ACEF0
      s.x137c = r.i32();
      stub_hit(0x8008F0C8, "AI: the tail's buffer (+0x137C)");
    }
  }
}

void read_ai2(Stream& r, AiSys& s) {
  const int ver = s.version = r.i32();
  read_paths(r, ver, s.paths);
  if (ver > 3) {
    for (int n = r.i32(), i = 0; i < n; ++i) {
      AiArea a;
      a.name = r.str(0x10);
      for (float& f : a.centre) f = r.f32();
      for (float& f : a.half) f = r.f32();
      a.angle = std::int16_t(r.i16());
      r.i8(), r.i8();
      if (std::getenv("LSW_TRACE_AREAS"))  // (not in the original)
        std::fprintf(stderr, "[ai] area %s at (%.2f %.2f %.2f) half (%.2f %.2f %.2f)\n", a.name.c_str(), a.centre[0],
                     a.centre[1], a.centre[2], a.half[0], a.half[1], a.half[2]);
      s.areas.push_back(a);
    }
  }
  if (!s.paths.empty() && ver > 5) {  // (only with a path list)
    for (int n = r.i32(), i = 0; i < n; ++i) {
      AiLocator l;
      l.name = r.str(0x10);
      for (float& f : l.pos) f = r.f32();
      l.angle = r.i16();
      l.path = r.i8() & 0xFF;
      l.x28 = std::uint8_t(r.i8());
      l.link = r.i16();
      l.x30 = r.f32();
      l.x34 = r.f32();
      if (ver > 0xE) l.x38 = r.i32();
      if (l.path >= int(s.paths.size())) l.path = -1;
      s.locators.push_back(l);
    }
  }
  for (int n = r.i32(), i = 0; i < n; ++i) {
    AiSpawn p;
    p.name = r.str(0x10);
    p.script = r.str(0x10);
    if (p.script.empty()) p.script = "default";
    p.char_name = r.str(ver < 0xE ? 0x10 : 0x20);
    p.type = char_type(p.char_name);
    for (float& f : p.pos) f = r.f32();
    p.angle = r.i16();
    p.count = std::uint8_t(r.i8());
    p.cols = std::uint8_t(r.i8());
    p.member_mask = std::uint32_t(r.i32());
    p.dx = r.f32();
    p.dz = r.f32();
    p.flags = r.i32();
    p.path = r.i8() & 0xFF;
    if (p.path >= int(s.paths.size())) p.path = -1;
    p.x48 = std::int8_t(r.i8());
    p.link = r.i16();
    if (ver > 2)
      for (float& f : p.x6c) f = r.f32();
    if (ver > 3 && r.i32() != 0) p.area = by_name(s.areas, r.str(0x10));
    if (ver > 5 && r.i32() != 0) p.locator = by_name(s.locators, r.str(0x10));
    if (ver < 8) {
      p.level = 1;  // (DAT_80408CE0 = 0x01000000: the word's first byte)
    } else {
      p.level = std::uint8_t(r.i8());
      p.x89 = std::int8_t(r.i8());
      p.x8a = std::int8_t(r.i8());
      p.mode = std::uint8_t(r.i8());
      p.x8c = r.f32();
      p.x90 = r.f32();
    }
    if (ver >= 10) p.delay = r.f32();
    if (p.mode == 1) p.mode_area = by_name(s.areas, r.str(0x10));
    if (ver < 0xB) {
      stub_hit(0x80086A04, "AI: old spawn records' +0x98..+0xA4 callbacks");  // (1.0 without them)
    } else {
      for (float& f : p.x98) f = r.f32();
      r.i32();
    }
    s.spawns.push_back(std::move(p));
  }
  if (ver > 0xC) {
    for (int n = r.i32(), i = 0; i < n; ++i) {
      AiRec4C c;
      c.x48 = 1;
      c.f[0] = r.f32();
      c.f[1] = r.f32();
      c.f[2] = r.f32();
      c.f[0x11] = c.f[3] = c.f[0x10] = r.f32();  // +0x44 = +0x0C = +0x40
      c.f[4] = r.f32();
      c.f[6] = r.f32();
      c.f[7] = c.f[6] - c.f[1];  // +0x1C
      c.f[5] = c.f[4] - c.f[1];  // +0x14
      if (ver < 0xF) {
        r.i8(), r.i8(), r.i8();
      } else {
        c.x38 = r.i32();
        c.f[0x10] = r.f32();
        c.f[0x11] = r.f32();
        c.x4a = std::uint8_t(r.i8());
        r.i8(), r.i8();
      }
      c.x49 = std::uint8_t(r.i8());
      const int len = r.i8();
      if (len != 0) {
        c.special = r.str(len);
        c.f[0xB] = r.f32(), c.f[0xC] = r.f32(), c.f[0xD] = r.f32();
        if (ver >= 0xF) c.x3c = r.i32();
      }
      s.recs.push_back(std::move(c));
    }
  }
  if (ver > 6) read_tail(r, s);
}

// 8008F180: the first free group slot for a spawn record's members.
AiGroup* group_new(AiSys& s, float dx, float dz, float speed, int cols) {
  if (cols == 0) return nullptr;
  for (AiGroup& g : s.groups) {
    if (std::int32_t(g.flags) < 0) continue;
    g.flags |= 0x80000000u;
    g.cols = std::uint8_t(cols);
    g.dx = dx;
    g.dz = dz;
    g.speed = speed;
    g.flags &= ~0x10000000u;
    return &g;
  }
  if (std::getenv("LSW_TRACE_AI")) std::fprintf(stderr, "[ai] no free group slot (all 16 in use)\n");  // (not in the original)
  return nullptr;
}

// 800868B4: c joins the group (at most 16, 4 rows).
void group_add(AiGroup* g, Creature& c) {
  if (!g) return;
  const unsigned n = g->count;
  if (15 < n) return;
  const unsigned cols = g->cols;
  unsigned rows = (n + 1) / cols;
  if (n + 1 != rows * cols) ++rows;
  if (4 < rows) return;
  if (n == 0) {
    g->leader = &c;
    if (g->dx <= 0.0f) {  // DAT_8019C76C
      g->width = 0.0f;
      g->turn = 100;
    } else {
      const float w = g->dx * (float(cols) - 1.0f) * 0.5f;  // DAT_8019C778 / 8019C77C
      g->width = w;
      g->turn = std::int16_t(int((g->speed / (w * 60.0f)) * 10430.378f));  // DAT_8019C780 / 8019C784
    }
  }
  g->rows = std::uint8_t(rows);
  c.group = g;  // (the AI record's +0xF0 .. +0xF6: c + 0x2A0 + 0xF0 = +0x390)
  c.x394 = std::uint8_t(n);
  c.x396 = std::uint8_t(n / cols);
  c.x395 = std::uint8_t(n - (n / cols) * cols);
  g->members[n] = &c;
  g->count = std::uint8_t(n + 1);
}

// The player creature DAT_80409004 (800ABCC8): player 1 when its pad controls it, else player 2's.
Creature* lead_player() {
  for (int i = 0; i < 2; ++i)
    if (g_players[i] && (g_players[i]->f20c & 0x1000000u)) return g_players[i];
  return nullptr;
}

// The area's 64-bit mask has the creature's bit (+0x291; the mask +0x30 high word / +0x34 low word).
bool area_has(const AiArea& a, const Creature& c) {
  const int i = c.index;
  return i < 32 ? (a.mask[1] >> i) & 1 : (a.mask[0] >> (i - 32)) & 1;
}

std::uint8_t difficulty() { return g_progress[1]; }  // DAT_803E0298 byte 1

}  // namespace

std::uint8_t AIDifficulty() { return difficulty(); }

AiSys* AISys() {
  const LevelWorld* w = CurrentWorld();
  return g_aisys && w == g_aisys_world ? g_aisys.get() : nullptr;
}

void AISysLoad(LevelWorld& w) {  // 80086A04
  g_aisys = std::make_unique<AiSys>();
  g_aisys_world = &w;
  // "levels\<dir>\<ai>\<name>.ai2": <ai> is "ai_freeplay" in free play when that folder exists (DAT_804091F8:
  // free play is not ported).
  const std::string name = w.path + "\\ai\\" + w.entry->name + ".ai2";
  Stream r;
  const int size = NuFileSize(name.c_str());
  if (0 < size) {
    r.b.resize(std::size_t(size));
    if (NuFileLoadBuffer(name.c_str(), r.b.data(), size) == size) {
      g_aisys->loaded = true;
      read_ai2(r, *g_aisys);
    }
  }
  // 80085A50 (at the read): each node's special looked up in the level scene (80012D00, with the warning); +0x2A =
  // found.
  for (AiPath& pa : g_aisys->paths)
    for (AiNode& n : pa.nodes)
      if (!n.special.empty()) n.has_special = NuSpecialFind(w.scene.get(), &n.sp, n.special.c_str(), 1) ? 1 : 0;
  // 80086A04 (at the read): an antinode's special the same way; +0x4B = found.
  for (AiRec4C& c : g_aisys->recs)
    if (!c.special.empty()) c.x4b = NuSpecialFind(w.scene.get(), &c.sp, c.special.c_str(), 1) ? 1 : 0;
  const AiSys& s = *g_aisys;
  std::fprintf(stderr, "[ai] %s: %s v%d, %zu paths, %zu areas, %zu locators, %zu spawn records, %zu 0x4C records%s\n",
               name.c_str(), s.loaded ? "loaded" : "missing", s.version, s.paths.size(), s.areas.size(),
               s.locators.size(), s.spawns.size(), s.recs.size(),
               s.loaded && r.p > r.b.size() ? " (read past the end)" : "");
  // LSW_STUB_SURVEY (test hook, not in the original): the data behind the AI stubs (path sets 8008A370 / 8008B204 /
  // 8008B79C / 8008CF0C / 80089440, node specials 8008A914, the tail's buffer 8008F0C8, old spawn records 80086A04).
  if (std::getenv("LSW_STUB_SURVEY") && s.loaded) {
    int sets = 0, specials = 0, paths_with_sets = 0;
    for (const AiPath& pa : s.paths) {
      sets += int(pa.sets.size());
      paths_with_sets += !pa.sets.empty();
      for (const auto& n : pa.nodes) specials += n.has_special != 0;
    }
    std::fprintf(stderr, "[stub survey] ai %s: v%d, path sets %d (in %d paths), node specials %d, tail +0x137C %d\n",
                 w.entry->name, s.version, sets, paths_with_sets, specials, s.x137c);
  }
  if (trace())
    for (const AiSpawn& p : s.spawns)
      std::fprintf(stderr, "[ai]   %s: %s (type 0x%02X) x%d mask 0x%X, script %s, at (%.3f %.3f %.3f) angle 0x%04X, "
                   "level %d, mode %d, delay %.2f, area %d, locator %d, mode area %d\n",
                   p.name.c_str(), p.char_name.c_str(), p.type, p.count, p.member_mask, p.script.c_str(), p.pos[0],
                   p.pos[1], p.pos[2], p.angle & 0xFFFF, p.level, p.mode, p.delay, p.area, p.locator, p.mode_area);
  AIPathsReset(*g_aisys);
  AIAwareReset();
  // Its end: 8007E3CC("levels\<dir>\ai", .., aisys): the level's scripts.
  AIScriptsLoadLevel(*g_aisys, w.path + "\\ai");
}

void AISysModeStart() {  // 8012C884
  AiSys* s = AISys();
  if (!s) return;
  s->cur_path = 0;  // 8008F294(aisys, 0): the first path current (+0xC's +8)
  // The level scripts "Level", "Level1".."Level7"
  // (80083754 in the level's list) each get a context (world +0x2F0 + i x 0x50) at its Base.
  s->level_ctx_count = 0;
  for (int i = 0; i < 8; ++i) {
    char name[16];
    if (i == 0) std::snprintf(name, sizeof name, "Level");
    else std::snprintf(name, sizeof name, "Level%d", i);
    if (!AIScriptFind(s, name, false, true, false)) continue;
    ScriptCtx& ctx = s->level_ctx[s->level_ctx_count++];
    ctx = ScriptCtx{};
    AIScriptSet(s, nullptr, ctx, nullptr, name, nullptr, false, nullptr, nullptr);
  }
  PathCnxPoolReset(s->cnx.get());  // 8012CB04(world +0x570)
  // 800A4C78: every spawn record's members made, inactive (DAT_80408FB4 == 0).
  for (std::size_t k = 0; k < s->spawns.size(); ++k) {
    const AiSpawn& r = s->spawns[k];
    AiGroup* g = nullptr;
    for (int i = 0; i < r.count; ++i) {
      if (!((i < 32 ? r.member_mask >> i : 0) & 1)) continue;  // (8015B004: the 64-bit (0, mask) >> i)
      if (r.type == 0xFF) continue;
      Creature* c = AddCreature(r.type, 1);
      if (!c) {
        std::fprintf(stderr, "[ai] %s: %s (type 0x%02X) not made (model not loaded?)\n", r.name.c_str(),
                     r.char_name.c_str(), r.type);
        continue;
      }
      c->f20c &= ~0x80000u;
      const std::uint32_t ef = c->chr->flags();  // (char entry +0x04)
      c->f208 |= 0x400;
      if (ef & 0x200) c->f208 |= 0x404;
      else if (ef & 4) c->f208 |= 0x401;
      if (ef & 0x400) c->f105c |= 1;
      if (ef & 0x2000) c->f105c |= 4;
      c->x346 = std::uint8_t(k);
      if (i == 0 && 1 < r.count && r.delay == 0.0f)
        g = group_new(*s, r.dx, r.dz, bef32(c->chr->info()->raw + 0x18), r.cols);
      if (g) group_add(g, *c);
      c->x398 = r.area;
      c->x39c = r.locator;
    }
  }
  s->x1378 &= ~0x8000u;
  // 800A53DC: once, each creature from a record (+0x208 0x400) activated: placed now, after a wait, or never.
  if (s->x1378 & 0x8000) return;
  s->x1378 |= 0x8000;
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature& c = *CreatureAt(i);
    if (!(c.f20c & 0x80000000u) || !(c.f208 & 0x400)) continue;
    c.f20c &= ~0x80000u;
    // World +0x1B4 +0x08 / +0x0C: gone at the level's last end (800AB8C8): never placed, dead (+0x28F 1).
    const LevelState* st = CurrentWorld() ? LevelStateOf(*CurrentWorld()) : nullptr;
    if (st && ((st->creatures >> (i & 0x3F)) & 1u)) {  // 8015AA00(0, 1, i)
      c.x40c = 3;
      c.dead = 1;
      if (trace()) std::fprintf(stderr, "[ai] mode start: creature %d kept gone (level state)\n", i);
      continue;
    }
    c.x40c = 0;
    c.x454 = 0;
    AiSpawn& r = s->spawns[c.x346];
    // 8007ECB8(aisys, rec, rec, the record, its script, "InActive", default): when the script has that state, mode 2
    // (the script places it: Activate).
    AIScriptSet(s, &c.script, c.script, &r, r.script.c_str(), "InActive", true, nullptr, nullptr);
    if (c.script.state && stricmp_(c.script.state->name, "InActive") == 0) r.mode = 2;
    if (r.mode != 0) continue;
    if (difficulty() < r.level) {
      c.x40c = 3;
    } else if (r.count < 2 || r.delay <= 0.0f || c.x394 == 0) {
      CreatureAISpawn(c, *s);  // 800A4E68
    } else {
      c.x40c = 1;
      c.x458 = r.delay * float(c.x394);
    }
  }
  if (trace()) {
    int placed = 0, waiting = 0, never = 0, script = 0;
    for (int i = 0; i < CreatureCount(); ++i) {
      const Creature& c = *CreatureAt(i);
      if (!(c.f20c & 0x80000000u) || c.x346 == 0xFF) continue;
      if (c.x40c == 2) ++placed;
      else if (c.x40c == 1) ++waiting;
      else if (c.x40c == 3) ++never;
      else if (s->spawns[c.x346].mode == 2) ++script;
    }
    std::fprintf(stderr, "[ai] mode start: %d placed, %d waiting, %d by script, %d not at this difficulty (%d)\n",
                 placed, waiting, script, never, difficulty());
  }
}

void AISysStoreState(const LevelWorld& w) {  // 800AB8C8
  LevelState* st = LevelStateOf(w);
  if (!st) return;
  st->creatures = 0;
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    if ((c.f20c & 0x80000000u) && (c.f208 & 0x400) && c.x40c == 3) st->creatures |= 1ull << (i & 0x3F);
  }
  if (trace()) std::fprintf(stderr, "[ai] level end: gone creatures %016llX\n", (unsigned long long)st->creatures);
}

void AISysPlayerScripts(AiSys& s) {  // 800B4DF0's players' part
  for (int i = 0; i < 8; ++i) {
    Creature* c = g_players[i];
    if (!c || !c->chr) continue;
    CreatureAIReset(*c);  // 800A3650
    // (Free play, DAT_804091F8: "Freeplay" from the level's list: not ported.)
    std::string name = c->chr->file ? c->chr->file : "";
    if (!AIScriptFind(&s, name.c_str(), false, true, false)) {
      const std::uint32_t f = c->chr->flags();
      name = (f & 0x10) ? "Droid" : (f & 8) ? "Jedi" : "NonJedi";
      if (!AIScriptFind(&s, name.c_str(), false, true, false) && AIScriptFind(&s, "party", false, true, false))
        name = "party";
    }
    AIScriptSet(&s, &c->script, c->script, nullptr, name.c_str(), nullptr, true, nullptr, nullptr);
    if (AIScriptGotoState(c->script, "InActive")) c->f20c &= ~0x80000u;
  }
}

void AISysSpawnUpdate(float dt) {  // 800D0964
  AiSys* s = AISys();
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature& c = *CreatureAt(i);
    if (!(c.f20c & 0x80000000u)) continue;
    if (c.f20c & 0x80000u) {  // (placed: the dead's step, in the same index loop)
      if (c.dead) CreatureDeadStep(c, dt);
      continue;
    }
    if (c.x346 == 0xFF || !s) {
      AIScriptTick(dt, s, &c.script, c.script);  // 8007F354
      continue;
    }
    AiSpawn& r = s->spawns[c.x346];
    Creature* lead = lead_player();
    const bool in_area = lead && 0 <= r.mode_area && area_has(s->areas[std::size_t(r.mode_area)], *lead);
    if (c.x40c == 1) {
      if (c.group && !(c.group->flags & 0x40000000u)) continue;
      const bool ready = r.mode == 1 ? in_area && r.level <= difficulty() : true;
      if (ready) {
        c.x458 -= dt;
        if (0.0f < c.x458) continue;
        if (!c.group) {
          c.x458 = 0.0f;
          CreatureAISpawn(c, *s);
          if (c.type == 0x2B) CrateDrop(3.0f, 0.0f, c);  // 800D07B0(DAT_801A5068, DAT_801A5058, c)
        } else {
          AiGroup* g = c.group;
          const int x39c = c.x39c, x404 = c.x404;
          for (int k = 0; k < g->count; ++k) {
            Creature* m = g->members[k];
            if (!m) continue;
            m->x458 = 0.0f;
            m->x39c = x39c;
            m->x404 = x404;
            CreatureAISpawn(*m, *s);
            if (!g->leader) g->leader = m;
          }
          g->flags &= ~0x30000000u;
        }
      } else if (1 < r.count && 0.0f < r.delay) {
        c.x458 = r.delay * float(c.x394);
      }
    } else if (c.x40c == 0) {
      if (r.mode == 1) {
        if (r.mode_area < 0) {
          r.mode = 0;
        } else if (in_area) {
          if (difficulty() < r.level) c.x40c = 3;
          else if (1 < r.count && 0.0f < r.delay && c.x394 != 0) {
            c.x40c = 1;
            c.x458 = r.delay * float(c.x394);
          } else {
            CreatureAISpawn(c, *s);
          }
        }
      } else if (r.mode == 0) {
        if (difficulty() < r.level) c.x40c = 3;
        else CreatureAISpawn(c, *s);
      } else if (r.mode == 2 && r.level <= difficulty()) {
        AIScriptTick(dt, s, &c.script, c.script);  // 8007F354 (its InActive state waits for Activate)
      }
    }
  }
}

void AISysUpdate(float dt) {  // 80129CCC
  (void)dt;
  AiSys* s = AISys();
  if (!s) return;
  // Each path's masks: +0x18 cleared, +0x38 = +0x58 (the nodes reached last frame), +0x58 cleared; then every
  // link's two nodes with a special (800130F4) through 8008A914 (once a frame each: +0x18).
  for (AiPath& p : s->paths) {
    std::memset(p.x18, 0, sizeof p.x18);
    std::memcpy(p.x38, p.x58, sizeof p.x38);
    std::memset(p.x58, 0, sizeof p.x58);
  }
  for (AiPath& p : s->paths)
    for (const AiLink& l : p.links) {
      if (NuSpecialExists(&p.nodes[l.a].sp)) AINodeSpecial(p, l.a);
      if (NuSpecialExists(&p.nodes[l.b].sp)) AINodeSpecial(p, l.b);
    }
  // 80129F6C on one area a frame (the byte at +0x1378).
  const unsigned k = s->x1378 & 0xFF;
  if (int(k) < int(s->areas.size())) {
    AiArea& a = s->areas[k];
    a.mask[0] = a.mask[1] = 0;
    a.x2a &= 0xF8;
    for (int i = 0; i < CreatureCount(); ++i) {
      const Creature& c = *CreatureAt(i);
      if ((c.f20c & 0x80080000u) != 0x80080000u) continue;  // (and the AI record: every creature has one)
      if (c.dead && c.x103c <= 0.0f) continue;              // DAT_801ACEC8
      float l[3] = {c.pos[0] - a.centre[0], c.pos[1] - a.centre[1], c.pos[2] - a.centre[2]};  // 8000EDF8
      const std::uint32_t ang = std::uint32_t(-int(a.angle));
      const float sn = NuSin(ang), cs = NuCos(ang);  // 8000C8BC
      const float x = l[0];
      l[0] = x * cs + l[2] * sn;
      l[2] = l[2] * cs - x * sn;
      if (l[0] < -a.half[0] || l[1] < -0.1f || l[2] < -a.half[2] || a.half[0] < l[0] || a.half[1] < l[1] ||
          a.half[2] < l[2])  // DAT_801ACECC
        continue;
      if (c.index < 32) a.mask[1] |= 1u << c.index;
      else a.mask[0] |= 1u << (c.index - 32);
      if (c.f20c & 0x1000000u) a.x2a |= 1;
      if (c.f208 & 1) a.x2a |= 4;
      else if (!(c.f208 & 4)) a.x2a |= 2;
    }
    s->x1378 = (s->x1378 & ~0xFFu) | ((k + 1) & 0xFF);
    if (int(s->areas.size()) <= int(k + 1)) s->x1378 &= ~0xFFu;
  }
  // The level scripts (8007F354 for world +0x2F0 + i x 0x50, no creature).
  for (int i = 0; i < s->level_ctx_count; ++i) AIScriptTick(dt, s, nullptr, s->level_ctx[i]);
}

namespace {
std::unique_ptr<AiSys> g_aisys_slots[2];
const LevelWorld* g_aisys_slot_world[2] = {};
}  // namespace

void AISysWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_aisys_slots[from] = std::move(g_aisys), g_aisys_slot_world[from] = g_aisys_world;
  g_aisys = std::move(g_aisys_slots[to & 1]), g_aisys_world = g_aisys_slot_world[to & 1];
  g_aisys_slot_world[to & 1] = nullptr;
}
void AISysCnxCreate(const LevelWorld& w, int count) {  // 8012CA84 (800CAEC0, after AISysLoad)
  if (g_aisys && g_aisys_world == &w) g_aisys->cnx = PathCnxPoolCreate(count);
}
void AISysObjCtrlCreate(const LevelWorld& w, int count) {  // 80108AAC (800CAEC0)
  if (g_aisys && g_aisys_world == &w) g_aisys->objctrl = ObjCtrlPoolCreate(w.scene.get(), count);
}
void AISysWorldReset() { g_aisys.reset(), g_aisys_world = nullptr; }

namespace {
AiAntinode g_antinodes[16];  // DAT_801BC3F8
}  // namespace

AiAntinode* AIAntinodeAdd(float r, const float pos[3]) {  // 8008EFD0
  for (AiAntinode& a : g_antinodes) {
    if (a.used) continue;
    a = AiAntinode{};
    a.used = 1;
    a.flags |= 1;
    for (int k = 0; k < 3; ++k) a.pos[k] = pos[k];
    a.r = r;
    a.yhi = a.pos[1] + 0.2f;  // DAT_80408CDC
    a.ylo = a.pos[1] - 0.2f;
    return &a;
  }
  return nullptr;
}

void AIAntinodeRemove(AiAntinode* a) {  // 8008F090
  if (a && (a->flags & 1)) *a = AiAntinode{};
}

void AIAntinodesWorldStart() {  // (800CB8F0: 0x40 bytes of record 0)
  AiAntinode& a = g_antinodes[0];
  const std::uint8_t keep[0xC] = {a.x1c[0x24], a.x1c[0x25], a.x1c[0x26], a.x1c[0x27], a.x1c[0x28], a.x1c[0x29],
                                  a.x1c[0x2A], a.x1c[0x2B], a.used, a.flags, a.cb, a.x4b};
  a = AiAntinode{};
  for (int i = 0; i < 4; ++i) a.x1c[0x24 + i] = keep[i], a.x1c[0x28 + i] = keep[4 + i];
  a.used = keep[8], a.flags = keep[9], a.cb = keep[10], a.x4b = keep[11];
}

// 800875F8's first loop (the level's records, then the 16 made ones; a made one never has +0x4B): each that follows
// a special: not drawn -> the level's equivalent (DAT_80408D4C = 8012A3F4); drawn -> its offset (+0x2C) through the
// special's matrix (800133FC, 8000ED80), +0x10 / +0x18 = y + +0x14 / +0x1C; a shaped one (+0x4A) turns with it:
// +0x38 = the angle of (0, 0, 1) through the matrix (8000C700, 8000ABDC) + +0x3C (8000B00C).
void AIAntinodesFollow(AiSys& s) {
  for (AiRec4C& c : s.recs) {
    if (!c.x4b) continue;
    if (!NuSpecialVisible(c.sp)) AISpecialEquivalent(c.sp);
    if (!NuSpecialVisible(c.sp)) continue;
    float m[4][4];
    NuSpecialMatrix(c.sp, m);
    const float* v = &c.f[0xB];
    for (int k = 0; k < 3; ++k) c.f[k] = v[0] * m[0][k] + v[1] * m[1][k] + v[2] * m[2][k] + m[3][k];
    c.f[4] = c.f[1] + c.f[5];
    c.f[6] = c.f[1] + c.f[7];
    if (c.x4a) {
      const std::int32_t a = std::int32_t(NuAtan2D(m[2][0], m[2][2]));
      c.x38 = std::int16_t(a + c.x3c);
    }
  }
}

namespace {
// An antinode as 80088AAC's callbacks read it (a level record or a made one): position +0, radius +0xC, y range
// +0x10 / +0x18, angle +0x38, half sizes +0x40 / +0x44, flags +0x49, callback +0x4A.
struct Shape {
  const float* p;
  float r, ylo, yhi;
  std::int32_t ang;
  float hx, hz;
  std::uint8_t x49, cb;
};

std::int32_t ang_add16(std::int32_t a, std::int32_t b) { return std::int16_t(a + b); }  // 8000B00C
std::int32_t ang_sub16(std::int32_t a, std::int32_t b) { return std::int16_t(a - b); }  // 8000B024
void turn_y(float o[3], const float v[3], std::uint32_t a) {                            // 8000C8BC
  const float sn = NuSin(a), cs = NuCos(a), x = v[0];
  o[0] = x * cs + v[2] * sn;
  o[1] = v[1];
  o[2] = v[2] * cs - x * sn;
}
void normalise(float o[3], const float v[3]) {  // 8000CB74 (8018EF44 = 0, 8018EF48 = 1)
  const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  const float k = 0.0f < l ? 1.0f / l : 0.0f;
  for (int i = 0; i < 3; ++i) o[i] = v[i] * k;
}

// The side the creature goes round on (all three callbacks): d = (anchor's angle) - (creature's angle) about the
// shape. Timer +0x3E0 out (<= 0): the side = d > 0 (+0x440 bit 0x8000). Running: on a link it has left (+0x3B8
// 0xC000 = 0x4000) or pushing at a wall over 1 s (+0x1E8), with under 1 s left, the side flips and the timer is
// 2 (DAT_80408D54 + DAT_80408D58); d then goes the side's way round. A shape without +0x49 bit 2 keeps the timer
// at 1 at least.
std::int32_t pick_side(Creature& c, const Shape& s, std::int32_t d) {
  if (c.x3e0 <= 0.0f) {
    c.x440 = d < 1 ? (c.x440 & ~0x8000u) : (c.x440 | 0x8000u);
  } else {
    if (((c.x3b8 & 0xC000u) == 0x4000u || 1.0f < c.x1e8) && c.x3e0 < 1.0f) {
      c.x440 = ((c.x440 & 0x8000u) ? 0u : 0x8000u) | (c.x440 & ~0x8000u);
      c.x3e0 = 2.0f;
    }
    if (!(c.x440 & 0x8000u)) {
      if (0 < d) d -= 0x10000;
    } else if (d < 0) {
      d += 0x10000;
    }
  }
  if (!(s.x49 & 2u) && c.x3e0 < 1.0f) c.x3e0 = 1.0f;
  return d;
}

// 80087F98 (callback 0, a circle): inside lim (step + radius) the walk point goes onto the circle of radius lim,
// turned from the creature's angle toward the anchor's by at most 0.1 / lim radians (DAT_80408CFC x 10430.378);
// y = the anchor's.
void cb_circle(float lim, Creature& c, const Shape& s, const float d[3]) {
  if (!(d[0] * d[0] + d[2] * d[2] < lim * lim)) return;
  const std::int32_t a = std::int32_t(NuAtan2D(c.pos[0] - s.p[0], c.pos[2] - s.p[2]));
  const std::int32_t b = std::int32_t(NuAtan2D(c.x320[0] - s.p[0], c.x320[2] - s.p[2]));
  std::int32_t t = pick_side(c, s, ang_sub16(b, a));
  std::int32_t m = std::int32_t((0.1f / lim) * 10430.378f);
  if (m < t || (m = -m, t < m)) t = m;
  const float v[3] = {0.0f, 0.0f, lim};
  float o[3];
  turn_y(o, v, std::uint32_t(ang_add16(a, t)));
  c.x330[0] = o[0] + s.p[0];
  c.x330[1] = c.x320[1];
  c.x330[2] = o[2] + s.p[2];
}

// A point's angle on the ellipse (half sizes hx / hz, in the shape's frame) and that ellipse point pushed out by the
// step: 800881D4's three blocks.
std::int32_t ellipse_angle(const Shape& s, float x, float z, float ratio) {
  float v[3] = {x - s.p[0], 0.0f, z - s.p[2]}, l[3];
  turn_y(l, v, std::uint32_t(-s.ang));
  return std::int32_t(NuAtan2D(l[0] * ratio, l[2]));
}
void ellipse_out(float o[3], const Shape& s, std::int32_t a, float step) {
  o[0] = NuSin(std::uint32_t(a)) * s.hx, o[1] = 0.0f, o[2] = NuCos(std::uint32_t(a)) * s.hz;
  float n[3];
  normalise(n, o);
  for (int k = 0; k < 3; ++k) o[k] += n[k] * step;
}

// 800881D4 (callback 1, an ellipse turned by +0x38): when the walk point is inside the ellipse grown by the step,
// it goes to the grown ellipse's point at the creature's angle plus the tangent (cos x hx, -sin x hz) the side's
// way, scaled down below 0x71C (|d| / 1820); then back to the world.
void cb_ellipse(float lim, Creature& c, const Shape& s, float d[3]) {
  const float f1 = d[0] * d[0] + d[2] * d[2];
  if (lim * lim <= f1) return;
  const float ratio = s.hz / s.hx;
  const float step = c.x33c;
  const std::int32_t aw = ellipse_angle(s, c.x330[0], c.x330[2], ratio);
  float e[3];
  ellipse_out(e, s, aw, step);
  if (!(f1 < e[0] * e[0] + e[2] * e[2])) return;
  const std::int32_t ac = ellipse_angle(s, c.pos[0], c.pos[2], ratio);
  float p[3];
  ellipse_out(p, s, ac, step);
  const std::int32_t aa = ellipse_angle(s, c.x320[0], c.x320[2], ratio);
  std::int32_t t = pick_side(c, s, ang_sub16(aa, ac));
  float tx = NuCos(std::uint32_t(ac)) * s.hx;
  float tz = -NuSin(std::uint32_t(ac)) * s.hz;
  if (t < 0) tx = -tx, tz = -tz;
  const std::int32_t at = t < 0 ? -t : t;
  if (at < 0x71C) {
    const float k = float(at) / 1820.0f;  // DAT_8019C800
    tz *= k, tx *= k;
  }
  const float w[3] = {p[0] + tx, 0.0f, p[2] + tz};
  turn_y(c.x330, w, std::uint32_t(s.ang));
  for (int k = 0; k < 3; ++k) c.x330[k] += s.p[k];
}

// 800885CC (callback 2, a box turned by +0x38): the walk point within lim in x / z, the y ranges overlapping, and in
// the shape's frame inside the box grown by the step -> the grown box's side facing the creature (by its angle
// against the corner angle atan(hx, hz)): across it at sin / cos of the creature's angle, plus 1 along the side the
// side's way (scaled below 0x71C); back to the world.
void cb_box(float lim, Creature& c, const Shape& s, float d[3]) {
  d[0] = c.x330[0] - s.p[0];
  if (lim < d[0] || d[0] < -lim) return;
  d[2] = c.x330[2] - s.p[2];
  if (lim < d[2] || d[2] < -lim) return;
  if (s.yhi < c.box_min[1] || c.box_max[1] < s.ylo) return;
  float l[3];
  turn_y(l, d, std::uint32_t(-s.ang));
  const float step = c.x33c;
  if (s.hx + step <= std::fabs(l[0]) || s.hz + step <= std::fabs(l[2])) return;
  float v[3] = {c.pos[0] - s.p[0], 0.0f, c.pos[2] - s.p[2]};
  turn_y(l, v, std::uint32_t(-s.ang));
  const std::int32_t ac = std::int32_t(NuAtan2D(l[0], l[2]));
  float u[3] = {c.x320[0] - s.p[0], 0.0f, c.x320[2] - s.p[2]};
  turn_y(l, u, std::uint32_t(-s.ang));
  const std::int32_t aa = std::int32_t(NuAtan2D(l[0], l[2]));
  std::int32_t t = pick_side(c, s, ang_sub16(aa, ac));
  const std::int32_t corner = std::int32_t(NuAtan2D(s.hx, s.hz));
  const std::int32_t a = ang_add16(ac, 0);
  const float gx = s.hx + step, gz = s.hz + step;
  float ox, oz, w[3];
  if (0x8000 - corner < a || (!(corner < a) && !(-corner < a) && a <= corner - 0x8000)) {
    ox = -1.0f, oz = 0.0f;  // behind
    w[0] = gx * NuSin(std::uint32_t(a)), w[2] = -gz;
  } else if (corner < a) {
    oz = -1.0f, ox = 0.0f;  // right (+x)
    w[0] = gx, w[2] = gz * NuCos(std::uint32_t(a));
  } else if (-corner < a) {
    ox = 1.0f, oz = 0.0f;  // in front (+z)
    w[0] = gx * NuSin(std::uint32_t(a)), w[2] = gz;
  } else {
    oz = 1.0f, ox = 0.0f;  // left
    w[0] = -gx, w[2] = gz * NuCos(std::uint32_t(a));
  }
  if (t < 0) ox = -ox, oz = -oz;
  const std::int32_t at = t < 0 ? -t : t;
  if (at < 0x71C) {
    const float k = float(at) / 1820.0f;  // DAT_8019C818
    oz *= k, ox *= k;
  }
  w[0] += ox, w[1] = 0.0f, w[2] += oz;
  turn_y(c.x330, w, std::uint32_t(s.ang));
  for (int k = 0; k < 3; ++k) c.x330[k] += s.p[k];
}
}  // namespace

// 80088AAC: the shapes = the level's records with +0x48 (all), then the made ones in use, 0x90 at most. Each listed
// creature (not pad-controlled or ignoring antinodes: +0x20C 0x1004000) against each shape in turn: lim = step
// (+0x33C) + radius; its walk point (+0x330) within lim in x / z of the shape, its box's y range (+0x18C..+0x198)
// overlapping the shape's -> the shape's callback (PTR_FUN_801BC8B8[+0x4A]) with (walk - shape). Then the made ones
// with flag 4 are freed.
void AIAntinodePass(AiSys* s, const std::vector<Creature*>& list) {
  if (s) {
    std::vector<Shape> shapes;
    for (const AiRec4C& c : s->recs) {
      if (0x8F < shapes.size()) break;
      if (c.x48)
        shapes.push_back({c.f, c.f[3], c.f[4], c.f[6], c.x38, c.f[0x10], c.f[0x11], c.x49, c.x4a});
    }
    for (const AiAntinode& a : g_antinodes) {
      if (0x8F < shapes.size()) break;
      if (!a.used) continue;
      std::int32_t ang;
      float hx, hz;
      std::memcpy(&ang, a.x1c + 0x1C, 4);  // +0x38
      std::memcpy(&hx, a.x1c + 0x24, 4);   // +0x40
      std::memcpy(&hz, a.x1c + 0x28, 4);   // +0x44
      shapes.push_back({a.pos, a.r, a.ylo, a.yhi, ang, hx, hz, a.flags, a.cb});
    }
    if (!shapes.empty())
      for (Creature* c : list) {
        if (c->f20c & 0x1004000u) continue;
        for (const Shape& sh : shapes) {
          const float lim = c->x33c + sh.r;
          float d[3] = {c->x330[0] - sh.p[0], 0.0f, 0.0f};
          if (lim < d[0] || d[0] < -lim) continue;
          d[2] = c->x330[2] - sh.p[2];
          if (lim < d[2] || d[2] < -lim) continue;
          if (sh.yhi < c->box_min[1] || c->box_max[1] < sh.ylo) continue;
          switch (sh.cb) {
            case 0: cb_circle(lim, *c, sh, d); break;
            case 1: cb_ellipse(lim, *c, sh, d); break;
            case 2: cb_box(lim, *c, sh, d); break;
            default: stub_hit(0x801BC8B8, "AI: antinode callback past 2"); break;
          }
        }
      }
  }
  for (AiAntinode& a : g_antinodes)
    if (a.used && (a.flags & 4u)) a = AiAntinode{};
}

AiGroup* AIGroupNew(AiSys& s, float dx, float dz, float speed, int cols) { return group_new(s, dx, dz, speed, cols); }
void AIGroupAdd(AiGroup* g, Creature& c) { group_add(g, c); }

// 8008F1F0 (part 457): the slot's 0x134 bytes zeroed (80155D54), so it is free again (+0x50 bit 31 clear). Every
// field is 0, the rows' path / link / next included (not the -1 of a new row).
void AIGroupFree(AiGroup* g) {
  if (!g) return;
  *g = AiGroup{};
  for (AiGroup::Row& r : g->row) r.path = r.link = r.next = 0;
}

}  // namespace lsw
