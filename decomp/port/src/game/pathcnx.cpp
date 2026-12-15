#include "game/pathcnx.hpp"
#include "game/aisys.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "lsw/port.hpp"
#include "nu2/gcutscn.hpp"
#include "nu2/nugscn.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <strings.h>
#endif

namespace lsw {

namespace {

bool trace() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_PATHCNX") != nullptr;
  return t;
}

bool ieq(const char* a, const char* b) {  // nustring_80007DA4 == 0
#ifdef _WIN32
  return _stricmp(a, b) == 0;
#else
  return strcasecmp(a, b) == 0;
#endif
}

// The AiLink the controller drives (null when gone).
AiLink* link_of(AiSys* s, const PathCnxCtrl& c) {
  if (!s || c.path < 0 || std::size_t(c.path) >= s->paths.size()) return nullptr;
  AiPath& p = s->paths[std::size_t(c.path)];
  if (c.link < 0 || std::size_t(c.link) >= p.links.size()) return nullptr;
  return &p.links[std::size_t(c.link)];
}

// The frame count: the cut's length (its +8 float), else the special's animation's (scene +0x50[anim +0x5C]: its
// first float), else 1; at most 0x400 (8012CBA8 / 8012BF24). has_anim: the special has an animation record.
int frame_count(const PathCnxCtrl& c, NuInstAnim** anim) {
  if (anim) *anim = nullptr;
  if (c.cut) {
    const int n = c.cut->cut ? int(bef32(c.cut->cut->data + 8)) : 1;
    return n > 0x400 ? 0x400 : n;
  }
  NuInstAnim* a = NuSpecialAnim(c.sp);  // 8001384C
  if (anim) *anim = a;
  int n = 1;
  if (a) {
    const NuGScn* s = c.sp.scene;
    if (s && std::size_t(a->anim) < s->anims.size() && s->anims[std::size_t(a->anim)])
      n = int(bef32(s->anims[std::size_t(a->anim)]));
  }
  return n > 0x400 ? 0x400 : n;
}

bool frame_bit(const std::uint32_t* f, int i) { return (f[i % 32] >> (i / 32)) & 1; }

}  // namespace

std::uint32_t PathCnxFlag(const char* n) {  // 8013392C
  static const struct {
    const char* name;
    std::uint32_t bit;
  } kFlags[] = {{"JUMP", 1},          {"DBLJUMP", 2},           {"R2D2GLIDE", 4},     {"ZIPUP", 8},
                {"USEHATCH", 0x10},   {"JARJARJUMP", 0x20},     {"HOVERTUBE", 0x40},  {"FORGOODIES", 0x80},
                {"FORBADDIES", 0x100}, {"OBSTACLE", 0x20000000}, {"JUMP_NOW", 0x400}, {"DONT_JUMP_NOW", 0x800},
                {"BLOCK", 0x80000000u}, {"BIGJUMP", 0x1000}};
  for (const auto& f : kFlags)
    if (ieq(n, f.name)) return f.bit;
  return 0;
}

std::shared_ptr<PathCnxPool> PathCnxPoolCreate(int count) {  // 8012CA84
  auto p = std::make_shared<PathCnxPool>();
  p->count = count;
  p->recs.resize(std::size_t(count));
  PathCnxPoolReset(p.get());
  return p;
}

void PathCnxPoolReset(PathCnxPool* p) {  // 8012CB04
  if (!p) return;
  // Both lists cleared (80155D54 over 0xA8 bytes from +8 / +0x10: past the header, into the records it clears next),
  // the records cleared, each appended to the free list (80007610).
  p->free_list.clear();
  p->used.clear();
  for (int i = 0; i < p->count; ++i) {
    p->recs[std::size_t(i)] = PathCnxCtrl{};
    p->free_list.push_back(i);
  }
}

int AIPathFindLink(AiSys* s, int path, const char* from, const char* to, int* dir) {
  if (path < 0) {
    if (!s || s->paths.empty()) return -1;
    path = s->cur_path;
  }
  if (std::size_t(path) >= s->paths.size()) return -1;
  const AiPath& p = s->paths[std::size_t(path)];
  int f = -1, t = -1;
  for (std::size_t i = 0; i < p.nodes.size(); ++i)
    if (!p.nodes[i].name.empty() && ieq(p.nodes[i].name.c_str(), from)) {
      f = int(i);
      break;
    }
  for (std::size_t i = 0; i < p.nodes.size(); ++i)
    if (!p.nodes[i].name.empty() && ieq(p.nodes[i].name.c_str(), to)) {
      t = int(i);
      break;
    }
  if (f < 0 || t < 0 || f == t) return -1;
  for (int li : p.nodes[std::size_t(f)].links) {
    if (li < 0 || std::size_t(li) >= p.links.size()) continue;
    const AiLink& l = p.links[std::size_t(li)];
    if (l.a == t) {
      *dir = 1;
      return li;
    }
    if (l.b == t) {
      *dir = 0;
      return li;
    }
  }
  return -1;
}

