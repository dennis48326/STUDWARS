// nu2api nu3d/ngc/nugscn.c (port). See nugscn.hpp for how offsets are kept.
#include "nu2/nugscn.hpp"

#include "lsw/port.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nustring.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

namespace {

constexpr std::uint32_t tag(const char (&s)[5]) {
  return std::uint32_t(s[0]) << 24 | std::uint32_t(s[1]) << 16 | std::uint32_t(s[2]) << 8 | std::uint32_t(s[3]);
}
constexpr int kSceneVersion = 2;  // DAT_80407E78: the version this executable reads

// 800294C8: 0TST, the scene's textures. {count, count x 0x3C-byte headers, image data}; each header is
// registered with the GX texture table (80024F44) and the id kept in the scene's list.
void read_textures(int fh, NuGScn& s) {
  const int count = NuFileReadInt(fh);
  s.tex_count = count;                       // +0x198
  s.tex_headers = NuMemFileAddr(fh);         // +0x19C
  s.tids.assign(std::size_t(count), 0);      // +0x00 (NuGScnBufferAllocAligned(count x 4), cleared)
  for (int i = 0; i < count; ++i) s.tids[std::size_t(i)] = NuTexCreate(s.tex_headers + i * 0x3C);
}

// 800282E8: 00SM, the materials. {count, unused, count x 0x11C bytes}. +0xF4 texture index -> texture
// id (-1 -> none); +0xB4 next material index -> material (-1 -> none).
void read_materials(int fh, NuGScn& s) {
  const int count = NuFileReadInt(fh);
  NuFileReadInt(fh);
  s.mtls.assign(std::size_t(count), nullptr);
  s.mtl_storage.clear();
  for (int i = 0; i < count; ++i) {
    auto m = std::make_unique<NuMtl>();
    m->src = NuMemFileAddr(fh);
    m->index = i;
    const std::int32_t t = std::int32_t(be32(m->src + 0xF4));
    m->tid = (t == -1 || t < 0 || t >= int(s.tids.size())) ? 0 : s.tids[std::size_t(t)];
    s.mtls[std::size_t(i)] = m.get();
    s.mtl_storage.push_back(std::move(m));
    NuFileSeek(fh, 0x11C, 1);
  }
  for (NuMtl* m : s.mtls) {
    const std::int32_t n = std::int32_t(be32(m->src + 0xB4));
    m->next = (n == -1 || n < 0 || n >= count) ? nullptr : s.mtls[std::size_t(n)];
  }
}

// 80028444: 0SAT, the texture animations. "Reading Animated texture set..." (NuDebugMsg, line 0x3C0), then
// {count, unused, count x 0x20-byte records, pool size, the shorts pool}. Per record: +8 (a shorts index) -> the pool,
// its +0xC frames remapped from scene texture indices to texture ids (the low half of +0's entry); +0x18 / +0x1C +=
// the name table (+0x34); +0xE = 0; +0x10 material index -> material; +0x14 = 80015C88(the scene buffer, material,
// frames, 80015C34(+0x1C)) (overflow: "NuGScnBufferAllocAligned failed", line 0x162). Then the records are linked
// (+0 next, +4 prev) and the first registered (80015DD0).
void read_tex_anims(int fh, NuGScn& s) {
  static const bool report = std::getenv("LSW_OSREPORT") != nullptr;  // (the console's debug output)
  if (report)
    std::fprintf(stderr, "NuDebugMsg - ../nu2api.legogc/nu3d/ngc/ngc_obj/../nugscn.c(%d) :\nReading Animated texture set...\n",
                 0x3C0);
  const int count = NuFileReadInt(fh);
  NuFileReadInt(fh);
  const std::uint8_t* recs = NuMemFileAddr(fh);
  NuFileSeek(fh, count * 0x20, 1);
  NuFileReadInt(fh);
  const std::uint8_t* pool = NuMemFileAddr(fh);
  static const bool trace = std::getenv("LSW_TRACE_TEXANM") != nullptr;  // (not in the original)
  s.tex_anims.assign(std::size_t(count > 0 ? count : 0), NuTexAnim{});
  for (int i = 0; i < count; ++i) {
    const std::uint8_t* r = recs + i * 0x20;
    NuTexAnim& a = s.tex_anims[std::size_t(i)];
    const std::uint8_t* fr = pool + std::int32_t(be32(r + 8)) * 2;
    const int n = std::int16_t(be16(r + 0xC));
    a.frames.assign(std::size_t(n > 0 ? n : 0), 0);
    for (int k = 0; k < n; ++k) {
      const int t = std::int16_t(be16(fr + k * 2));
      a.frames[std::size_t(k)] = std::int16_t(t >= 0 && t < int(s.tids.size()) ? s.tids[std::size_t(t)] : 0);
    }
    const auto name_at = [&](std::uint32_t off) {
      return s.names ? reinterpret_cast<const char*>(s.names + off) : nullptr;  // (+0x34 + offset)
    };
    a.name = name_at(be32(r + 0x18));
    a.script = name_at(be32(r + 0x1C));
    a.b0e = 0;
    const int m = std::int32_t(be32(r + 0x10));
    a.mtl = m >= 0 && m < int(s.mtls.size()) ? s.mtls[std::size_t(m)] : nullptr;
    NuTexAnimStateInit(a.state, a.mtl, a.frames.data(), NuTexAnimFindProg(a.script));
    if (trace)
      std::fprintf(stderr, "[texanm] 0SAT %d: %s, script %s, material %d, %d frames%s\n", i, a.name ? a.name : "?",
                   a.script ? a.script : "?", m, n, a.state.prog ? "" : " (no program)");
  }
  for (int i = 0; i + 1 < count; ++i) {
    s.tex_anims[std::size_t(i)].next = &s.tex_anims[std::size_t(i + 1)];
    s.tex_anims[std::size_t(i + 1)].prev = &s.tex_anims[std::size_t(i)];
  }
  // 80015DD0(+0x80) (an empty block registers its empty list too: the port leaves it out)
  if (!s.tex_anims.empty()) NuTexAnimRegister(&s.tex_anims[0]);
}

// 8002963C: PSID, the display scene. The original resolves every offset in the header, its tables and
// the command list in place, compiles each MTL command's material (0x80 -> numtl_80024CD4 ->
// 80032CB4) and registers the scene with the display-list manager (nudlist_80010EF8). The port keeps
// the offsets, compiles the materials and registers the scene.
}  // namespace

