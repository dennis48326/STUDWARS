// nu2api nu3d/ngc/nuhgobj.c (port). See nuhgobj.hpp for the file layout.
#include "nu2/nuhgobj.hpp"

#include "lsw/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nustring.hpp"
#include "nu2/nutexanm.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

namespace {

constexpr int kVersion = 2;  // DAT_80407EB0

void read_nu(const std::uint8_t* p, float m[4][4]) {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) m[r][c] = bef32(p + (r * 4 + c) * 4);
}

// 80013070: a rigid special at a Nu matrix (+4 set: a non-display scene's object, 80027688: not ported).
int draw_rigid(NuHGobj& hg, const std::uint8_t* sp, const float m[4][4]) {
  if (!sp || !be32(sp)) return 0;
  if (be32(sp + 4)) return stub_hit(0x80027688, "special of a non-display scene");
  const std::uint8_t* inst = hg.At(be32(sp + 8));
  if (!inst) return 0;
  return NuDlDrawInstance(hg.scn, inst, m);  // (800119C8: 1 in view)
}

// 80013124: a skinned special (800119C8 with flag 2).
int draw_skinned(NuHGobj& hg, const std::uint8_t* sp, const float (*palette)[4][4], const float world[4][4],
                 const float* morph) {
  if (!be32(sp)) return 0;
  const std::uint8_t* inst = hg.At(be32(sp + 8));
  if (!inst) return 0;
  NuDlDrawSkinned(hg.scn, inst, world, palette, morph);
  return 1;
}

}  // namespace

void NuMtxMul(float out[4][4], const float a[4][4], const float b[4][4]) {  // 8000EEDC
  float t[4][4];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + a[r][3] * b[3][c];
  std::memcpy(out, t, sizeof t);
}