PathCnxCtrl* AIPathCnxControllerCreate(PathCnxPool* p, AiSys* s, int path, const char* from, const char* to,
                                       const char* obj, const char* cut) {  // 8012BD1C
  if (!p || !from || !to || (!obj && !cut)) return nullptr;
  const int use_path = path >= 0 ? path : (s && !s->paths.empty() ? s->cur_path : -1);
  int dir = 0;
  if (!cut) {
    NuSpecial sp{};
    LevelWorld* w = CurrentWorld();
    if (w && w->scene) NuSpecialFind(w->scene.get(), &sp, obj, 1);  // 80012D00(aisys +5000, .., 1)
    const int li = AIPathFindLink(s, path, from, to, &dir);
    if (li < 0 || !NuSpecialExists(&sp)) return nullptr;  // 800130F4
    if (p->free_list.empty()) {
      std::fprintf(stderr, "[pathcnx] AIPathCnxControllerCreate: Increase number of controllers from %d\n", p->count);
      return nullptr;
    }
    const int i = p->free_list.front();
    p->free_list.erase(p->free_list.begin());  // 80007680
    p->used.push_back(i);                      // 80007610
    PathCnxCtrl& c = p->recs[std::size_t(i)];
    c.path = use_path, c.link = li;
    c.flags = std::uint32_t(dir) << 31 | (c.flags & 0x7FFFFFFFu);
    c.sp = sp;
    return &c;
  }
  const int li = AIPathFindLink(s, path, from, to, &dir);
  NuGCutInstance* in = nullptr;
  const int m = MinicutFind(cut);  // 8011E9F8
  if (m != -1) in = MinicutInstance(m);  // 8011EBF4
  if (trace()) std::fprintf(stderr, "[pathcnx] create: link %d minicut %d instance %p\n", li, m, (void*)in);
  if (li < 0 || !in) return nullptr;
  if (p->free_list.empty()) {
    std::fprintf(stderr, "[pathcnx] AIPathCnxControllerCreate: Increase number of controllers from %d\n", p->count);
    return nullptr;
  }
  const int i = p->free_list.front();
  p->free_list.erase(p->free_list.begin());
  p->used.push_back(i);
  PathCnxCtrl& c = p->recs[std::size_t(i)];
  c.path = use_path, c.link = li;
  c.cut = in;
  c.flags = std::uint32_t(dir) << 31 | (c.flags & 0x7FFFFFFFu);
  return &c;
}

void PathCnxSetFrames(PathCnxCtrl* c, int a, int b) {  // 8012CBA8
  if (!c) return;
  const int n = frame_count(*c, nullptr);
  if (a == -1) a = n;
  if (b == -1) b = n;
  if (a < 1) a = 1;
  if (n < b) b = n;
  for (int i = a - 1; i <= b - 1; ++i) c->frames[i % 32] |= 1u << (i / 32);
}