void NuGScnReadDisplay(const std::uint8_t* disp, NuGScn& s) {
  s.disp = disp;
  int compiled = 0;
  for (const std::uint8_t* c = DispCommands(s); c && c[0] != NUDL_END_ITEM; c += 8) {
    if (c[0] != NUDL_MTL) continue;
    const std::uint8_t* src = CmdTarget(c);
    for (NuMtl* m : s.mtls)
      if (m->src == src) {
        if (!m->compiled) NuMtlCompile(*m), ++compiled;
        ++m->uses;  // numtl_80024CD4: +0xA4 += 1
        break;
      }
  }
  NuDlRegisterScene(s);  // nudlist_80010EF8 (the item bounds, SDNB, were read before)
  std::fprintf(stderr, "[nugscn] display scene: %d materials compiled\n", compiled);
}

namespace {

// 80028DAC: the spline set (0TSS): {count, size of the records}, the 8-byte records {s16 point count,
// (s16), name offset into the LBTN table}, then each spline's points (count x 12 bytes) in order.
void read_splines(int fh, NuGScn& s) {
  const int n = NuFileReadInt(fh);
  const int size = NuFileReadInt(fh);
  const std::uint8_t* rec = NuMemFileAddr(fh);
  NuFileSeek(fh, size, 1);
  if (!s.names) std::fprintf(stderr, "[nugscn] spline set before the name table\n");
  s.splines.resize(std::size_t(std::max(0, n)));
  for (NuSpline& sp : s.splines) {
    sp.count = std::int16_t(be16(rec));
    sp.name = reinterpret_cast<const char*>(s.names) + be32(rec + 4);  // + the table (+0x34)
    rec += 8;
    // (Stride from the name -> stride table DAT_80407E94: null, so 12 and the points stay in the file,
    // right behind their record.)
    sp.stride = 12;
    sp.points = rec;
    rec += sp.count * 12;
  }
}

// 800286B4: LBAI, the instance animations: {count, (unused), count x 0x60}. For each display-scene
// instance whose +0xC4 isn't -1: +0xC4 = the record (by index), the instance's +0x00..+0x3F copied into the
// record's matrix and the record's +0x5E = the instance. Then count x 0x40 bytes for the matrices (+0x4C).
void read_inst_anims(int fh, NuGScn& s) {
  const int count = NuFileReadInt(fh);
  NuFileReadInt(fh);
  const std::uint8_t* recs = NuMemFileAddr(fh);
  s.inst_anims.assign(std::size_t(std::max(0, count)), NuInstAnim{});
  for (int i = 0; i < count; ++i) {
    const std::uint8_t* r = recs + i * 0x60;
    NuInstAnim& a = s.inst_anims[std::size_t(i)];
    for (int k = 0; k < 16; ++k) a.mtx[k / 4][k % 4] = bef32(r + k * 4);
    a.rate = bef32(r + 0x40), a.delay = bef32(r + 0x44), a.extra = bef32(r + 0x48), a.time = bef32(r + 0x4C);
    a.flags = be32(r + 0x50), a.rate0 = bef32(r + 0x54), a.last = bef32(r + 0x58);
    a.anim = r[0x5C], a.inst = be16(r + 0x5E);
  }
  const int n = s.disp ? std::int32_t(be32(s.disp + 0x6C)) : 0;
  const std::uint8_t* inst = s.disp ? Rel(s.disp + 0x70) : nullptr;
  s.inst_anim_of.assign(std::size_t(std::max(0, n)), -1);
  if (!recs) return;
  for (int i = 0; i < n; ++i, inst += 0xD0) {
    const std::int32_t k = std::int32_t(be32(inst + 0xC4));
    if (k == -1) continue;  // (-> 0)
    if (k < 0 || k >= count) {  // (the original points past the records)
      std::fprintf(stderr, "[nugscn] instance %d: animation record %d of %d\n", i, k, count);
      continue;
    }
    s.inst_anim_of[std::size_t(i)] = k;
    NuInstAnim& a = s.inst_anims[std::size_t(k)];
    for (int j = 0; j < 16; ++j) a.mtx[j / 4][j % 4] = bef32(inst + j * 4);
    a.inst = i;
  }
}

// 80028860: BILA, the scene's animations: {count, (unused), count x -> anim}. The original resolves every
// offset inside each animation in place (blocks, nodes, constants, curves, keys); the port resolves them as
// it reads (Rel). (With DAT_80407E90, never set, it would also flag 9-curve nodes' scale curves 6..8 stepped
// when their keys hold a 1 / 0 pattern: dead here.)
void read_anims(int fh, NuGScn& s) {
  const int count = NuFileReadInt(fh);
  NuFileReadInt(fh);
  const std::uint8_t* arr = NuMemFileAddr(fh);
  s.has_anims = arr != nullptr;
  s.anims.assign(std::size_t(std::max(0, count)), nullptr);
  for (int i = 0; i < count; ++i) s.anims[std::size_t(i)] = Rel(arr + i * 4);
}

}  // namespace