std::unique_ptr<NuHGobj> NuGHGRead(const char* name) {  // 8002A948
  const std::string path = NuStrChangeExt(name, "chg");
  const int size = NuFileSize(path.c_str());
  if (size <= 0) return nullptr;
  auto hg = std::make_unique<NuHGobj>();
  NuGScn& s = hg->scn;
  s.storage.reset(new std::uint8_t[std::size_t(size) + 0x40]);
  std::uint8_t* file = reinterpret_cast<std::uint8_t*>(
      (reinterpret_cast<std::uintptr_t>(s.storage.get()) + 0x1F) & ~std::uintptr_t(0x1F));
  if (NuFileLoadBuffer(path.c_str(), file, size) <= 0) return nullptr;
  s.file = file;
  s.size = std::size_t(size);
  const auto w = [&](int i) { return be32(file + i * 4); };
  if (std::int32_t(w(1)) < kVersion) {  // line 0x3BB
    std::fprintf(stderr, "[nuhgobj] Scene file out of date. Reconvert %s\n", path.c_str());
    return nullptr;
  }
  if (std::int32_t(w(1)) > kVersion) {  // line 0x3C0
    std::fprintf(stderr, "[nuhgobj] Rebuild code. Executable out of date\n");
    return nullptr;
  }
  std::fprintf(stderr, "[nuhgobj] Reading %s\n", path.c_str());  // line 0x3C4
  // Textures: [2] count, [3] offset table; each header registered (80024F44), its id kept (hg +0x00).
  if (w(3)) {
    const int n = std::int32_t(w(2));
    s.tex_count = n;
    s.tids.assign(std::size_t(n), 0);
    for (int i = 0; i < n; ++i) s.tids[std::size_t(i)] = NuTexCreate(hg->At(be32(file + w(3) + i * 4)));
  }
  // Materials: [4] count, [5] offset table. +0xF4: 1-based texture index -> id; compiled (80024D34; here by
  // the display scene's read below, which compiles every material its MTL commands use); +0xB4 next.
  if (w(5)) {
    const int n = std::int32_t(w(4));
    s.mtls.assign(std::size_t(n), nullptr);
    for (int i = 0; i < n; ++i) {
      auto m = std::make_unique<NuMtl>();
      m->src = hg->At(be32(file + w(5) + i * 4));
      m->index = i;
      const std::int32_t t = std::int32_t(be32(m->src + 0xF4));
      m->tid = (t > 0 && t <= int(s.tids.size())) ? s.tids[std::size_t(t - 1)] : 0;
      s.mtls[std::size_t(i)] = m.get();
      s.mtl_storage.push_back(std::move(m));
    }
    for (NuMtl* m : s.mtls) {
      const std::int32_t nx = std::int32_t(be32(m->src + 0xB4));
      m->next = (nx >= 1 && nx < n) ? s.mtls[std::size_t(nx)] : nullptr;  // (-1 and 0: none)
    }
  }
  hg->njoints = file[0x1B];
  hg->joints = hg->At(w(7));
  hg->local = hg->At(w(8));
  hg->inv_bind = hg->At(w(9));
  hg->nmap = file[0x2B];
  hg->joint_map = hg->At(w(0xB));
  hg->nlocmap = file[0x3B];
  hg->locmap = hg->At(w(0xF));
  if (w(0x10)) {
    hg->nlocators = file[0x43];
    hg->locators = hg->At(w(0x11));
  }
  hg->nlayers = file[0x4B];
  hg->layers = hg->At(w(0x13));
  hg->shadows = hg->At(w(0x14));
  if (hg->shadows)
    while (hg->shadows[hg->nshadows * 0x10 + 0xF] != 0xFF) ++hg->nshadows;
  for (int k = 0; k < 3; ++k) {
    hg->bmin[k] = bef32(file + (0x17 + k) * 4);
    hg->bmax[k] = bef32(file + (0x1A + k) * 4);
  }
  // Texture animations: [0x22] count, [0x23] the 0x20-byte records (the scene's 0SAT layout, 80028444, but with
  // file offsets): +0 / +4 links cleared, +8 -> the frames (+0xC of them), each a 0-based texture index -> its id;
  // +0x10 material index -> material; +0x18 / +0x1C (names) fixed up; +0x14 = 80015C88(the buffer (16-aligned),
  // material, frames, 80015C34(+0x1C)). Then linked in order (+0 next, +4 prev) and the first registered (80015DD0).
  if (const int count = std::int32_t(w(0x22)); count != 0) {
    static const bool trace = std::getenv("LSW_TRACE_TEXANM") != nullptr;  // (not in the original)
    const std::uint8_t* recs = hg->At(w(0x23));
    s.tex_anims.assign(std::size_t(count > 0 ? count : 0), NuTexAnim{});
    for (int i = 0; i < count; ++i) {
      const std::uint8_t* r = recs + i * 0x20;
      NuTexAnim& a = s.tex_anims[std::size_t(i)];
      const std::uint8_t* fr = file + be32(r + 8);
      const int n = std::int16_t(be16(r + 0xC));
      a.frames.assign(std::size_t(n > 0 ? n : 0), 0);
      for (int k = 0; k < n; ++k) {
        const int t = std::int16_t(be16(fr + k * 2));
        a.frames[std::size_t(k)] = std::int16_t(t >= 0 && t < int(s.tids.size()) ? s.tids[std::size_t(t)] : 0);
      }
      const int m = std::int32_t(be32(r + 0x10));
      a.mtl = m >= 0 && m < int(s.mtls.size()) ? s.mtls[std::size_t(m)] : nullptr;
      a.name = reinterpret_cast<const char*>(file + be32(r + 0x18));
      a.script = reinterpret_cast<const char*>(file + be32(r + 0x1C));
      NuTexAnimStateInit(a.state, a.mtl, a.frames.data(), NuTexAnimFindProg(a.script));
      if (trace)
        std::fprintf(stderr, "[texanm] %s %d: %s, script %s, material %d, %d frames%s\n", path.c_str(), i, a.name,
                     a.script, m, n, a.state.prog ? "" : " (no program)");
    }
    for (int i = 0; i + 1 < count; ++i) {
      s.tex_anims[std::size_t(i)].next = &s.tex_anims[std::size_t(i + 1)];
      s.tex_anims[std::size_t(i + 1)].prev = &s.tex_anims[std::size_t(i)];
    }
    if (!s.tex_anims.empty()) NuTexAnimRegister(&s.tex_anims[0]);  // 80015DD0 (unregistered by ~NuGScn, 80015E48)
  }
  // The display scene (8002963C): materials compiled, registered with the display-list manager.
  if (const std::uint8_t* disp = hg->At(w(0x24))) NuGScnReadDisplay(disp, s);
  std::fprintf(stderr, "[nuhgobj] %s: %d textures, %zu materials, %d joints, %d layers, %d locators\n",
               path.c_str(), s.tex_count, s.mtls.size(), hg->njoints, hg->nlayers, hg->nlocators);
  return hg;
}

const std::uint8_t* NuHGobjLocator(const NuHGobj& hg, int i) {  // 8002B518
  if (i < 0 || i >= hg.nlocmap || !hg.locmap || !hg.locators) return nullptr;
  const int k = hg.locmap[i];
  if (k == 0xFF) return nullptr;
  return hg.locators + k * 0x50;
}

void NuHGobjLocatorMatrix(const NuHGobj& hg, int i, const float world[4][4], const float (*joint)[4][4],
                          float out[4][4]) {  // 8002B49C
  const std::uint8_t* rec = hg.locators + hg.locmap[i] * 0x50;
  float m[4][4];
  read_nu(rec, m);
  const int j = rec[0x44];
  if (j == 0xFF || j >= hg.njoints) {
    NuMtxMul(out, m, world);
  } else {
    NuMtxMul(out, m, joint[j]);
    NuMtxMul(out, out, world);
  }
}

