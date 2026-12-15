// nu2api gamelib/gcutscn.c (port): see gcutscn.hpp.
#include "nu2/gcutscn.hpp"

#include "lsw/port.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/numath.hpp"
#include "game/debris.hpp"  // (800633A4: gcutscn.c is the game library's)

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace lsw {

std::uint32_t NuGCut::word(int i) const { return std::size_t(i) * 4 + 4 <= size ? be32(data + i * 4) : 0u; }

namespace {

constexpr std::uint32_t kAni4 = 0x414E4934;  // "ANI4"

// The original adds (file address - base) to every pointer; the port stores (pointer - base), the file offset, so
// that NuGCut::at() resolves it. Pointers that land outside the file are counted and cleared (not in the original).
struct Reloc {
  NuGCut& c;
  bool ok(std::uint32_t off, std::uint32_t len) const { return off <= c.size && len <= c.size - off; }
  std::uint32_t get(std::uint32_t off) const { return ok(off, 4) ? be32(c.data + off) : 0u; }
  void put(std::uint32_t off, std::uint32_t v) {
    if (!ok(off, 4)) return;
    c.data[off] = std::uint8_t(v >> 24);
    c.data[off + 1] = std::uint8_t(v >> 16);
    c.data[off + 2] = std::uint8_t(v >> 8);
    c.data[off + 3] = std::uint8_t(v);
  }
  // The field at off holds a pointer: made file-relative (0 stays 0). Returns the new value.
  std::uint32_t rel(std::uint32_t off, std::uint32_t base) {
    if (!ok(off, 4)) {
      ++c.bad_pointers;
      return 0;
    }
    const std::uint32_t v = get(off);
    std::uint32_t r = v ? v - base : 0u;
    if (r && !ok(r, 4)) {
      ++c.bad_pointers;
      r = 0;
    }
    put(off, r);
    return r;
  }
  // A name field (strings + v - 1).
  void name(std::uint32_t off, std::uint32_t strings) { put(off, strings + get(off) - 1); }
  // 80040928: a {?, ->, ->} record's pointer and its two pointers.
  std::uint32_t pair(std::uint32_t off, std::uint32_t base) {
    const std::uint32_t r = rel(off, base);
    if (r) {
      rel(r + 4, base);
      rel(r + 8, base);
    }
    return r;
  }
  // 8001678C: an animation (its pointer at off, relocated by the animation base).
  void anim(std::uint32_t off, std::uint32_t base) {
    const std::uint32_t a = rel(off, base);
    if (!a) return;
    ++c.animations;
    if (get(a) == kAni4) {
      // 8002163C(a, a): the six pointers +0x28, +0x24, +0x30, +0x2C, +0x34, +0x38, when not 0, made absolute by the
      // animation's OWN address (8001678C passes it as the base), here its file offset. (Its "ANI3" branch, by its own
      // +4 base, isn't reached: 8001678C sends only ANI4 here.)
      for (const std::uint32_t o : {0x28u, 0x24u, 0x30u, 0x2Cu, 0x34u, 0x38u}) {
        if (!ok(a + o, 4) || !get(a + o)) continue;
        const std::uint32_t r = a + get(a + o);
        if (!ok(r, 4)) {
          ++c.bad_pointers;
          put(a + o, 0);
          continue;
        }
        put(a + o, r);
      }
      static const bool trace = std::getenv("LSW_TRACE_ANI4") != nullptr;  // (not in the original)
      if (trace)
        std::fprintf(stderr, "[ani4] at 0x%X: joints %u; +0x24 0x%X +0x28 0x%X +0x2C 0x%X +0x30 0x%X +0x34 0x%X +0x38 0x%X%c", a,
                     unsigned(be16(c.data + a + 4)), get(a + 0x24), get(a + 0x28), get(a + 0x2C), get(a + 0x30),
                     get(a + 0x34), get(a + 0x38), 10);
      return;
    }
    const std::uint32_t curves = rel(a + 0x0C, base);
    const std::uint32_t used = rel(a + 0x10, base);
    rel(a + 0x14, base);
    if (!ok(a + 4, 4)) return;
    const int n = int(std::int16_t(be16(c.data + a + 4))) * int(std::int16_t(be16(c.data + a + 6)));
    for (int i = 0; i < n; ++i) {
      if (!ok(used + std::uint32_t(i), 1) || !c.data[used + std::uint32_t(i)]) continue;
      const std::uint32_t p = rel(curves + std::uint32_t(i) * 4, base);
      if (!p) continue;
      rel(p, base);
      rel(p + 4, base);
      rel(p + 8, base);
    }
  }
};

// 8003F5B8: the camera system.
void fix_camera(Reloc& r, std::uint32_t base, std::uint32_t abase, bool anims) {
  const std::uint32_t s = r.rel(0x10, base);
  if (!s) return;
  r.rel(s + 4, base);
  if (anims) {
    if (r.get(s + 8)) r.anim(s + 8, abase);
    r.pair(s + 0x0C, abase);
  }
}

// 8003F7F0: the locator system.
void fix_locators(Reloc& r, std::uint32_t base, std::uint32_t abase, bool anims, std::uint32_t strings) {
  const std::uint32_t s = r.rel(0x1C, base);
  if (!s || !r.ok(s, 10)) return;
  const std::uint32_t e = r.rel(s, base);
  const int n = r.c.data[s + 8];
  if (e && anims)
    for (int i = 0; i < n; ++i) {
      const std::uint32_t f = e + std::uint32_t(i) * 100 + 0x50;
      if (r.get(f)) r.anim(f, abase);
    }
  const std::uint32_t names = r.rel(s + 4, base);
  if (names)
    for (int i = 0; i < r.c.data[s + 9]; ++i) r.name(names + std::uint32_t(i) * 0x0C, strings);
}

// 8003FB30: the rigid system.
void fix_rigid(Reloc& r, std::uint32_t base, std::uint32_t abase, bool anims, std::uint32_t strings) {
  const std::uint32_t s = r.rel(0x14, base);
  if (!s || !r.ok(s, 6)) return;
  const std::uint32_t e = r.rel(s, base);
  if (!e) return;
  const int n = be16(r.c.data + s + 4);
  for (int i = 0; i < n; ++i) {
    const std::uint32_t E = e + std::uint32_t(i) * 0x5C;
    if (r.get(E + 0x40)) r.name(E + 0x40, strings);
    if (anims) {
      if (r.get(E + 0x4C)) r.anim(E + 0x4C, abase);
      r.pair(E + 0x50, abase);
    }
  }
}

// 80040078: the character system.
void fix_chars(Reloc& r, std::uint32_t base, std::uint32_t abase, bool anims, std::uint32_t strings) {
  const std::uint32_t s = r.rel(0x18, base);
  if (!s || !r.ok(s, 6)) return;
  const std::uint32_t e = r.rel(s, base);
  if (!e) return;
  const int n = be16(r.c.data + s + 4);
  for (int i = 0; i < n; ++i) {
    const std::uint32_t E = e + std::uint32_t(i) * 100;
    if (r.get(E + 0x40)) r.name(E + 0x40, strings);
    if (anims)
      for (std::uint32_t k = 0x44; k <= 0x4C; k += 4)
        if (r.get(E + k)) r.anim(E + k, abase);
  }
}

// 800404B4: the trigger system (always with the file's base).
void fix_triggers(Reloc& r, std::uint32_t base) {
  const std::uint32_t s = r.rel(0x24, base);
  if (!s || !r.ok(s, 8)) return;
  const std::uint32_t e = r.rel(s + 4, base);
  if (!e) return;
  const int n = int(r.get(s));
  for (int i = 0; i < n; ++i) {
    const std::uint32_t E = e + std::uint32_t(i) * 0x0C;
    r.rel(E + 4, base);
    r.pair(E + 8, base);
  }
}

std::uint32_t section(const NuGCut& c, int w) { return c.word(w); }

}  // namespace

std::unique_ptr<NuGCut> NuGCutLoad(const char* path) {  // 8003A244 (param_4 = 0)
  const int size = NuFileSize(path);
  if (size <= 0) return nullptr;
  auto c = std::make_unique<NuGCut>();
  c->storage.reset(new std::uint8_t[std::size_t(size) + 0x10]);
  c->data = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(c->storage.get()) + 0xF) &
                                            ~std::uintptr_t(0xF));
  if (NuFileLoadBuffer(path, c->data, size) <= 0) return nullptr;
  c->size = std::size_t(size);
  c->path = path;
  Reloc r{*c};
  const int version = int(c->word(0));
  if (version != 10 && 2 < version)  // (80009948 at line 0x428)
    std::fprintf(stderr, "[gcutscn] Out of date version of cutscene <%s>, you have version <%d>\n", path, version);
  // [1] (and [10] from version 2) become (file - base) in the original; the port keeps the bases.
  const std::uint32_t base = c->word(1);
  const std::uint32_t abase = 1 < version ? c->word(10) : base;
  // The animations are relocated unless [14] has 0x10000000 (version >= 2).
  const bool anims = version < 2 || !(c->word(14) & 0x10000000u);
  const std::uint32_t strings = r.rel(0x0C, base);  // [3]
  if (c->word(4)) fix_camera(r, base, abase, anims);
  if (c->word(7)) fix_locators(r, base, abase, anims, strings);
  if (c->word(5)) fix_rigid(r, base, abase, anims, strings);
  if (c->word(6)) fix_chars(r, base, abase, anims, strings);
  if (c->word(9)) fix_triggers(r, base);
  r.rel(0x20, base);  // [8]
  // Streamed cuts ([14] < 0, version >= 2, animations relocated): two buffers of [15] + 0x400 after the file (or
  // after the camera / first rigid / first character animation, or at [19]), and the name at [11]. None on the
  // disc (every [14] is 0).
  if (anims && 1 < version && std::int32_t(c->word(14)) < 0) stub_hit(0x8003A244, "a streamed cut scene");
  (void)section;
  return c;
}