const NuInstAnim* NuGScnInstAnim(const NuGScn& s, int i) {
  if (i < 0 || std::size_t(i) >= s.inst_anim_of.size()) return nullptr;
  const int k = s.inst_anim_of[std::size_t(i)];
  return k < 0 ? nullptr : &s.inst_anims[std::size_t(k)];
}

void NuGScnUpdate(NuGScn& s, float dt) {  // 80029050
  float v = 0.0f;  // (dVar16 = DAT_801919C8; carried from one record to the next as in the original)
  if (s.has_anims && s.disp) {
    const std::uint8_t* insts = Rel(s.disp + 0x70);
    const int ninst = std::int32_t(be32(s.disp + 0x6C));
    for (NuInstAnim& r : s.inst_anims) {
      if (r.inst >= ninst) continue;  // (the original reads past the instances)
      const std::uint8_t* inst = insts + r.inst * 0xD0;
      const std::uint8_t* anim = std::size_t(r.anim) < s.anims.size() ? s.anims[std::size_t(r.anim)] : nullptr;
      if (!(be32(inst + 0xB8) & 2) || !anim) continue;
      const float end = bef32(anim);
      bool eval = true;
      if (r.flags & 0x80000000u) {
        r.time = dt * r.rate + r.time;
        if (r.flags & 0x20000000u) {
          if (r.delay <= r.time) {
            r.flags &= ~0x20000000u;
            r.time = r.time - (r.delay - 1.0f);
          }
          if (r.flags & 0x20000000u) eval = false;  // (goto: v as it was)
        }
        if (eval) {
          if (r.time < end + r.extra) {
            v = end;
            if (r.time <= end) {
              v = r.time;
              if (r.time < 1.0f) {
                r.time = 1.0f;
                r.flags &= 0x7FFFFFFFu;
                v = 1.0f;
              }
            }
          } else if (!(r.flags & 0x10000000u)) {
            r.flags &= 0x7FFFFFFFu;
            r.time = end;
            v = end;
          } else {  // looping
            const float span = (end + r.extra) - 1.0f;
            const float laps = float(std::floor(double((r.time - 1.0f) / span)));  // 8000B264
            r.time = r.time - laps * span;
            v = r.time;
          }
          if (r.flags & 0x40000000u) v = (end + 1.0f) - v;
        }
      } else {
        v = r.time;
      }
      if (v != r.last) {
        NuAnimTime at;
        NuAnimTimeOf(v, anim, at);
        if (const std::uint8_t* node = NuAnimFirstNode(anim, at)) NuAnimNodeMatrix(node, at, r.out);
        r.last = v;
      }
      std::memcpy(r.mtx, r.out, sizeof r.mtx);
      r.mtx[3][0] += bef32(inst + 0x70);
      r.mtx[3][1] += bef32(inst + 0x74);
      r.mtx[3][2] += bef32(inst + 0x78);
    }
  }
  // 8002A5D8: empty.
  // LSW_TRACE_SCENE_ANIM=1: the records at the first update, then the playing ones every 60 updates.
  static const bool trace = std::getenv("LSW_TRACE_SCENE_ANIM") != nullptr;
  static const NuGScn* traced = nullptr;
  static int frame = 0;
  if (!trace) return;
  const bool first = traced != &s;
  if (first) traced = &s, frame = 0;
  if (!first && ++frame % 60) return;
  int playing = 0;
  for (const NuInstAnim& r : s.inst_anims) playing += (r.flags >> 31) & 1;
  std::fprintf(stderr, "[scene anim] %s update %d: %zu records (%d playing), %zu animations\n", first ? "first" : "",
               frame, s.inst_anims.size(), playing, s.anims.size());
  for (std::size_t k = 0; k < s.inst_anims.size(); ++k) {
    const NuInstAnim& r = s.inst_anims[k];
    if (!first && !(r.flags & 0x80000000u)) continue;
    if (first && k >= 40) continue;
    std::fprintf(stderr, "  rec %zu inst %d anim %d flags %08X time %.2f last %.2f pos (%.2f %.2f %.2f)\n", k, r.inst, r.anim,
                 r.flags, r.time, r.last, r.mtx[3][0], r.mtx[3][1], r.mtx[3][2]);
  }
}