void NuHGobjRestPose(const NuHGobj& hg, float (*joint)[4][4], const NuJointTurn* turns, int nturns) {  // 80018F78
  // The turns by joint (the model's map +0x20 below +0x7D; a later one wins).
  const NuJointTurn* tab[256] = {};
  for (int i = 0; i < nturns; ++i) {
    if (!hg.joint_map || hg.nmap <= turns[i].joint) continue;
    const int j = hg.joint_map[turns[i].joint];
    if (j != 0xFF) tab[j] = &turns[i];
  }
  for (int i = 0; i < hg.njoints; ++i) {
    float local[4][4];
    read_nu(hg.local + i * 0x40, local);
    if (const NuJointTurn* t = i < 256 ? tab[i] : nullptr) {
      // 8000EB24 (the angles x 10430.378, 80190378), 8000DEF0 (+ the turn's translation), then 8000EB44.
      float r[4][4];
      NuMtxRotateXYZ(r, int(t->rot[0] * 10430.3779296875f), int(t->rot[1] * 10430.3779296875f),
                     int(t->rot[2] * 10430.3779296875f));
      for (int k = 0; k < 3; ++k) r[3][k] += t->trans[k];
      float out[4][4];
      NuMtxMul(out, r, local);
      std::memcpy(local, out, sizeof out);
    }
    const int parent = hg.joints[i * 0x60 + 0x50];
    if (parent == 0xFF) std::memcpy(joint[i], local, sizeof local);
    else NuMtxMul(joint[i], local, joint[parent]);
  }
}

int NuHGobjDraw(NuHGobj& hg, const float world[4][4], int nlayers, const short* layers,
                const float (*joint)[4][4], const float* const* morph) {  // 80024F68
  // (DAT_80407DD4 = 1: the object's box against the view first.)
  if (!NuDlFrustumTest(0.0f, hg.bmin, hg.bmax, world)) return 0;
  // Shadow records (+0x3C, unless +0x81): the joint shadow list 803378CC (8000EB44 per record).
  if (hg.shadows && !hg.x81)
    for (int i = 0; i < hg.nshadows; ++i) {
      const std::uint8_t* e = hg.shadows + i * 0x10;
      float m[4][4];
      NuMtxMul(m, joint[e[0xF]], world);
      const std::uint8_t* hull = e[0xE] ? hg.At(be32(e + 8)) : nullptr;
      NuJointShadowRecord(m, hg.At(be32(e + 4)), e[0xD], hg.At(be32(e)), e[0xC], hull ? hg.At(be32(hull)) : nullptr,
                          hull ? hg.At(be32(hull + 4)) : nullptr, e[0xE]);
    }
  NuGeomSkinCacheClear();  // 80030A70 (unless 8001AF7C && 8001AF84)
  int drawn = 0;
  if (!layers) nlayers = 1;
  for (int i = 0; i < nlayers; ++i) {
    const int l = layers ? layers[i] : 0;
    if (layers && (l < 0 || l >= hg.nlayers)) continue;
    if (!layers && l > hg.nlayers) continue;
    const std::uint8_t* rec = hg.layers + l * 0x14;
    for (int f : {4, 0xC}) {  // the rigid specials, one per joint
      const std::uint8_t* list = hg.At(be32(rec + f));
      if (!list) continue;
      for (int j = 0; j < hg.njoints; ++j)
        if (const std::uint8_t* sp = hg.At(be32(list + j * 4))) {
          float m[4][4];
          NuMtxMul(m, joint[j], world);  // 8000EB44
          drawn |= draw_rigid(hg, sp, m);
        }
    }
    const std::uint8_t* s2 = hg.At(be32(rec + 8));
    const std::uint8_t* s4 = hg.At(be32(rec + 0x10));
    if (s2 || s4) {
      // 8000EB64: the palette (DAT_8040ACF0's per-frame buffer): inverse bind[i] x joint[i].
      std::vector<float> buf(std::size_t(hg.njoints) * 16);
      auto* pal = reinterpret_cast<float(*)[4][4]>(buf.data());
      for (int j = 0; j < hg.njoints; ++j) {
        float ib[4][4];
        read_nu(hg.inv_bind + j * 0x40, ib);
        NuMtxMul(pal[j], ib, joint[j]);
      }
      const float* mw = morph ? morph[i] : nullptr;
      // (The palette must outlive the frame's command run: the skinned copies are made now, from it.)
      if (s2) drawn |= draw_skinned(hg, s2, pal, world, mw);
      if (s4) drawn |= draw_skinned(hg, s4, pal, world, mw);
    }
  }
  return drawn;
}

}  // namespace lsw