int NuGCutRigidCount(const NuGCut& c) {
  const std::uint32_t s = c.word(5);
  return s ? be16(c.data + s + 4) : 0;
}
int NuGCutCharCount(const NuGCut& c) {
  const std::uint32_t s = c.word(6);
  return s ? be16(c.data + s + 4) : 0;
}
int NuGCutLocatorCount(const NuGCut& c) {
  const std::uint32_t s = c.word(7);
  return s ? c.data[s + 8] : 0;
}
int NuGCutTriggerCount(const NuGCut& c) {
  const std::uint32_t s = c.word(9);
  return s ? int(be32(c.data + s)) : 0;
}

const char* NuGCutName(const NuGCut& c, std::uint32_t v) {
  if (!v || c.size <= v) return nullptr;
  return reinterpret_cast<const char*>(c.data + v);
}
const char* NuGCutRigidName(const NuGCut& c, int i) {
  const std::uint32_t s = c.word(5);
  if (!s || NuGCutRigidCount(c) <= i) return nullptr;
  return NuGCutName(c, be32(c.data + be32(c.data + s) + std::uint32_t(i) * 0x5C + 0x40));
}
const char* NuGCutCharName(const NuGCut& c, int i) {
  const std::uint32_t s = c.word(6);
  if (!s || NuGCutCharCount(c) <= i) return nullptr;
  return NuGCutName(c, be32(c.data + be32(c.data + s) + std::uint32_t(i) * 100 + 0x40));
}
const char* NuGCutLocatorName(const NuGCut& c, int i) {
  const std::uint32_t s = c.word(7);
  if (!s || c.data[s + 9] <= i) return nullptr;
  const std::uint32_t names = be32(c.data + s + 4);
  return names ? NuGCutName(c, be32(c.data + names + std::uint32_t(i) * 0x0C)) : nullptr;
}

namespace {
NuGCutCallbacks g_cb;  // DAT_804081B8.. (8011E864)

int sys_count(const NuGCut& c, int w) {  // {-> entries, u16 count}
  const std::uint8_t* sys = c.at(c.word(w));
  return sys ? int(be16(sys + 4)) : 0;
}

// The special a rigid entry names, looked up in a scene (80012D00 with the warning); found: flag 4 and the
// special (+0x44 / +0x48), else NuGCutRigidSysFixUp's message.
void rigid_find(NuGCut& c, int i, NuGScn* scene) {
  std::uint8_t* e = const_cast<std::uint8_t*>(NuGCutRigidEntry(c, i));
  NuSpecial sp;
  if (!NuSpecialFind(scene, &sp, NuGCutRigidName(c, i), 1)) {
    std::fprintf(stderr, "NuGCutRigidSysFixUp: cannot fixup %s\n", NuGCutRigidName(c, i) ? NuGCutRigidName(c, i) : "");
    return;
  }
  e[0x58] |= 4;
  c.rigid_sp[std::size_t(i)] = sp;
}
}  // namespace

void NuGCutSetCallbacks(const NuGCutCallbacks& cb) { g_cb = cb; }

namespace {
const NuGCutLocatorType* g_loc_types = nullptr;  // DAT_804081EC

// 8003D378 NuGCutLocatorSysFixUp(cut, particle slot): each locator name record (0x0C: +0 name, +4 kind flags,
// +6 s16 id) gets its id: kind 1 a debris effect (800633A4(name, slot)), else kind 2 the index of the game's locator
// type with that name (stricmp, DAT_804081EC; -1), else kind 4 the game's finder DAT_804081E0 (found: the cut's
// +0x38 |= 0x20000000), never set in this game: the file's id stays. An id of -1 after any of these (or with no kind):
// "cannot fixup" (NuDebugMsg, line 0xDAF).
void locator_fixup(NuGCut& c, int slot) {
  const std::uint32_t s = c.word(7);
  if (!s) return;
  const std::uint32_t names = be32(c.data + s + 4);
  static const bool trace = std::getenv("LSW_TRACE_CUT_LOCATORS") != nullptr;  // (not in the original)
  for (int i = 0; i < c.data[s + 9]; ++i) {
    std::uint8_t* rec = c.data + names + std::uint32_t(i) * 0x0C;
    const char* name = NuGCutName(c, be32(rec));
    const std::uint8_t kind = rec[4];
    if (kind & 1) {
      const int id = DebrisFind(name ? name : "", std::int8_t(slot));  // (the slot passed as a char)
      rec[6] = std::uint8_t(id >> 8), rec[7] = std::uint8_t(id);
    } else if (kind & 2) {
      int id = -1;
      if (g_loc_types)
        for (int k = 0; g_loc_types[k].name; ++k)
          if (name && _stricmp(name, g_loc_types[k].name) == 0) {
            id = k;
            break;
          }
      rec[6] = std::uint8_t(id >> 8), rec[7] = std::uint8_t(id);
    }
    // (kind 4: DAT_804081E0 is null in this game: the id is left as it is.)
    const int id = std::int16_t(be16(rec + 6));
    if (trace)
      std::fprintf(stderr, "[cut locators] %s %d: %s kind %d -> id %d\n", c.path.c_str(), i, name ? name : "?", kind, id);
    if (id == -1)
      std::fprintf(stderr, "NuGCutLocatorSysFixUp: cannot fixup locator <%s> in cutscene\n", name ? name : "");
  }
}
}  // namespace

void NuGCutSetLocatorTypes(const NuGCutLocatorType* table) { g_loc_types = table; }  // 8003F018

const std::uint8_t* NuGCutRigidEntry(const NuGCut& c, int i) {
  const std::uint8_t* sys = c.at(c.word(5));
  return sys ? c.at(be32(sys)) + std::size_t(i) * 0x5C : nullptr;
}
const std::uint8_t* NuGCutCharEntry(const NuGCut& c, int i) {
  const std::uint8_t* sys = c.at(c.word(6));
  return sys ? c.at(be32(sys)) + std::size_t(i) * 0x64 : nullptr;
}
std::uint8_t* NuGCutCharEntry(NuGCut& c, int i) {
  return const_cast<std::uint8_t*>(NuGCutCharEntry(static_cast<const NuGCut&>(c), i));
}