void NuSpline::point(int i, float out[3]) const {
  for (int k = 0; k < 3; ++k) out[k] = bef32(points + i * stride + k * 4);
}

const NuSpline* NuSplineFind(const NuGScn* s, const char* name) {  // 800138D4
  if (!s) return nullptr;
  for (const NuSpline& sp : s->splines)
    if (NuStrICmp(name, sp.name) == 0) return &sp;
  return nullptr;
}

std::unique_ptr<NuGScn> NuGScnRead(std::unique_ptr<std::uint8_t[]> storage, const std::uint8_t* file,
                                   std::size_t size) {  // 80029EC8
  auto s = std::make_unique<NuGScn>();
  s->storage = std::move(storage);
  s->file = file;
  s->size = size;
  const int fh = NuMemFileOpen(file, int(size), 0);
  if (!fh) return nullptr;
  NuFileBeginBlkRead(fh, tag("02UN"));
  s->version = NuFileReadInt(fh);
  NuFileReadInt(fh);
  if (s->version < kSceneVersion)  // line 0x856
    std::fprintf(stderr, "[nugscn] Scene file out of date. Reconvert %s\n", "(scene)");
  if (s->version > kSceneVersion)  // line 0x85A
    std::fprintf(stderr, "[nugscn] Rebuild code. Executable out of date\n");
  std::vector<const std::uint8_t*> nib;  // +0x1A8 / +0x1AC (HNIB / 0NIB)
  int nib_count = 0;
  for (std::uint32_t t; (t = std::uint32_t(NuFileBeginBlkRead(fh, 0))) != 0; NuFileendBlockRead(fh)) {
    if (t == tag("DINI")) continue;  // nothing read
    if (t == tag("0TST")) read_textures(fh, *s);
    else if (t == tag("00SM")) read_materials(fh, *s);
    else if (t == tag("0TSS")) read_splines(fh, *s);
    else if (t == tag("0SAT")) read_tex_anims(fh, *s);  // 80028444
    else if (t == tag("BILA")) read_anims(fh, *s);
    else if (t == tag("LBAI")) read_inst_anims(fh, *s);
    else if (t == tag("TROP")) NuPortalSetRead(fh, s->portals), s->has_portals = true;  // 80028B88
    else if (t == tag("LBTN")) {  // LBTN: {size, names}
      const int n = NuFileReadInt(fh);
      s->names = NuMemFileAddr(fh);
      NuFileSeek(fh, n, 1);
    } else if (t == tag("HNIB")) {  // BINH: {count, count x name offsets}
      nib_count = NuFileReadInt(fh);
      for (int i = 0; i < nib_count; ++i) NuFileReadInt(fh);  // names + offset (kept as offsets)
      NuFileSeek(fh, nib_count * 4, 1);
      nib.clear();
    } else if (t == tag("0NIB")) {  // BIN0: one entry each
      nib.push_back(NuMemFileAddr(fh));
    } else if (t == tag("SDNB")) {  // SDNB: "Reading Bounds set..." (line 0x800)
      NuFileReadInt(fh);
      s->bounds_count = NuFileReadInt(fh);  // +0x180 = +0x184
      NuFileReadInt(fh);
      NuFileReadInt(fh);
      s->bounds_a = NuMemFileAddr(fh);       // +0x188: count x 16
      NuFileSeek(fh, s->bounds_count * 16, 1);
      s->bounds_b = NuMemFileAddr(fh);       // +0x18C: count x 32
      NuFileSeek(fh, s->bounds_count * 32, 1);
    } else if (t == tag("PSID")) {  // PSID: "Reading Display Scene..." (line 0x7EC)
      NuGScnReadDisplay(NuMemFileAddr(fh), *s);
    }
  }
  NuFileendBlockRead(fh);
  NuFileClose(fh);
  return s;
}

