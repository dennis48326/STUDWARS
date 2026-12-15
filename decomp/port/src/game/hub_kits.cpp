// lego: the hub's minikit displays (800E12F8 / 800E1564 / 800E1850). See hub_kits.hpp.
#include "game/hub_kits.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>

#include "game/apisave.hpp"
#include "game/force.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/terrain.hpp"
#include "nu2/numath.hpp"

namespace lsw {

namespace {

HubKitGroup g_groups[kHubKitAreas];  // world +0x21C
float g_trophy_pos[kHubKitAreas][3];  // 803FFD24
float g_trophy_mtx[kHubKitAreas][4][4];  // 802E1074
int g_angle[4][kHubKitAreas];  // 802E15F4 / 16A4 / 1754 / 1804
int g_speed[4][kHubKitAreas];  // 802E164C / 16FC / 17AC / 185C

bool trace() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_HUB_KITS") != nullptr;
  return t;
}

const char* area_name(int a) {  // area record +0x14 (area 0x14: "mini_runner", 801A5974)
  if (a == 0x14) return "mini_runner";
  const std::uint32_t p = gc::load<std::uint32_t>(0x801DC074u + std::uint32_t(a) * 0x68u + 0x14u);
  return p ? reinterpret_cast<const char*>(gc::host(p, 1)) : nullptr;
}
int area_count(int a) {  // +0x33 (area 0x14: 0x11)
  return a == 0x14 ? 0x11 : gc::load<std::uint8_t>(0x801DC074u + std::uint32_t(a) * 0x68u + 0x33u);
}
int trophy_index(int a) {  // +0x38 (area 0x14: 0x113)
  return a == 0x14 ? 0x113 : gc::load<std::int16_t>(0x801DC074u + std::uint32_t(a) * 0x68u + 0x38u);
}
int found(int a) {  // 803E03AC + a x 8 (area 0x14: the gold bricks 803E029A)
  return a == 0x14 ? g_progress[2] : g_progress[0x114 + a * 8];
}

}  // namespace

void HubKitsLoad(const LevelWorld& w) {
  static const char* const kSide[6] = {"NegX", "PosX", "NegY", "PosY", "NegZ", "PosZ"};  // 801E17A0
  int total = 0, groups = 0;
  for (int a = 0; a < kHubKitAreas; ++a) {
    HubKitGroup& g = g_groups[a];
    g = HubKitGroup{};
    const char* name = area_name(a);
    const int n = area_count(a);
    if (n == 0 || !name) continue;
    g.present = true;
    g.area = a;
    g.pieces.resize(std::size_t(n));
    ++groups;
    for (int i = 0; i < n; ++i) {
      HubKitPiece& p = g.pieces[std::size_t(i)];
      char buf[128];
      for (int s = 0; s < 6; ++s) {
        std::snprintf(buf, sizeof buf, "%s_%s_%.2i", name, kSide[s], i + 1);  // 801A5980
        if (!NuSpecialFind(w.scene.get(), &p.sp, buf, 0)) continue;  // 80012D00 (warn 1: its debug message, quiet here)
        NuSpecialMatrix(p.sp, p.mtx);  // 800133FC
        p.side = std::uint8_t(s);
        ++total;
        if (trace() && i == 0) std::fprintf(stderr, "[hub kits] area %d piece 1 %s: (%.2f %.2f %.2f)\n", a, buf, p.mtx[3][0], p.mtx[3][1], p.mtx[3][2]);
        break;
      }
    }
  }
  if (trace()) std::fprintf(stderr, "[hub kits] %d groups, %d pieces found\n", groups, total);
}

void HubKitsStart(LevelWorld& w) {
  for (int a = 0; a < kHubKitAreas; ++a) {
    g_trophy_pos[a][1] = 2000000.0f;  // DAT_801A598C
    const int idx = trophy_index(a);
    if (idx != -1 && 0 <= idx && idx < LevelWorld::kSpecials && NuSpecialExists(&w.specials[idx])) {
      NuSpecial& sp = w.specials[idx];
      NuSpecialTranslation(sp, g_trophy_pos[a]);  // 80013380
      g_trophy_pos[a][1] = TerrainFloor(g_trophy_pos[a]);  // 8005A470(0, 5, p, -1)
      NuSpecialMatrix(sp, g_trophy_mtx[a]);  // 800133FC
    }
    for (int k = 0; k < 4; ++k) g_angle[k][a] = int(GameRand());
    for (int k = 0; k < 4; ++k)
      g_speed[k][a] = int(float(GameRand()) * 1.5259022e-05f * 5461.0f + 5461.0f);  // DAT_801A59A0 / A4
    if (trace() && idx != -1)
      std::fprintf(stderr, "[hub kits] area %d trophy %d (%s) at (%.2f %.2f %.2f)\n", a, idx,
                   (0 <= idx && idx < LevelWorld::kSpecials && NuSpecialExists(&w.specials[idx])) ? "loaded" : "none",
                   g_trophy_pos[a][0], g_trophy_pos[a][1], g_trophy_pos[a][2]);
  }
}