void NuGCutFixUp(NuGCut& c, NuGScn* scene, int triggers, int ptl_slot) {  // 8003F1D4
  if (1 < c.version()) c.scene = scene;  // [0x11] = scene, [0x12] = triggers
  if (const int n = sys_count(c, 5); c.word(5) && scene) {  // 8003FC1C
    c.rigid_sp.assign(std::size_t(n), NuSpecial{});
    for (int i = 0; i < n; ++i) {
      rigid_find(c, i, scene);
      // The attached locators: none (+0x59 = 0) or +0x54 > 0xFE -> +0x5A = 0xFF; else +0x5A = +0x57 and +0x54 the
      // locator entry (locators [7] + +0x54 x 100; a file offset here).
      std::uint8_t* e = const_cast<std::uint8_t*>(NuGCutRigidEntry(c, i));
      const std::uint32_t l = be32(e + 0x54);
      if (e[0x59] == 0 || 0xFE < std::int32_t(l)) {
        e[0x5A] = 0xFF;
      } else {
        e[0x5A] = e[0x57];
        const std::uint8_t* ls = c.at(c.word(7));
        const std::uint32_t v = (ls ? be32(ls) : 0u) + l * 100u;
        e[0x54] = std::uint8_t(v >> 24), e[0x55] = std::uint8_t(v >> 16), e[0x56] = std::uint8_t(v >> 8),
        e[0x57] = std::uint8_t(v);
      }
    }
  }
  if (c.word(6)) {  // 80040184 -> DAT_804081C4
    c.char_ref.assign(std::size_t(sys_count(c, 6)), nullptr);
    if (g_cb.find_chars) g_cb.find_chars(c);
  }
  if (c.word(7)) locator_fixup(c, ptl_slot);  // 8003D378(cut, particle slot)
  if (c.word(9) && triggers) stub_hit(0x80040568, "cut trigger system fix-up (NuGCutTriggerSysFixUp)");
}

void NuGCutFixUpThings(NuGCut& c, NuGScn* things) {  // 8003F27C -> 8003FD38
  if (!c.word(5) || !things) return;
  const int n = sys_count(c, 5);
  if (c.rigid_sp.size() != std::size_t(n)) c.rigid_sp.assign(std::size_t(n), NuSpecial{});
  for (int i = 0; i < n; ++i)
    if (!(NuGCutRigidEntry(c, i)[0x58] & 4)) rigid_find(c, i, things);
}

namespace {

NuGCutInstance* g_head = nullptr;  // DAT_8040A42C
int g_stamp = 0;                   // DAT_80408190 (1..255)
float g_cam_mtx[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // DAT_8034701C
bool g_cam_new = false;            // DAT_80408198
bool g_cam_switched = false;       // DAT_8040819C
constexpr bool kCamOn = true;      // DAT_80408180 (1 in the data)
constexpr bool kRigidOn = true;    // DAT_80408184 (1 in the data)

float cut_length(const NuGCut& c) { return bef32(c.data + 8); }  // [2]

void read_matrix(const std::uint8_t* p, float m[4][4]) {
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = bef32(p + r * 16 + k * 4);
}

// 800215CC: an animation's joint count (ANI4 u16 +4, else s16 +4).
int anim_joints(const std::uint8_t* a) {
  return be32(a) == kAni4 ? int(be16(a + 4)) : int(std::int16_t(be16(a + 4)));
}

// 8003F63C(inst, m): the [8] box's centre (or 0) into +0x60, through m when given (8000ED80).
void place_centre(NuGCutInstance& in, const float (*m)[4]) {
  const std::uint8_t* b = in.cut->at(in.cut->word(8));
  if (!b) {
    in.centre[0] = in.centre[1] = in.centre[2] = 0.0f;  // (DAT_80193610)
  } else {
    for (int k = 0; k < 3; ++k) in.centre[k] = (bef32(b + 0xC + k * 4) + bef32(b + k * 4)) * 0.5f;  // (8019360C)
  }
  if (m) {
    const float p[3] = {in.centre[0], in.centre[1], in.centre[2]};
    for (int k = 0; k < 3; ++k) in.centre[k] = p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k] + m[3][k];
  }
}

// 8003F794(cam inst, camera system): play reset.
void cam_reset(NuGCutCamInst& ci, const NuGCut& c) {
  const std::uint8_t* cs = c.at(c.word(4));
  ci.sw = 0;
  ci.blend = 0;
  ci.cur = std::int8_t(cs[0x10]);
  const std::uint32_t n = be32(cs);
  for (std::uint32_t i = 0; i < n && i * 4 + 1 < ci.state.size(); ++i) {
    ci.state[i * 4] &= 0xFD;
    ci.state[i * 4 + 1] = 0;
  }
}

// 800407F4(t, switches, &next, &cam): forward over the switches passed, else back over those not reached yet.
// Returns whether the camera changed.
bool switch_find(const NuGCut& c, float t, const std::uint8_t* sw, std::uint8_t& idx, std::uint8_t& out) {
  const int n = int(be32(sw));
  const std::uint8_t* times = c.at(be32(sw + 4));
  const std::uint8_t* cams = c.at(be32(sw + 8));
  bool changed = false;
  if (int(idx) < n) {
    do {
      if (t < bef32(times + idx * 4)) break;
      changed = true;
      out = cams[idx];
      ++idx;
    } while (int(idx) < n);
  }
  if (!changed) {
    while (idx != 0 && t < bef32(times + (idx - 1) * 4)) {
      --idx;
      if (idx == 0) {
        std::fprintf(stderr, "[gcutscn] StateAnimEvaluate problem (line 0x13d3)\n");
        out = cams[0];
      } else {
        out = cams[idx - 1];
      }
      changed = true;
    }
  }
  return changed;
}

// An ANI4 node's matrix (8001BE94 the camera's node, 8003DC14 / 8003CEE0 node 0): 80020788 at t - 1 (DAT_801905E0 / E8),
// the node's joint flags (+0x34 byte): 1 a rotation (8000D010 / 8000EB24 of channels 3..5 x 10430.378) else identity
// (8000DC10); 8 (when scaled) the rows scaled by channels 6..8 (8000E1BC / 8000EA94); translation channels 0..2
// (8000DEF0); the z mirror. Returns the channel count, the values in v.
int ani4_node(const NuGCut& c, std::uint32_t a, float t, int node, float m[4][4], bool scaled, float v[32]) {
  const int n = NuAnimCutAni4(c.data, c.size, a, t - 1.0f, node, v, 32);
  const std::uint32_t fl = be32(c.data + a + 0x34);
  const std::uint8_t jf = fl && fl + std::uint32_t(node) < c.size ? c.data[fl + std::uint32_t(node)] : 0;
  if (!(jf & 1)) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
  } else {
    NuMtxRotateXYZ(m, int(v[3] * 10430.378f), int(v[4] * 10430.378f), int(v[5] * 10430.378f));
  }
  if (scaled && (jf & 8))
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) m[r][k] *= v[6 + r];
  for (int k = 0; k < 3; ++k) m[3][k] += v[k];
  m[0][2] = -m[0][2], m[1][2] = -m[1][2], m[2][0] = -m[2][0];
  m[2][1] = -m[2][1], m[2][3] = -m[2][3], m[3][2] = -m[3][2];
  static const bool trace = std::getenv("LSW_TRACE_ANI4_EVAL") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[ani4 eval] anim 0x%X t %.2f node %d: %d channels, flags 0x%X, pos (%.2f %.2f %.2f) rot (%.3f %.3f %.3f)%c",
                 a, t, node, n, unsigned(jf), v[0], v[1], v[2], v[3], v[4], v[5], 10);
  return n;
}

