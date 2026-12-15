// The AI's movement over the level's paths (gameapi ai/aisys/aisys.c): the destination (8008F45C), the route
// along the path graph (8008EAC4 -> 8008CF0C), which link the creature is on (8008A04C / 80089440 / 8008B204)
// and the point it walks to (8008794C's end). Part 38.
#pragma once

#include <cstdint>

namespace lsw {

struct AiSys;
struct AiPath;
struct NuSpecial;
struct Creature;

// 8008F57C(rec, path): the record's path (+0x10C); +0x110..+0x120 zeroed, +0xA0 = -1, the set +0x16A = 0xFF,
// +0x16B = 0, the set mask +0x168 (sets whose +0x18 / +0x1C words hit the creature's +0x348 / +0x34C: 0 outside
// free play, so the sets are never used).
void AIRecSetPath(Creature& c, int path);
// 8012A3F4 (DAT_80408D4C): a special no longer drawn replaced by a drawn equivalent; false when none.
bool AISpecialEquivalent(NuSpecial& sp);
// 8008B204(rec, pos, link, dir): the link the creature is on and its place along it (+0x11C, across +0x120).
void AIRecSetLink(Creature& c, const float* pos, int link, unsigned dir);
// 8008F660(rec): the next path set (from +0x40B) the creature (+0x408) and its link (+0x16) share -> +0x40A / +0x40B.
void AIPickPathSet(Creature& c);
// 8008F45C(dist, radius, rec, pos, path ref, mode): the destination (+0x170), its path ref (+0x184..+0x198: path,
// link, byte, word, t, word), dist (+0x17C), radius (+0x180) and the mode (+0x1A0 bits 29-31; 5 -> 1).
// ref: {path, link, x28, x2c, x30, x34} as a locator's +0x20.. or a spawn record's +0x40.. (null: kept).
struct AiPathRef {
  int path = -1, link = -1;
  std::uint32_t x28 = 0;
  float x2c = 0.0f, x30 = 0.0f, x34 = 0.0f;
};
void AISetDestination(float dist, float radius, Creature& c, const float* pos, const AiPathRef* ref, int mode);
// 8008794C's path and movement parts for one creature (after the script tick): dt, the level flag 0x20 (3D
// distances when set).
void AIMoveUpdate(float dt, AiSys& s, Creature& c, bool flag20);
// 8008794C's first part (before the script): the link tracking (8008A04C) or +0x124 = the position.
void AIMoveTrack(AiSys& s, Creature& c, float dt);
// 800D3814's floor centre (+0x3A0): the next frame's x / z, the collision centre's y less AI +0x738, then the floor.
void AIFloorCentre(Creature& c, float dt);
// Path runtime bits (+0x18 specials seen, +0x58 nodes reached) and the nodes' distance caches, cleared at load.
void AIPathsReset(AiSys& s);
// 8008A04C(aisys, c, rec, n, grounded): which link the creature is on.
void AITrackLinks(AiSys& s, Creature& c, int n, int grounded);
// 8008B4D8(aisys, p, ref, 0, 0xFF) on a cleared locator ref: the current path's first link (from node 0) holding the
// point; true with the ref set (link, +0x28 0, +0x30 / +0x34) and flags (the ref's +0x2C) |= 0x8000.
bool AILocatorTrack(AiSys& s, const float pt[3], AiPathRef& ref, std::uint32_t& flags, int limit = 0xFF);
// 8008A370 (the route's distance between two nodes; 3.4e38 none). set 0xFF, mask the links skipped.
float AIPathNodeDistance(AiPath& p, int a, int b, int set, unsigned mask);

}  // namespace lsw
