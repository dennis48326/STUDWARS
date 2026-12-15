// lego: the hub's (Map_E, world area 0x15) minikit displays: per area its minikit pieces and its trophy model.
//
// 800E12F8 (the world load, area 0x15, after 80105884): world +0x21C = 0x16 group pointers (0x58 bytes); an area with
// a name (area record 801DC074 + a x 0x68: +0x14; area 0x14 "mini_runner") and a minikit count (+0x33; area 0x14 0x11)
// gets a group {scene +0 (world +0x1C0), pieces +4, count +8, area +9} of count pieces (0x68 bytes, zeroed): piece i
// (1-based) = the first of "<name>_<side>_%.2i" by side NegX, PosX, NegY, PosY, NegZ, PosZ (801E17A0) found in the
// level scene (80012D00 with the warning), its matrix (+0x0C, 800133FC) and side (+0x64); none found: left empty.
// 800E1564 (from the Map_E start 800C7DB4): per area the trophy (world special +0x38 of the area record; area 0x14
// 0x113) when loaded (+0x774): its position (80013380) on the floor (8005A470(0, 5, p, -1); none: y 2000000) into
// 803FFD24 and its matrix (800133FC) into 802E1074; then four angles 802E15F4 / 16A4 / 1754 / 1804 = 800B9ED4 and
// their speeds 802E164C / 16FC / 17AC / 185C = 800B9ED4 x 1/65535 x 5461 + 5461 (DAT_801A59A0 / A4), in that order.
// 800E1850 (Map_E's update, every frame): per group n = min(count, the area's minikits found (803E03AC + a x 8; area
// 0x14 the gold bricks 803E029A)); each piece that exists hidden from the scene (80013200(p, 0)), +0x66 = 1 for the
// first n (the draw 800E1D0C draws those); the four angles += speed x dt (ints); the trophy (when loaded): its start
// matrix turned about y (8000E498) by sin(angle 16A4) x 910 (DAT_801A59B8), written (80013454) and shown when n > 0.
// (A leftover 8000B2C4(mode time, n x 0.5 + 2) has no effect.)
#pragma once

#include <cstdint>
#include <vector>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct LevelWorld;

constexpr int kHubKitAreas = 0x16;

struct HubKitPiece {      // 0x68 bytes
  NuSpecial sp;           // +0x00
  float mtx[4][4] = {};   // +0x0C (800133FC at the load)
  std::uint8_t side = 0;  // +0x64
  std::uint8_t shown = 0; // +0x66 (800E1850: drawn by 800E1D0C)
};
struct HubKitGroup {
  bool present = false;   // (world +0x21C[a] != 0)
  int area = -1;          // +0x09
  std::vector<HubKitPiece> pieces;  // +0x04, count +0x08
};

void HubKitsLoad(const LevelWorld& w);  // 800E12F8
void HubKitsStart(LevelWorld& w);       // 800E1564
void HubKitsUpdate(LevelWorld& w, float dt);  // 800E1850
// 800E1D0C (Map_E's level draw, after the shop's 8014BCCC): per group, every piece that exists and is shown (+0x66):
// its matrix turned (8000E250 / 8000E540 / 8000E3C0) about x, z, y by sin(angle 15F4 / 1754 / 16A4) x 910
// (DAT_801A59BC; & 0xFFFF), its translation + the trophy's position (803FFD24) with y + 0.5 + sin(angle 1804) x 0.05
// (DAT_801A59C0 / C4), drawn there (80013070).
void HubKitsDraw();
const HubKitGroup& HubKitGroupOf(int area);
const float* HubKitTrophyPos(int area);          // 803FFD24 + a x 0xC
const float (*HubKitTrophyMatrix(int area))[4];  // 802E1074 + a x 0x40
int HubKitAngle(int area, int k);                // k 0..3: 802E15F4 / 16A4 / 1754 / 1804

}  // namespace lsw