// instNuGCutCamSysUpdate 8003C924(t, inst).
void cam_update(NuGCutInstance& in, float t) {
  const NuGCut& c = *in.cut;
  NuGCutCamInst& ci = *in.cam;
  const std::uint8_t* cs = c.at(c.word(4));
  if (const std::uint32_t swo = be32(cs + 0xC)) {
    const std::uint8_t* sw = c.at(swo);
    std::uint8_t cam = 0;
    if (switch_find(c, t, sw, ci.sw, cam)) {
      ci.cur = std::int8_t(cam);
      in.flags2 |= 0x80000u;
      g_cam_switched = true;
    }
    // Within a frame (801933F0) of the next switch to another camera: evaluated at the frame before it (the
    // animation doesn't run into the next shot).
    if (int(ci.sw) < int(be32(sw))) {
      const float st = bef32(c.at(be32(sw + 4)) + ci.sw * 4);
      if (st - t < 1.0f && std::int8_t(c.at(be32(sw + 8))[ci.sw]) != ci.cur) {
        const float e = st - 1.0f;
        in.eval = e;
        if (in.flags & 0x2000) in.eval = cut_length(c) - e;
        if (in.eval < 1.0f) in.eval = 1.0f;
      }
    }
  }
  // The blends (+0x00, count +0x0C): none are ever added (8003F6E4 zeroes the count), so their walk does nothing.
  if (ci.blend < ci.blend_count) stub_hit(0x8003C924, "cut camera blends");
  if (ci.cur < 0) return;
  if (be32(cs) <= std::uint32_t(ci.cur))
    std::fprintf(stderr, "[gcutscn] instNuGCutCamSysUpdate: internal error (line 0xb7e)\n");
  const std::uint8_t* rec = c.at(be32(cs + 4)) + ci.cur * 0x50;
  const std::uint8_t* anim = c.at(be32(cs + 8));
  const int node = rec[0x42];
  if (!(rec[0x40] & 1) || !anim || anim_joints(anim) <= node) {
    read_matrix(rec, g_cam_mtx);  // the camera's still matrix
  } else if (be32(anim) == kAni4) {
    float v[32];
    ani4_node(c, be32(cs + 8), in.eval, node, g_cam_mtx, true, v);  // 8001BE94
  } else {
    NuAnimCutNode(c.data, anim, in.eval, node, g_cam_mtx);  // 80016A98 + 800187F4
  }
  if (in.flags & 0x1000000) NuMtxMul(g_cam_mtx, g_cam_mtx, in.mtx);  // 8000D134
  g_cam_new = true;
  // (A blending camera (state byte 0 bit 2) would slerp from the blend's matrix here: none.)
  if (std::size_t(ci.cur) * 4 < ci.state.size() && (ci.state[std::size_t(ci.cur) * 4] & 2))
    stub_hit(0x8003C924, "cut camera blend (slerp)");
}

// 8003DD80(t, entry, m): a rigid entry's matrix at time t. No animation (+0x4C): the entry's matrix. Else node 0
// of its animation (80016A98 + 800187F4: NuAnimCutNode), then the entry's translation row added (8000DEF0).
void rigid_eval(const NuGCut& c, const std::uint8_t* e, float t, float m[4][4]) {
  const std::uint32_t a = be32(e + 0x4C);
  if (!a) {
    read_matrix(e, m);
    return;
  }
  const std::uint8_t* anim = c.at(a);
  if (be32(anim) == kAni4) {
    float v[32];
    ani4_node(c, a, t, 0, m, true, v);  // 8003DC14
    for (int k = 0; k < 3; ++k) m[3][k] += bef32(e + 0x30 + k * 4);
    return;
  }
  NuAnimCutNode(c.data, anim, t, 0, m);
  for (int k = 0; k < 3; ++k) m[3][k] += bef32(e + 0x30 + k * 4);
}

void mul_placed(const NuGCutInstance& in, float m[4][4]) {  // 8000D134(m, m, +0x18) when placed
  if (!(in.flags & 0x1000000u)) return;
  float r[4][4];
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      r[i][j] = m[i][0] * in.mtx[0][j] + m[i][1] * in.mtx[1][j] + m[i][2] * in.mtx[2][j] + m[i][3] * in.mtx[3][j];
  std::memcpy(m, r, sizeof r);
}

// The scene-drawn rigid entries (no flag 2, found) at time t: the visibility switches (+0x50, 800407F4), then
// the visible ones placed at their matrix (80013454). locators: 8003E0B4, which then runs each still-visible entry's
// attached locators (+0x5A the first, 0xFF none; +0x59 the count) through the kind dispatch (as 8003F4DC: debris unless
// hold, the game type's update, DAT_804081E4 while +0x98 != 0) at the entry's placed matrix, hold as the menu argument;
// else 8003FE20.
void rigid_update(NuGCutInstance& in, float t, int hold, bool locators) {
  const NuGCut& c = *in.cut;
  for (std::size_t i = 0; i < in.rigid.size(); ++i) {
    const std::uint8_t* e = NuGCutRigidEntry(c, int(i));
    const std::uint8_t f = e[0x58];
    if ((f & 2) || !(f & 4)) continue;
    NuGCutRigidRec& r = in.rigid[i];
    std::uint8_t v = 0;
    if (const std::uint8_t* sw = c.at(be32(e + 0x50)); sw && switch_find(c, t, sw, r.sw, v))
      NuSpecialSetVisible(r.sp, v != 0);  // 80013200
    if (!NuSpecialVisible(r.sp)) continue;  // 800131B8
    float m[4][4];
    rigid_eval(c, e, t, m);
    mul_placed(in, m);
    NuSpecialSetMatrix(r.sp, m);  // 80013454
    if (locators && NuSpecialVisible(r.sp) && e[0x5A] != 0xFF) {
      static const bool trace = std::getenv("LSW_TRACE_CUT_ATTACHED") != nullptr;  // (not in the original)
      if (trace)
        std::fprintf(stderr, "[gcut] rigid %d: locators %d..%d at (%.2f %.2f %.2f) t %.2f hold %d\n", int(i), e[0x5A],
                     e[0x5A] + e[0x59] - 1, m[3][0], m[3][1], m[3][2], t, hold);
      for (int k = 0; k < e[0x59]; ++k) NuGCutLocatorUpdate(in, t, e[0x5A] + k, m, hold);
    }
  }
}

// The systems' final evaluations (8003B118 / 8003B310): rigid 8003FE20; characters 80040284 (only the callbacks
// DAT_804081C0 / BC, never set for this game's flag-2 characters: nothing); locators 8003F904 (each record's clock,
// +0, = 0 (DAT_80193614); the time argument is unused).
void systems_at(NuGCutInstance& in, float t) {
  const NuGCut& c = *in.cut;
  if (c.word(5) && !in.rigid.empty()) rigid_update(in, t, 0, false);
  for (NuGCutLocRec& r : in.locs) r.clock = 0.0f;  // 8003F904 (when +0xA8)
}

// 8003B118: at the end (not playing, finished, time = length; the systems evaluated there).
void finish(NuGCutInstance& in) {
  const float len = cut_length(*in.cut);
  in.flags = (in.flags & ~0x40000000u) | 0x80000u;
  in.flags2 &= ~0x2000000u;
  in.time = in.eval = len;
  g_cut_ani4_end = true;  // DAT_80407CC8 = 1 around them
  systems_at(in, (in.flags & 0x2000) ? len - in.time : in.time);
  g_cut_ani4_end = false;
  // (The +0xD8 sounds stopped: no instance here has them.)
}

// 8003B310: back to the start (not playing / finished, time 1 (80193164), the systems there).
void rewind(NuGCutInstance& in) {
  in.flags &= 0xBFF7FFFFu;
  in.time = in.eval = 1.0f;
  in.flags2 &= ~0x2000000u;
  systems_at(in, (in.flags & 0x2000) ? cut_length(*in.cut) - 1.0f : 1.0f);
}

int repeat_count(std::uint32_t f) {  // bits 14..18, signed
  return std::int32_t((f << 13) | (f >> 19)) >> 27;
}

// 8003BA5C's view test: the [8] box against the distance (+0x84, flag 0x400000) and the view (flag 0x800000).
// Neither flag is set by anything ported (none of the game's calls was found to set them): in view.
void view_test(NuGCutInstance& in) {
  in.flags |= 0x200000u;
  if (!in.cut->word(8)) return;
  if (in.flags & 0x400000u) stub_hit(0x8002406C, "cut distance test");
  if (in.flags & 0x800000u) stub_hit(0x80023628, "cut view test");
}

void update_one(NuGCutInstance& in, float dt, int hold, int param4);

// The rest of a chained instance's start (8003BA5C's LAB_8003c5b8): its first update now.
void run_chain(NuGCutInstance& in, float f, float dt, int param4) {
  NuGCutInstance& ch = *in.chain;
  NuGCutPlay(ch);
  ch.time += f;
  view_test(ch);
  update_one(ch, dt, 0, param4);
  in.chain = nullptr;
}