void PathCnxUpdate(PathCnxPool* p, AiSys* s) {  // 8012BF24
  if (!p) return;
  for (int idx : p->used) {
    PathCnxCtrl& c = p->recs[std::size_t(idx)];
    bool on;
    if (!c.cut && (c.flags & 0x20000000u) && !NuSpecialVisible(c.sp)) {
      on = false;  // CheckVisible and not drawn (800131B8)
    } else {
      NuInstAnim* anim = nullptr;
      const int n = frame_count(c, &anim);
      int cur;
      if (c.cut) cur = int(c.cut->time);  // +0x90
      else cur = anim ? int(anim->time) : 1;  // +0x4C (no animation: 1)
      if (cur < 1) cur = 1;
      else if (n < cur) cur = n;
      on = frame_bit(c.frames, cur - 1);
    }
    AiLink* l = link_of(s, c);
    if (!l) continue;  // (not in the original: the link is always there)
    std::int32_t* word = (c.flags & 0x80000000u) ? &l->f8 : &l->f4;
    std::int32_t* other = (c.flags & 0x80000000u) ? &l->f4 : &l->f8;
    const std::uint32_t set = on ? c.on : c.off, clear = on ? c.off : c.on;
    l->x21 = std::uint8_t((c.flags >> (on ? 28 : 27)) & 1);
    *word = std::int32_t(std::uint32_t(*word) & ~clear);
    *word = std::int32_t(std::uint32_t(*word) | set);
    if (c.flags & 0x40000000u) {  // bothways
      *other = std::int32_t(std::uint32_t(*other) & ~clear);
      *other = std::int32_t(std::uint32_t(*other) | set);
    }
    if (trace()) {
      static int last[64];
      if (idx < 64 && last[idx] != (on ? 2 : 1)) {
        last[idx] = on ? 2 : 1;
        std::fprintf(stderr, "[pathcnx] ctrl %d path %d link %d: %s (f4 %08X f8 %08X x21 %d)\n", idx, c.path, c.link,
                     on ? "on" : "off", unsigned(l->f4), unsigned(l->f8), l->x21);
      }
    }
  }
}

// --- object controllers (gameobstacle.c) ---

std::shared_ptr<ObjCtrlPool> ObjCtrlPoolCreate(NuGScn* scene, int count) {  // 80108AAC
  auto p = std::make_shared<ObjCtrlPool>();
  if (!scene) return p;  // (the original returns the header uncleared; nothing reads it then)
  p->scene = scene;
  p->count = count;
  p->recs.resize(std::size_t(count));
  ObjCtrlPoolReset(p.get());
  return p;
}

void ObjCtrlPoolReset(ObjCtrlPool* p) {  // 80108B3C
  if (!p) return;
  // The original appends the records at a stride of 0xA8 (the path-connection record's size, 8012CB04) though they
  // are 0x160 bytes: past the first, each overlaps the next ones. Unreached: no level makes a controller.
  p->free_list.clear();
  p->used.clear();
  for (int i = 0; i < p->count; ++i) {
    p->recs[std::size_t(i)] = ObjCtrl{};
    p->free_list.push_back(i);
  }
}

ObjCtrl* ObjectControllerCreate(ObjCtrlPool* p, const char* name) {  // 80108BE0
  if (!p || !name) return nullptr;
  if (p->free_list.empty()) {
    std::fprintf(stderr, "[objctrl] ObjectControllerCreate: Increase number of controllers from %d\n", p->count);
    return nullptr;
  }
  const int i = p->free_list.front();
  p->free_list.erase(p->free_list.begin());  // 80007680
  p->used.push_back(i);                      // 80007610
  NuSpecial sp{};
  if (!NuSpecialFind(p->scene, &sp, name, 1)) {
    // 80108CCC: off the used list, cleared, back on the free list (appended).
    for (std::size_t k = 0; k < p->used.size(); ++k)
      if (p->used[k] == i) {
        p->used.erase(p->used.begin() + std::ptrdiff_t(k));
        break;
      }
    p->recs[std::size_t(i)] = ObjCtrl{};
    p->free_list.push_back(i);
    return nullptr;
  }
  p->recs[std::size_t(i)].ctrl = sp;
  return &p->recs[std::size_t(i)];
}

void ObjCtrlSetFrames(ObjCtrl* c, int a, int b) {  // 80108D2C
  if (!c) return;
  if (a < 1) a = 1;
  if (0x400 < b) b = 0x400;
  for (int i = a - 1; i <= b - 1; ++i) c->frames[i % 32] |= 1u << (i / 32);
}

void ObjCtrlUpdate(ObjCtrlPool* p) {  // 8010859C
  if (!p) return;
  for (int idx : p->used) {
    ObjCtrl& c = p->recs[std::size_t(idx)];
    bool on;
    if ((c.flags & 0x80000000u) && !NuSpecialVisible(c.ctrl)) {
      on = false;  // CheckVisible and not drawn (800131B8)
    } else {
      const NuInstAnim* a = NuSpecialAnim(c.ctrl);  // 8001384C
      int cur = a ? int(a->time) : 1;              // +0x4C
      if (cur < 1) cur = 1;
      else if (0x400 < cur) cur = 0x400;
      on = frame_bit(c.frames, cur - 1);
    }
    const unsigned mask = on ? c.on : c.off;
    for (int i = 0; i < c.count; ++i) NuSpecialSetVisible(c.objs[i], int((mask >> i) & 1));  // 80013200
  }
}

}  // namespace lsw