NuGScn::~NuGScn() {  // 8002A3A8 (texture part; material removal 80024D44 / 80024C64 not ported)
  if (!tex_anims.empty()) NuTexAnimUnregister(&tex_anims[0]);  // 80015E48 (when +0x80)
  NuDlUnregisterScene(*this);
  for (NuMtl* m : mtls) NuMtlForget(m);  // (80033EA4, from the material removal)
  for (int id : tids) NuTexDestroy(id);
  NuGeomForget(file, size);
}

std::unique_ptr<NuGScn> NuGScnLoad(const char* name) {  // 8002A4B0
  const std::string path = NuStrChangeExt(name, "csc");
  const int size = NuFileSize(path.c_str());
  if (size <= 0) return nullptr;
  // The level memory: a 32-byte boundary + 0x10 (texture data in the file is aligned for that).
  std::unique_ptr<std::uint8_t[]> storage(new std::uint8_t[std::size_t(size) + 0x40]);
  std::uint8_t* file = reinterpret_cast<std::uint8_t*>(
      ((reinterpret_cast<std::uintptr_t>(storage.get()) + 0x1F) & ~std::uintptr_t(0x1F)) + 0x10);
  const int got = NuFileLoadBuffer(path.c_str(), file, size);
  if (got <= 0) return nullptr;
  return NuGScnRead(std::move(storage), file, std::size_t(got));
}

}  // namespace lsw