// 8003BA5C(dt, inst, hold, param4).
void update_one(NuGCutInstance& in, float dt, int hold, int param4) {
  const NuGCut& c = *in.cut;
  in.flags2 &= ~0x80000u;
  in.flags = (in.flags & 0xFFFFE01Fu) | (std::uint32_t(g_stamp & 0xFF) << 5);
  if (in.flags & 0x100000u) return;
  if (c.word(14) & 0x10000000u) return;
  // (DAT_804081E8, a callback for cuts with [14] 0x20000000 the camera is inside: null.)
  in.flags &= ~2u;
  // (+0xD8: the instance's sounds, none.)
  if (!(in.flags & 0x40000000u)) {
    if ((in.flags & 0x82000000u) != 0x2000000u) return;
    NuGCutPlay(in);
  }
  // (Streaming buffers, DAT_804081A8: no streamed cut on the disc.)
  view_test(in);
  if (!(in.flags & 0x200000u)) return;
  if (in.flags & 0x20000000u) hold = 1;
  // (DAT_804081B0 / +0x8C 0x8000000 skip requests, +0x8C 0x400000 -> DAT_804081AC: never set here.)
  (void)param4;
  const float len = cut_length(c);
  const bool streamed = 1 < c.version() && std::int32_t(c.word(14)) < 0;
  if (!(in.flags & 0x80000000u)) {
    if (!hold) in.flags |= 0x80000000u;  // started: the first update evaluates at time 1
  } else if (!hold) {
    in.time += in.rate * dt;
    // (+0x8C 0x200000: 8003B874, streaming.)
    if (in.time < 1.0f) {
      const std::uint32_t f = in.flags;
      if (!(f & 0x8000000u)) {
        if (!(f & 0x4000000u)) rewind(in);
        else in.time = 1.0f;
      } else if (f & 0x10000000u) {
        if (in.rate < 0.0f) in.rate = -in.rate;
        in.time = 2.0f - in.time;
      } else {
        const int n = repeat_count(f);
        if (n < 1) {
          if (!in.chain) {
            rewind(in);
            return;
          }
          const float d = 1.0f - in.time;
          rewind(in);
          run_chain(in, d, dt, param4);
          return;
        }
        const float d = 1.0f - in.time;
        in.flags = (std::uint32_t(n - 1) * 0x4000u & 0x7C000u) | (f & 0xFFF83FFFu);
        NuGCutPlay(in);
        in.flags |= 0x80000000u;
        in.time += d;
      }
    } else if (len - 1.0f <= in.time) {
      if (streamed) {
        stub_hit(0x8003BA5C, "a streamed cut's next block");
      } else if (in.flags & 0x8000000u) {  // ping-pong
        in.time = (len - 1.0f) - (in.time - (len - 1.0f));
        if (0.0f < in.rate) in.rate = -in.rate;
      } else if (in.flags2 & 0x2000000u) {  // held at the end
        in.flags |= 0x80000u;
        in.time = len - 1.0f;
      } else {
        if (in.on_end) {
          auto cb = in.on_end;
          in.on_end = nullptr;
          cb(in);
        }
        const std::uint32_t f = in.flags;
        const int n = repeat_count(f);
        float d = in.time - (len - 1.0f);
        if (len < d) d = 0.0f;
        if (n < 1) {
          if (in.chain) {
            finish(in);
            run_chain(in, d, dt, param4);
            return;
          }
          if (!(f & 0x10000000u)) {
            finish(in);
          } else {  // looping
            NuGCutPlay(in);
            in.flags |= 0x80000000u;
            in.time += d;
          }
        } else {
          in.flags = (std::uint32_t(n - 1) * 0x4000u & 0x7C000u) | (f & 0xFFF83FFFu);
          NuGCutPlay(in);
          in.flags |= 0x80000000u;
          in.time += d;
        }
      }
    }
  }
  // LAB_8003c644: the systems at the time (reversed: length - time; the camera's animation still reads +0x94).
  in.eval = in.time;
  const float t = (in.flags & 0x2000) ? len - in.time : in.time;
  if (kCamOn && in.cam) cam_update(in, t);
  // (+0xAC, the triggers 800406C8: no instance here has them.)
  if (kRigidOn && !in.rigid.empty()) rigid_update(in, t, hold, true);  // 8003E0B4(t, inst, hold)
  // (The characters are evaluated at their draw: 8003C754.)
}

// 8003CEE0(t, locator, m): a locator's matrix. No animation (+0x50): the locator's own (+0x00). Else node 0: rotation
// (joint flag 1: 8000D010 of curves 3..5 x 10430.378, else identity), translation (curves 0..2), the z mirror
// (m[0][2], m[1][2], m[2][0], m[2][1], m[2][3], m[3][2] negated), then + the locator's +0x30 (8000DEF0). No scale.
// ANI4: the same from 8001BFC4's node 0 values (ani4_node, unscaled).
void locator_eval(const NuGCut& c, const std::uint8_t* loc, float t, float m[4][4]) {
  const std::uint8_t* anim = c.at(be32(loc + 0x50));
  if (!anim) return read_matrix(loc, m);
  if (be32(anim) == kAni4) {
    float v[32];
    ani4_node(c, be32(loc + 0x50), t, 0, m, false, v);
    for (int k = 0; k < 3; ++k) m[3][k] += bef32(loc + 0x30 + k * 4);
    return;
  }
  NuAnimCutNode(c.data, anim, t, 0, m, false);
  for (int k = 0; k < 3; ++k) m[3][k] += bef32(loc + 0x30 + k * 4);
}

// 8003D4F0(kind, m, out): the locator's emission direction by +0x54: 0 / 1 (0, 1, 0) and 2 (0, -1, 0) as they are;
// 3 (-1, 0, 0), 4 (1, 0, 0), 5 (0, -1, 0), 6 (0, 1, 0), 7 (0, 0, 1), 8 (0, 0, -1) through m's 3x3 (8000C700). Other
// kinds write nothing (the caller's stack: 0 here).
void locator_dir(std::uint32_t kind, const float m[4][4], float out[3]) {
  float v[3] = {0.0f, 0.0f, 0.0f};
  bool turn = true;
  switch (kind) {
    case 0: case 1: v[1] = 1.0f; turn = false; break;
    case 2: v[1] = -1.0f; turn = false; break;
    case 3: v[0] = -1.0f; break;
    case 4: v[0] = 1.0f; break;
    case 5: v[1] = -1.0f; break;
    case 6: v[1] = 1.0f; break;
    case 7: v[2] = 1.0f; break;
    case 8: v[2] = -1.0f; break;
    default: turn = false; break;
  }
  if (!turn) {
    for (int k = 0; k < 3; ++k) out[k] = v[k];
    return;
  }
  for (int k = 0; k < 3; ++k) out[k] = v[0] * m[0][k] + v[1] * m[1][k] + v[2] * m[2][k];
}

// 8000AFBC: 8000ABDC's angle as radians (x 9.58738e-05).
float atan_rad(float x, float z) { return float(int(NuAtan2D(x, z))) * 9.58738019e-05f; }

