// nu2api nu3d/nuportal_gen.c and the scene's portal set (TROP block, ngc/nugscn.c 8013F7A0) (port).
// A scene's portal set divides it into rooms (convex: a list of planes, the inside where every plane's
// n.p + d <= 0) joined by portals (a plane and the rooms on either side). The original converts the
// file's indices to pointers at load; the port keeps the file's indices and its big-endian bytes.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace tot {

struct NuDlCamera;  // nudlist.hpp

// A frustum of the portal walk (8012FF68: 0xA0 bytes + its planes, on the stack LSW1 8020D900..LSW1 8020E8F4). The
// planes face inward: a point is inside where n.p + d >= 0. (The original also keeps up to 8 planes
// transposed at +0x00..+0x7F, 80130B8C, for code not ported; the port reads the planes.)
struct NuPortalFrustum {
  std::vector<std::array<float, 4>> planes;  // +0x80 -> {n, d}; +0x9C the count
  float mn[3] = {}, mx[3] = {};              // +0x84 / +0x90: its screen box (x / y in -1..1)
  int room = -1;                             // +0x9E: the room it looks into (-2: the camera's whole view)
};

// The walk's results kept in the scene record (+0xB8 .. +0xFC) and the room records (+0x10 bit 0x20000000).
struct NuPortalView {
  std::vector<NuPortalFrustum> frusta;  // +0xB8 (16 pointers), +0xF8 the count: every frustum the walk made
  int camera_room = -1;                 // +0xFC
  std::vector<std::uint8_t> seen;       // per room: +0x10 bit 0x20000000 (seen by the last walk that ran)
};

struct NuPortalSet {           // scene +0x88 .. +0xB4 (the scene's +0x1C8 points at it)
  int portal_count = 0;        // +0x88
  int room_count = 0;          // +0x90
  int list_a_count = 0;        // +0x98: shorts (+0x9C)
  int plane_count = 0;         // +0xA0: planes of 16 bytes (+0xA4)
  int vert_count = 0;          // +0xA8: points of 12 bytes (+0xAC)
  int list_b_count = 0;        // +0xB0: shorts (+0xB4): the rooms' portal lists
  const std::uint8_t* list_a = nullptr;
  const std::uint8_t* planes = nullptr;
  const std::uint8_t* list_b = nullptr;
  const std::uint8_t* verts = nullptr;
  // Rooms (0x18 bytes, +0x94): +0x00 list_a index (the room's items, scene bounds indices), +0x04 first
  // plane, +0x08 first portal (list_b), +0x0C items (short), +0x0E plane count (byte), +0x0F portal count
  // (byte), +0x10 int (bit 0x20000000: seen, kept in view.seen), +0x14 byte (rank: which of two overlapping
  // rooms wins; the walk's back-facing test).
  const std::uint8_t* rooms = nullptr;
  // Portals (0x20 bytes, +0x8C): +0x00 plane {n, d}, +0x10 first point (verts), +0x14 point count (short),
  // +0x16 / +0x18 the rooms on the plane's back / front.
  const std::uint8_t* portals = nullptr;
  NuPortalView view;  // (the scene record's +0xB8 .. +0xFC)
};

// 8013F7A0: the TROP block (fh at its data) into ps.
struct NuMemFile;
void NuPortalSetRead(NuMemFile& fh, NuPortalSet& ps);

// 80130664: the room holding point p, -1 when none (or two rooms that share no portal). In two rooms
// at once: the side of their shared portal's plane.
int NuPortalRoomOfPoint(const NuPortalSet& ps, const float p[3]);

// The scene's item bounds (+0x184 count, +0x188 spheres {x, y, z, r}, +0x18C boxes {min, pad, max, pad})
// and the display scene's always-seen item bits (PSID +0x88).
struct NuPortalItems {
  int count = 0;
  const std::uint8_t* spheres = nullptr;
  const std::uint8_t* boxes = nullptr;
  const std::uint8_t* always = nullptr;
};

// 80131DD0 + 80131A88: the portal walk from the camera (cam: the frame camera, 8012F044 / 8012F038). With
// portals, rooms and items: the item bits cleared, the camera's room found (+0xFC); none: 0. Else every
// room reached through the portals in view is marked seen (its frustum narrowed portal by portal) and its
// items in their room's frustum get their bit (8015005C; the camera's room: all, 80150230); 1.
int NuPortalWalk(NuPortalSet& ps, const NuPortalItems& items, const NuDlCamera& cam);
// 80150298: every item bit set (the walk switched off, DAT_80407C94 = 0; TOT_NO_PORTALS).
void NuPortalAllItems();
// The item bits (DAT_LSW1 80340588, 0x271 bytes; the scene's +0x1CC points at them): item i seen by the last walk.
bool NuPortalItemSeen(int item);
// TOT_NO_PORTALS=1 (not in the original): DAT_80407C94 = 0 (no walk, every item and room taken as seen).
bool NuPortalsOff();
// (PC aid, not in the original: the scene viewer turns the portal culling off while its eye is in no room.)
void NuPortalsSetOff(bool off);

// 80131E04(r, scene, c, room): the sphere (c, r) of an object in room against the last walk: 1 with no
// portals or in the camera's room; else the result of the first of the walk's frusta into that room the
// sphere touches (80130974: 1 inside, 2 partly), 0 when none.
int NuPortalSphereVisible(const NuPortalSet& ps, float r, const float c[3], int room);

}  // namespace tot