void HubKitsUpdate(LevelWorld& w, float dt) {
  static int last[kHubKitAreas];
  static bool first = true;
  if (first) {
    for (int& v : last) v = -1;
    first = false;
  }
  for (int a = 0; a < kHubKitAreas; ++a) {
    HubKitGroup& g = g_groups[a];
    if (!g.present) continue;
    const int count = int(g.pieces.size());
    const int n = found(a) < count ? found(a) : count;
    for (int i = 0; i < count; ++i) {
      HubKitPiece& p = g.pieces[std::size_t(i)];
      const bool exists = NuSpecialExists(&p.sp);  // 800130F4
      if (exists) NuSpecialSetVisible(p.sp, 0);    // 80013200(p, 0)
      p.shown = (i < n && exists) ? 1 : 0;
    }
    for (int k = 0; k < 4; ++k) g_angle[k][a] = int(float(g_speed[k][a]) * dt + float(g_angle[k][a]));
    const int idx = trophy_index(a);
    if (idx != -1 && 0 <= idx && idx < LevelWorld::kSpecials && NuSpecialExists(&w.specials[idx])) {
      float m[4][4];
      std::memcpy(m, g_trophy_mtx[a], sizeof m);
      const int turn = int(NuSin(std::uint32_t(g_angle[1][a])) * 910.0f);  // DAT_801A59B8
      // 8000E498: about y: row 2 = s row 0 + c row 2, row 0 = c row 0 - s row 2.
      const double c = NuCos(std::uint32_t(turn)), s = NuSin(std::uint32_t(turn));
      for (int k = 0; k < 3; ++k) {
        const float r0 = m[0][k], r2 = m[2][k];
        m[2][k] = float(s * r0 + double(float(c * r2)));
        m[0][k] = float(c * r0 - double(float(s * r2)));
      }
      NuSpecialSetMatrix(w.specials[idx], m);  // 80013454
      NuSpecialSetVisible(w.specials[idx], n != 0 ? 1 : 0);  // 80013200
    }
    if (trace() && n != last[a]) {
      std::fprintf(stderr, "[hub kits] area %d: %d of %d pieces shown\n", a, n, count);
      last[a] = n;
    }
  }
}

void HubKitsDraw() {
  int drawn = 0;
  for (int a = 0; a < kHubKitAreas; ++a) {
    HubKitGroup& g = g_groups[a];
    if (!g.present) continue;
    const double sx = NuSin(std::uint32_t(g_angle[0][a])), sy = NuSin(std::uint32_t(g_angle[1][a])),
                 sz = NuSin(std::uint32_t(g_angle[2][a]));
    for (HubKitPiece& p : g.pieces) {
      if (!NuSpecialExists(&p.sp) || !p.shown) continue;  // 800130F4, +0x66
      float m[4][4];
      std::memcpy(m, p.mtx, sizeof m);
      NuMtxRotateX(m, std::uint32_t(int(sx * 910.0) & 0xFFFF));  // 8000E250 (DAT_801A59BC)
      NuMtxRotateZ(m, std::uint32_t(int(sz * 910.0) & 0xFFFF));  // 8000E540
      NuMtxRotateY(m, std::uint32_t(int(sy * 910.0) & 0xFFFF));  // 8000E3C0
      m[3][0] += g_trophy_pos[a][0];
      m[3][1] += float(NuSin(std::uint32_t(g_angle[3][a])) * 0.05f + double(g_trophy_pos[a][1] + 0.5f));  // DAT_801A59C4 / C0
      m[3][2] += g_trophy_pos[a][2];
      drawn += NuSpecialDraw(p.sp, m);  // 80013070
    }
  }
  static int last = -1;
  if (trace() && drawn != last) {
    std::fprintf(stderr, "[hub kits] draw: %d pieces in view\n", drawn);
    last = drawn;
  }
}

const HubKitGroup& HubKitGroupOf(int area) { return g_groups[area]; }
const float* HubKitTrophyPos(int area) { return g_trophy_pos[area]; }
const float (*HubKitTrophyMatrix(int area))[4] { return g_trophy_mtx[area]; }
int HubKitAngle(int area, int k) { return g_angle[k][area]; }

}  // namespace lsw