// 8003D654(t, locator system, record, locator, placement): a debris locator. Its effect (the name record's +6; 0xFFFF:
// nothing; DAT_804083FC[id] empty: "Can no longer see debris effect" (0xE31)). On / rate: with an animation (+0x50) node 0's
// curve 7 (on, as an int) and curve 6 (rate) (ANI4: 8001BFC4's +0x1C / +0x18 at t - 1, the same); without, flag 8 of +0x58 and
// +0x4C. While on: a rate below -0.5 is the effect's own (+0x14 / 60); a rate above 0 emits: with flag 0x10 (a burst)
// only while the record's +4 is clear; the clock (+0) += rate, each whole 1 past 0 one emission (n). Then the
// locator's matrix (8003CEE0; flag 4: + its +0x40 through the 3x3, 8000DF24; x the placement, 8000D134), the
// direction (8003D4F0), yaw = NuAngleDiff(atan(x, z), 0x4000), pitch = atan(sqrt(x^2 + z^2), -y) (x 10430.378):
// flag 0x10: 80063E14(&-1, effect, position, n) + 80064730(pitch, yaw, 0), +4 = 1; else 80064088(dt, effect,
// position, n, pitch, yaw). Not emitting (off or rate <= 0): +4 = 0, clock 0.
void locator_debris(const NuGCut& c, float t, const std::uint8_t* names, NuGCutLocRec& rec, const std::uint8_t* loc,
                    const float (*place)[4]) {
  const std::uint16_t id = be16(names + std::uint32_t(loc[0x59]) * 0x0C + 6);
  if (id == 0xFFFF) return;
  const PtlRecord* pr = DebrisRecord(id);
  if (!pr)
    std::fprintf(stderr, "instNuGCutDebrisLocatorUpdate: Can no longer see debris effect %s%s",
                 NuGCutName(c, be32(names + std::uint32_t(loc[0x59]) * 0x0C)), "\n");
  bool emitted = false;
  int on = 0;
  float rate = 0.0f;
  const std::uint8_t* anim = c.at(be32(loc + 0x50));
  if (anim) {
    if (be32(anim) == kAni4) {
      float v[32] = {};
      const int n = NuAnimCutAni4(c.data, c.size, be32(loc + 0x50), t - 1.0f, 0, v, 32);  // 8001BFC4
      static const bool trace_v = std::getenv("LSW_TRACE_DEBRIS_LOCATOR") != nullptr;  // (not in the original)
      if (trace_v)
        std::fprintf(stderr, "[debris locator] ANI4 %d channels: %.2f %.2f %.2f | %.2f %.2f %.2f | %.9g %.9g %.9g%c", n, v[0], v[1],
                     v[2], v[3], v[4], v[5], v[6], v[7], v[8], 10);
      on = int(v[7]);
      if (on) rate = v[6];
    } else {
      on = int(NuAnimCutValue(c.data, anim, t, 0, 7));
      if (on) rate = NuAnimCutValue(c.data, anim, t, 0, 6);
    }
  } else {
    on = loc[0x58] & 8;
    if (on) rate = bef32(loc + 0x4C);
  }
  static const bool trace_on = std::getenv("LSW_TRACE_DEBRIS_LOCATOR") != nullptr;  // (not in the original)
  if (trace_on)
    std::fprintf(stderr, "[debris locator] %s t %.1f: %s on %d rate %.3f flags 0x%X%c",
                 NuGCutName(c, be32(names + std::uint32_t(loc[0x59]) * 0x0C)), t, anim ? "animated" : "still", on, rate,
                 unsigned(loc[0x58]), 10);
  if (on) {
    if (rate < -0.5f && pr) rate = float(pr->x14) / 60.0f;  // DAT_80193490 / 801934A0
    if (0.0f < rate) {
      emitted = true;
      if ((loc[0x58] & 0x10) && rec.state != 0) return;
      int n = 0;
      float clk = rec.clock + rate;
      rec.clock = clk;
      if (0.0f < clk) {
        do {
          clk -= 1.0f;  // DAT_801934A8
          ++n;
        } while (0.0f < clk);
        rec.clock = clk;
      }
      if (n) {
        float m[4][4];
        locator_eval(c, loc, t, m);
        if (loc[0x58] & 4) {  // 8000DF24
          const float o[3] = {bef32(loc + 0x40), bef32(loc + 0x44), bef32(loc + 0x48)};
          for (int k = 0; k < 3; ++k) m[3][k] += o[0] * m[0][k] + o[1] * m[1][k] + o[2] * m[2][k];
        }
        if (place) NuMtxMul(m, m, place);  // 8000D134
        float d[3];
        locator_dir(be32(loc + 0x54), m, d);
        const int ya = int(atan_rad(d[0], d[2]) * 10430.378f);  // DAT_801934AC
        std::uint32_t yu = std::uint32_t(ya - 0x4000) & 0xFFFFu;  // 8000B024
        const int yaw = std::int16_t(yu < 0x8000u ? int(yu) : int(yu) - 0x10000);
        const int pitch = std::int16_t(int(atan_rad(std::sqrt(d[0] * d[0] + d[2] * d[2]), -d[1]) * 10430.378f));
        static const bool trace = std::getenv("LSW_TRACE_CUT_LOCATORS") != nullptr;  // (not in the original)
        if (trace)
          std::fprintf(stderr, "[cut locators] emit %d x%d at (%g %g %g) pitch %d yaw %d%s\n", int(id), n, m[3][0],
                       m[3][1], m[3][2], pitch, yaw, (loc[0x58] & 0x10) ? " burst" : "");
        if (loc[0x58] & 0x10) {
          int h = -1;
          DebrisBurstAt(h, id, m[3], n);  // 80063E14
          DebrisInstSetMatB(h, pitch, yaw, 0);  // 80064730
          rec.state = 1;
        } else {
          DebrisTrailSpawn(DebrisFrameTime(), id, m[3], n, pitch, yaw, nullptr);  // 80064088 (= 800641F8, matA 0)
        }
      }
    }
  }
  if (!emitted) {
    rec.state = 0;
    rec.clock = 0.0f;  // DAT_801934A4
  }
}

// 8003F97C(t, inst, menu): each locator without +0x58 flags 1 / 2 through 8003F4DC with the placement (+0x18 when
// placed, else none).
void locators_draw(NuGCutInstance& in, float t, int menu) {
  const NuGCut& c = *in.cut;
  const std::uint32_t s = c.word(7);
  if (!s || in.locs.empty()) return;
  const std::uint8_t* ents = c.at(be32(c.data + s));
  const int n = c.data[s + 8];
  for (int i = 0; i < n && std::size_t(i) < in.locs.size(); ++i) {
    if (ents[i * 100 + 0x58] & 3) continue;
    NuGCutLocatorUpdate(in, t, i, (in.flags & 0x1000000u) ? in.mtx : nullptr, menu);
  }
}

// 8003C754(inst, menu): drawn while playing and in view, not skipped.
void draw_one(NuGCutInstance& in, int menu) {
  const std::uint32_t f = in.flags;
  if ((f & 0x100000u) || !(f & 0x40000000u) || !(f & 0x200000u)) return;
  const NuGCut& c = *in.cut;
  const float len = cut_length(c);
  const float t = (f & 0x2000) ? len - in.eval : in.eval;
  // 8003E328: the rigid entries with flag 2 (found), by their own switches (+0xD), drawn at their matrix
  // (80013070), then the reflection callback (flags 0x18), DAT_804081D8 (null), the attached locators (8003F4DC's kinds).
  if (kRigidOn && !in.rigid.empty()) {
    for (std::size_t i = 0; i < in.rigid.size(); ++i) {
      const std::uint8_t* e = NuGCutRigidEntry(c, int(i));
      if ((e[0x58] & 6) != 6) continue;
      NuGCutRigidRec& r = in.rigid[i];
      std::uint8_t v = 0;
      if (const std::uint8_t* sw = c.at(be32(e + 0x50)); sw && switch_find(c, t, sw, r.sw, v)) r.vis = v != 0;
      if (!r.vis) continue;
      float m[4][4];
      rigid_eval(c, e, t, m);
      mul_placed(in, m);
      NuSpecialDraw(r.sp, m);
      if (g_cb.rigid_refl && (be32(e + 0x58) & 0x18000000u)) g_cb.rigid_refl(c, int(i), r, m);
      // The attached locators (+0x5A the first, 0xFF none; +0x59 of them): 8003F4DC's dispatch inline (debris unless
      // menu, the game type's update, DAT_804081E4 while +0x98 != 0) at the entry's placed matrix, menu passed on.
      if (e[0x5A] != 0xFF) {
        static const bool trace = std::getenv("LSW_TRACE_CUT_ATTACHED") != nullptr;  // (not in the original)
        if (trace && e[0x59] && c.word(7)) {
          const std::uint8_t* l0 = c.at(be32(c.data + c.word(7))) + e[0x5A] * 100;
          const std::uint8_t* nm = c.at(be32(c.data + c.word(7) + 4)) + std::uint32_t(l0[0x59]) * 0x0C;
          std::fprintf(stderr, "[cut attached] draw: rigid %d locators %d..%d (first %s, kind %u, effect %u) at (%.1f %.1f %.1f) menu %d%c",
                       int(i), int(e[0x5A]), int(e[0x5A]) + int(e[0x59]) - 1, NuGCutName(c, be32(nm)), unsigned(nm[4]),
                       unsigned(be16(nm + 6)), m[3][0], m[3][1], m[3][2], menu, 10);
        }
        for (int k = 0; k < e[0x59]; ++k) NuGCutLocatorUpdate(in, t, e[0x5A] + k, m, menu);
      }
    }
  }
  // 800403FC: each character with a record, through DAT_804081B8.
  if (g_cb.char_draw)
    for (std::size_t i = 0; i < in.chars.size(); ++i)
      if (in.chars[i].ref) g_cb.char_draw(t, in, int(i), in.chars[i], menu);
  if ((in.flags2 & 0x2000000u) && in.time == len - 1.0f) return;  // (DAT_801933C4)
  if (!(in.flags & 2) && !in.locs.empty()) locators_draw(in, t, menu);  // 8003F97C (DAT_8040818C = 1)
}

}  // namespace

