// nu2api nu3d/nuspecial.c (port). See nuspecial.hpp.
#include <cctype>
#include "nu2/nuspecial.hpp"

#include "lsw/port.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nustring.hpp"

#include <cstdio>
#include <cmath>
#include <cstring>

namespace lsw {

bool NuSpecialFind(NuGScn* scene, NuSpecial* sp, const char* name, int warn) {  // 80012D00
  *sp = NuSpecial{};
  if (!scene) return false;
  if (!scene->disp) {
    // (Scenes without a display scene keep 0x50-byte specials at +0x20 / +0x24: none on the disc.)
    stub_hit(0x80012D00, "special in a scene without a display scene");
    return false;
  }
  const int n = std::int32_t(be32(scene->disp + 0x6C));
  const std::uint8_t* inst = Rel(scene->disp + 0x70);
  for (int i = 0; i < n; ++i, inst += 0xD0) {
    if (NuStrICmp(name, reinterpret_cast<const char*>(Rel(inst + 0xB4))) == 0) {  // (80155DF4)
      sp->scene = scene;
      sp->inst = const_cast<std::uint8_t*>(inst);  // (the scene file is the port's own memory)
      return true;
    }
  }
  if (warn) std::fprintf(stderr, "[nuspecial] NuSpecialFind: Unable to find special <%s>\n", name);
  return false;
}

bool NuSpecialSame(const NuSpecial& a, const NuSpecial& b) { return a.inst && a.inst == b.inst; }  // 80013890

bool NuSpecialDrawnAtSamePlace(NuGScn* scene, NuSpecial& sp) {  // 8012A3F4 (the scene loop)
  if (!scene || !scene->disp || !sp.inst) return false;
  const float tol = 0.0f;  // DAT_804099C4
  const int n = std::int32_t(be32(scene->disp + 0x6C));
  std::uint8_t* inst = const_cast<std::uint8_t*>(Rel(scene->disp + 0x70));
  for (int i = 0; i < n; ++i, inst += 0xD0) {
    if (inst == sp.inst || !(be32(inst + 0xB8) & 2)) continue;
    bool near = true;
    for (int k = 0; k < 3 && near; ++k) near = std::fabs(bef32(inst + 0x70 + k * 4) - bef32(sp.inst + 0x70 + k * 4)) <= tol;
    if (near) {
      sp.inst = inst;
      return true;
    }
  }
  return false;
}

namespace {
bool holds_folded(const char* hay, const char* pat) {  // 80007CA8 (false for an empty haystack)
  for (; *hay; ++hay) {
    const char *a = hay, *b = pat;
    while (*b && *a && std::toupper(static_cast<unsigned char>(*a)) == std::toupper(static_cast<unsigned char>(*b))) ++a, ++b;
    if (!*b) return true;
  }
  return false;
}
}  // namespace

int NuSpecialFindMulti(NuGScn* scene, NuSpecial* out, const char* text, int max) {  // 80012E94
  if (!scene || !scene->disp) return 0;  // (no display scene: 0x50-byte specials, none on the disc)
  const int n = std::int32_t(be32(scene->disp + 0x6C));
  const std::uint8_t* inst = Rel(scene->disp + 0x70);
  int found = 0;
  for (int i = 0; i < n && found < max; ++i, inst += 0xD0) {
    if (!holds_folded(reinterpret_cast<const char*>(Rel(inst + 0xB4)), text)) continue;
    out[found].scene = scene;
    out[found].inst = const_cast<std::uint8_t*>(inst);
    ++found;
  }
  return found;
}

bool NuSpecialExists(const NuSpecial* sp) { return sp && sp->inst; }  // 800130F4

NuInstAnim* NuSpecialAnim(const NuSpecial& sp) {  // 8001384C (display-scene specials: instance +0xC4)
  if (!sp.inst || !sp.scene || !sp.scene->disp) return nullptr;
  const int i = int((sp.inst - Rel(sp.scene->disp + 0x70)) / 0xD0);
  return const_cast<NuInstAnim*>(NuGScnInstAnim(*sp.scene, i));
}

void NuSpecialBox(const NuSpecial& sp, float lo[3], float hi[3]) {  // 80013618 (display-scene specials)
  for (int k = 0; k < 3; ++k) lo[k] = bef32(sp.inst + 0x80 + k * 4), hi[k] = bef32(sp.inst + 0x90 + k * 4);
}

float NuSpecialRadius(const NuSpecial& sp) {  // 80013764 (display-scene specials: |+0xA0| + +0xAC)
  if (!sp.inst) return 0.0f;
  const float x = bef32(sp.inst + 0xA0), y = bef32(sp.inst + 0xA4), z = bef32(sp.inst + 0xA8);
  return std::sqrt(x * x + y * y + z * z) + bef32(sp.inst + 0xAC);
}

void NuSpecialMatrix(const NuSpecial& sp, float m[4][4]) {  // 800133FC
  if (!sp.inst) return;
  // +0xC4: the instance's animation record's matrix, else its own (+0x40).
  if (sp.scene && sp.scene->disp) {
    const int i = int((sp.inst - Rel(sp.scene->disp + 0x70)) / 0xD0);
    if (const NuInstAnim* a = NuGScnInstAnim(*sp.scene, i)) {
      std::memcpy(m, a->mtx, sizeof(float) * 16);
      return;
    }
  }
  for (int i = 0; i < 16; ++i) m[i / 4][i % 4] = bef32(sp.inst + 0x40 + i * 4);
}

const char* NuSpecialName(const NuSpecial& sp) {  // 80013580
  return sp.scene && sp.inst ? reinterpret_cast<const char*>(Rel(sp.inst + 0xB4)) : nullptr;
}

bool NuSpecialVisible(const NuSpecial& sp) {  // 800131B8
  return sp.scene && sp.inst && (be32(sp.inst + 0xB8) & 2) != 0;
}

void NuSpecialSetVisible(NuSpecial& sp, int visible) {  // 80013200
  if (!sp.inst) return;
  std::uint32_t f = be32(sp.inst + 0xB8);
  f = visible ? (f | 2) : (f & ~2u);
  sp.inst[0xB8] = std::uint8_t(f >> 24), sp.inst[0xB9] = std::uint8_t(f >> 16);
  sp.inst[0xBA] = std::uint8_t(f >> 8), sp.inst[0xBB] = std::uint8_t(f);
}

void NuSpecialBaseMatrix(const NuSpecial& sp, float m[4][4]) {  // 800133E4 (+ its first 0x40 bytes)
  if (!sp.inst) return;
  for (int i = 0; i < 16; ++i) m[i / 4][i % 4] = bef32(sp.inst + i * 4);
}

void NuSpecialSetMatrix(NuSpecial& sp, const float m[4][4]) {  // (a write through 800133FC's pointer)
  if (!sp.inst) return;
  for (int i = 0; i < 16; ++i) {
    std::uint32_t u;
    std::memcpy(&u, &m[i / 4][i % 4], 4);
    std::uint8_t* b = sp.inst + 0x40 + i * 4;
    b[0] = std::uint8_t(u >> 24), b[1] = std::uint8_t(u >> 16), b[2] = std::uint8_t(u >> 8), b[3] = std::uint8_t(u);
  }
}

void NuSpecialTranslation(const NuSpecial& sp, float p[3]) {  // 80013380
  p[0] = p[1] = p[2] = 0.0f;
  if (!sp.inst) return;
  if (const NuInstAnim* a = NuSpecialAnim(sp)) {  // (+0xC4)
    p[0] = a->mtx[3][0], p[1] = a->mtx[3][1], p[2] = a->mtx[3][2];
    return;
  }
  for (int k = 0; k < 3; ++k) {
    const std::uint8_t* b = sp.inst + 0x30 + k * 4;
    const std::uint32_t u = std::uint32_t(b[0]) << 24 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 8 | b[3];
    std::memcpy(&p[k], &u, 4);
  }
}

void NuSpecialSetTranslation(NuSpecial& sp, const float p[3]) {  // (a write through 80013380's pointer)
  if (!sp.inst) return;
  if (NuInstAnim* a = NuSpecialAnim(sp)) {  // (+0xC4)
    a->mtx[3][0] = p[0], a->mtx[3][1] = p[1], a->mtx[3][2] = p[2];
    return;
  }
  for (int k = 0; k < 3; ++k) {
    std::uint32_t u;
    std::memcpy(&u, &p[k], 4);
    std::uint8_t* b = sp.inst + 0x30 + k * 4;
    b[0] = std::uint8_t(u >> 24), b[1] = std::uint8_t(u >> 16), b[2] = std::uint8_t(u >> 8), b[3] = std::uint8_t(u);
  }
}

bool NuSpecialMoving(const NuSpecial& sp) {  // 800132C8
  return sp.scene && sp.inst && (be32(sp.inst + 0xB8) & 0x80);
}

void NuSpecialSetMoving(NuSpecial& sp, int moving) {  // 80013268
  if (!sp.scene || !sp.inst) return;
  if (moving) sp.inst[0xBB] |= 0x80;
  else sp.inst[0xBB] &= 0x7F;
}

int NuSpecialPlatform(const NuSpecial& sp) {  // 800135B0
  return sp.inst ? static_cast<std::int32_t>(be32(sp.inst + 0xC0)) : -1;
}

int NuSpecialDraw(const NuSpecial& sp, const float m[4][4]) {  // 80013070 (display scenes: 800119C8)
  if (!sp.scene || !sp.inst) return 0;
  return NuDlDrawInstance(*sp.scene, sp.inst, m);
}

void NuSpecialDrawAlpha(float alpha, const NuSpecial& sp, const float m[4][4]) {  // 800272A0
  if (!sp.scene || !sp.inst) return;
  if (alpha >= 1.0f) {  // DAT_801915C8
    NuDlDrawInstance(*sp.scene, sp.inst, m);
    return;
  }
  NuDlSetInstanceAlpha(alpha, 1);
  NuDlDrawInstance(*sp.scene, sp.inst, m);
  NuDlSetInstanceAlpha(0.0f, 0);  // (80013184(DAT_801915CC = 0.0, 0))
}

}  // namespace lsw