// 8003F4DC(t, inst, system, record, locator, placement, menu): by the locator's name kind (names + +0x59 x 0xC, +4):
// 1 the debris locator unless menu (8003D654); 2 the game type's update (DAT_804081EC + +6 x 0x14 +0x10, unless +6 is
// 0xFFFF: "blaster" 8011EDD8, not ported); 4 DAT_804081E4 (never set) while the instance's +0x98 != 0.
void NuGCutLocatorUpdate(NuGCutInstance& in, float t, int i, const float (*place)[4], int menu) {
  const NuGCut& c = *in.cut;
  const std::uint32_t s = c.word(7);
  if (!s || i < 0 || std::size_t(i) >= in.locs.size()) return;
  const std::uint8_t* loc = c.at(be32(c.data + s)) + i * 100;
  const std::uint8_t* names = c.at(be32(c.data + s + 4));
  const std::uint8_t kind = names[std::uint32_t(loc[0x59]) * 0x0C + 4];
  if (kind & 1) {
    if (menu == 0) locator_debris(c, t, names, in.locs[std::size_t(i)], loc, place);
  } else if (kind & 2) {
    if (be16(names + std::uint32_t(loc[0x59]) * 0x0C + 6) != 0xFFFF) stub_hit(0x8011EDD8, "cut blaster locator update");
  }
}

NuGCutInstance::~NuGCutInstance() {
  if (prev) prev->next = next;
  else if (g_head == this) g_head = next;
  if (next) next->prev = prev;
}

const NuGCutInstance* NuGCutStreamRequest() { return nullptr; }  // DAT_804081A8

void NuGCutStreamLoad() {  // 8003B5F8
  if (NuGCutStreamRequest()) stub_hit(0x8003B5F8, "a streamed cut's block load");
}

std::unique_ptr<NuGCutInstance> NuGCutInstanceCreate(const NuGCut* c, const char* name) {  // 8003A878
  if (!c) return nullptr;
  auto in = std::make_unique<NuGCutInstance>();  // (0xEC bytes from the buffer, zeroed)
  in->cut = c;
  const std::uint32_t f = c->word(14);
  if (1 < c->version() && std::int32_t(f) < 0) in->flags &= ~8u;  // (+0xBC / +0xC0 / +0xE4: the stream buffers)
  if (1 < c->version() && (f & 0x90000000u)) in->flags |= 4u;
  else in->flags &= ~4u;
  if (name) in->name = name;  // (801541B4 at +0x08)
  if (const std::uint8_t* cs = c->at(c->word(4))) {  // 8003F6E4: with at least one camera
    if (const std::uint32_t n = be32(cs)) {
      in->cam = std::make_unique<NuGCutCamInst>();
      in->cam->state.assign(std::size_t(n) * 4, 0);
    }
  }
  if (const int n = sys_count(*c, 5); n) {  // 8003DA04(cut, 0, buf): each entry's own special
    in->rigid.assign(std::size_t(n), NuGCutRigidRec{});
    for (int i = 0; i < n && std::size_t(i) < c->rigid_sp.size(); ++i) in->rigid[std::size_t(i)].sp = c->rigid_sp[std::size_t(i)];
  }
  if (const int n = sys_count(*c, 6); n) {  // 8003E5C4: +0x15 / +0x16 = 0xFF; no flag 2: +0 = +0x50, else the callback
    in->chars.assign(std::size_t(n), NuGCutCharRec{});
    for (int i = 0; i < n; ++i) {
      NuGCutCharRec& r = in->chars[std::size_t(i)];
      r.cur = r.last = 0xFF, r.next = 0;
      if (!(NuGCutCharEntry(*c, i)[0x5C] & 2)) {
        r.ref = std::size_t(i) < c->char_ref.size() ? c->char_ref[std::size_t(i)] : nullptr;
      } else if (g_cb.char_inst) {
        g_cb.char_inst(*c, i, r);
      }
    }
  }
  // 8003D230(locator system, &buf): one zeroed 8-byte record per locator (+8 count); a locator whose name record's
  // kind (via its +0x59) has bit 4 but neither 1 nor 2 also gets a zeroed 0x10-byte block at +4.
  if (const std::uint32_t s = c->word(7); s && c->data[s + 8]) {
    const int n = c->data[s + 8];
    const std::uint32_t ents = be32(c->data + s), names = be32(c->data + s + 4);
    in->locs.assign(std::size_t(n), NuGCutLocRec{});
    for (int i = 0; i < n; ++i) {
      const std::uint8_t kind = c->data[names + std::uint32_t(c->data[ents + std::uint32_t(i) * 100 + 0x59]) * 0x0C + 4];
      if (!(kind & 1) && !(kind & 2) && (kind & 4)) in->locs[std::size_t(i)].ext = true;
    }
  }
  // (+0xAC, the triggers: only with a trigger argument (8004063C), none here.)
  place_centre(*in, nullptr);  // 8003F63C(inst, 0)
  in->rate = 1.0f;  // +0x98 = DAT_80193148
  in->next = g_head;  // (on DAT_8040A42C at the head (param_6 0), between 8000A8A8 / 8000A8A4)
  if (g_head) g_head->prev = in.get();
  g_head = in.get();
  return in;
}

void NuGCutReset(NuGCutInstance& in) {  // 8003AD00
  in.eval = 1.0f;  // (DAT_8019314C)
  in.flags &= 0x1FF7FFFFu;
  in.on_end = nullptr;
  in.flags2 &= 0xFDF7FFFFu;
  in.time = 1.0f;
  in.chain = nullptr;
  if (in.rate < 0.0f) in.rate = -in.rate;
  for (std::size_t i = 0; i < in.rigid.size(); ++i) {  // 8003FF48
    NuGCutRigidRec& r = in.rigid[i];
    const std::uint8_t* e = NuGCutRigidEntry(*in.cut, int(i));
    r.sw = 0;
    const std::uint8_t f = e[0x58];
    if (!(f & 4)) continue;
    if (f & 2) {
      r.vis = f & 1;
    } else {
      NuSpecialSetVisible(r.sp, f & 1);  // 80013200
      float m[4][4];
      read_matrix(e, m);
      NuSpecialSetMatrix(r.sp, m);  // 80013454(rec, entry)
    }
  }
  // 8003FA64 (when +0xA8): each locator whose name record is kind 2 with an id calls that game type's reset (+8 of
  // the DAT_804081EC record) with (inst, system, record). This game's only type, "blaster", has none: nothing.
  // (+0xAC triggers 8003EF38: none; +0xD8 sounds: none.)
  if (!in.chars.empty() && g_cb.char_reset) g_cb.char_reset(in);  // DAT_804081CC
}

void NuGCutPlay(NuGCutInstance& in) {  // 8003AEA4
  in.eval = 1.0f;  // (DAT_80193154)
  in.flags = (in.flags & 0x7FF7FFFFu) | 0x40000000u;
  in.flags2 &= ~0x80000u;
  in.time = 1.0f;
  if (in.rate < 0.0f) in.rate = -in.rate;
  if (in.cam) cam_reset(*in.cam, *in.cut);  // 8003F794
  for (std::size_t i = 0; i < in.rigid.size(); ++i) {  // 8004000C
    const std::uint8_t f = NuGCutRigidEntry(*in.cut, int(i))[0x58];
    in.rigid[i].sw = 0;
    if ((f & 6) == 6) in.rigid[i].vis = f & 1;
  }
  for (NuGCutLocRec& r : in.locs) r.clock = 0.0f;  // 8003F940 (when +0xA8): each record's clock = 0 (DAT_80193618)
  // (+0xAC triggers 800407B0, +0xD8 sounds: none.)
}

void NuGCutStop(NuGCutInstance& in) {  // 8003ABC4
  in.flags &= 0x9FF7FFFFu;
  // (8004036C: the characters' DAT_804081BC, never set: nothing.)
}

void NuGCutPause(NuGCutInstance& in, bool on) {  // 8003F2C0
  in.flags = (std::uint32_t(on) << 29) | (in.flags & 0xDFFFFFFFu);
}

bool NuGCutFinished(const NuGCutInstance& in) { return (in.flags & 0x80000u) != 0; }  // 8003F2B0
void NuGCutFinish(NuGCutInstance& in) { finish(in); }  // 8003B118
float NuGCutLength(const NuGCutInstance& in) { return in.cut ? cut_length(*in.cut) : 0.0f; }

void NuGCutSetMatrix(NuGCutInstance& in, const float m[4][4]) {  // 8003F31C
  in.flags |= 0x1000000u;
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) in.mtx[r][k] = m[r][k];
  place_centre(in, in.mtx);
}

void NuGCutSetPosition(NuGCutInstance& in, const float pos[3]) {  // 8003F2D0
  in.flags |= 0x1000000u;
  const float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {pos[0], pos[1], pos[2], 1}};  // 8000DC80
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) in.mtx[r][k] = m[r][k];
  place_centre(in, in.mtx);
}

void NuGCutUpdateAll(float dt_scale, int menu, int paused) {  // 8003F02C
  if (0xFF < ++g_stamp) g_stamp = 1;
  g_cam_switched = false;  // (DAT_8040819C; 804081A0 / A4 / AC, the streaming / skip notes, too)
  if (menu) paused = 0;
  for (NuGCutInstance* in = g_head; in; in = in->next)
    if (std::int8_t((in->flags >> 5) & 0xFF) != g_stamp) update_one(*in, dt_scale, menu, paused);
}

void NuGCutFlushPending() {}  // 8003F12C

bool NuGCutInstanceLive(const NuGCutInstance* p) {
  for (const NuGCutInstance* in = g_head; in; in = in->next)
    if (in == p) return true;
  return false;
}

const float (&NuGCutCameraMatrix())[4][4] { return g_cam_mtx; }
bool NuGCutCameraNew() { return g_cam_new; }
void NuGCutCameraTaken() { g_cam_new = false; }
bool NuGCutCameraSwitched() { return g_cam_switched; }

void NuGCutDrawAll(int menu) {  // 8003F0E0
  for (NuGCutInstance* in = g_head; in; in = in->next) draw_one(*in, menu);
}

void NuGCutCharEval(const NuGCut& c, int i, float t, NuGCutCharState& o) {  // 8003E9B8
  const std::uint8_t* e = NuGCutCharEntry(c, i);
  const std::uint32_t a = be32(e + 0x44);
  o.layers = -1;
  if (!a) {
    o.visible = e[0x5C] & 1;
    o.anim = e[0x5D];
    read_matrix(e, o.m);
    o.rate = bef32(e + 0x58);
    o.blend = float(e[0x61]);
    // (start stays the caller's: this path leaves it unset.)
    return;
  }
  const std::uint8_t* anim = c.at(a);
  if (be32(anim) == kAni4) {
    // 8003E6EC: 8001BFC4's node 0 values; by the channel count (+0x0C) as the old format's curve count, but visible =
    // int(v6 + 0.1) (DAT_80193558), the animation int(v7 + 0.5) (DAT_8019355C), the rate v9's word.
    float v[32] = {};
    const int n = NuAnimCutAni4(c.data, c.size, a, t - 1.0f, 0, v, 32);
    const std::uint32_t fl = be32(anim + 0x34);
    const std::uint8_t jf = fl && fl < c.size ? c.data[fl] : 0;
    o.visible = n < 7 ? (e[0x5C] & 1) : int(std::uint32_t(int(v[6] + 0.1f)));
    o.anim = n < 8 ? e[0x5D] : int(std::uint32_t(int(v[7] + 0.5f)));
    if (o.anim != 0 && o.anim != 0xFF) o.start = n < 0xB ? float(std::int8_t(e[0x63])) : v[10];
    if (!o.visible) return;
    o.layers = n < 0xC ? -1 : int(v[11]);
    if (!(jf & 1)) {
      std::memset(o.m, 0, sizeof o.m);  // 8000DC10
      o.m[0][0] = o.m[1][1] = o.m[2][2] = o.m[3][3] = 1.0f;
    } else {
      NuMtxRotateXYZ(o.m, int(v[3] * 10430.378f), int(v[4] * 10430.378f), int(v[5] * 10430.378f));  // 8000D010
    }
    for (int k = 0; k < 3; ++k) o.m[3][k] += v[k];  // 8000DEF0
    o.m[0][2] = -o.m[0][2], o.m[1][2] = -o.m[1][2], o.m[2][0] = -o.m[2][0];
    o.m[2][1] = -o.m[2][1], o.m[2][3] = -o.m[2][3], o.m[3][2] = -o.m[3][2];
    float em[4][4];
    read_matrix(e, em);
    for (int r = 0; r < 3; ++r) {  // 8000E110 -> 8000E1BC
      const float l = std::sqrt(em[r][2] * em[r][2] + em[r][0] * em[r][0] + em[r][1] * em[r][1]);
      for (int k = 0; k < 3; ++k) o.m[r][k] *= l;
    }
    o.rate = n < 10 ? bef32(e + 0x58) : v[9];
    o.blend = n < 9 ? float(e[0x61]) : v[8];
    static const bool trace = std::getenv("LSW_TRACE_ANI4_EVAL") != nullptr;  // (not in the original)
    if (trace)
      std::fprintf(stderr, "[ani4 char] entry %d t %.2f: %d channels, visible %d anim %d start %.2f pos (%.2f %.2f %.2f)%c", i, t, n,
                   o.visible, o.anim, o.start, o.m[3][0], o.m[3][1], o.m[3][2], 10);
    return;
  }
  float v[12] = {};
  int jf = 0;
  const int n = NuAnimCutCurves(c.data, anim, t, v, 12, &jf);
  o.visible = n < 7 ? (e[0x5C] & 1) : int(v[6]);
  if (n < 8) {
    o.anim = e[0x5D];
  } else {
    o.anim = v[7] < 0.0f ? 0xFF : int(v[7]);  // (DAT_80193578)
  }
  if (o.anim != 0 && o.anim != 0xFF) o.start = n < 0xB ? float(std::int8_t(e[0x63])) : v[10];
  if (!o.visible) return;
  o.layers = n < 0xC ? -1 : int(v[11]);
  if (!(jf & 1)) {
    std::memset(o.m, 0, sizeof o.m);  // 8000DC10
    o.m[0][0] = o.m[1][1] = o.m[2][2] = o.m[3][3] = 1.0f;
  } else {
    NuMtxRotateXYZ(o.m, int(v[3] * 10430.378f), int(v[4] * 10430.378f), int(v[5] * 10430.378f));  // 8000D010
  }
  for (int k = 0; k < 3; ++k) o.m[3][k] += v[k];  // 8000DEF0
  o.m[0][2] = -o.m[0][2], o.m[1][2] = -o.m[1][2], o.m[2][0] = -o.m[2][0];
  o.m[2][1] = -o.m[2][1], o.m[2][3] = -o.m[2][3], o.m[3][2] = -o.m[3][2];
  // 8000E110 (the entry matrix's row lengths) -> 8000E1BC (rows scaled).
  float em[4][4];
  read_matrix(e, em);
  for (int r = 0; r < 3; ++r) {
    const float l = std::sqrt(em[r][2] * em[r][2] + em[r][0] * em[r][0] + em[r][1] * em[r][1]);  // 8000ECA4
    for (int k = 0; k < 3; ++k) o.m[r][k] *= l;
  }
  o.rate = n < 10 ? bef32(e + 0x58) : v[9];
  o.blend = 8 < n ? v[8] : float(e[0x61]);
}

}  // namespace lsw
