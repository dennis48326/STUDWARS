// gameapi camera/socksys/socksys.c (80095BA0 .. 8009C2A4): the level's camera "socks", the spline tubes
// the player camera follows (sock_cam_NN, sock_a_NN .. sock_trackin_NN in the level scene, tuned by the
// config text's "sock_start N ... sock_end" blocks).
//
// The functions are the decompile compiled over emulated console memory (gcmem.hpp, socksys_dec.inc);
// these are the port's entry points (the world's +0x2DC is kept here).
#pragma once

#include <cstdint>

namespace lsw {

struct LevelWorld;

// 800CAEC0's socks part: 80095BA0(&mem, &end, scene) when !(level flags & 0x5000) (-> world +0x2DC).
void SocksBuild(const LevelWorld& w);
// ... after ConfigureLevel: 80098D48(socks, 803ED4E0, 801DEC3C, &mem, &end, scene) when the config text
// isn't empty, then 80096824(socks, &mem, &end).
void SocksConfigure(const LevelWorld& w);
void SocksFree();
// The console address of world +0x2DC (0: none).
std::uint32_t SocksWorld();

// 800D197C's per-player tracking, after its move (800A76AC): 80098190(socks, pos, (char)rec[1],
// (short)rec[2], rec) on the player's 0x38-byte sock record (creature +0x600), then 80098858(ai) on the
// AI's +0x14C (two angles); returns the sock's current_speed (sock +0x6C -> AI +0x730), 0 none.
struct SockTrack {
  std::uint32_t rec = 0;     // console: creature +0x600 (0x38 bytes)
  std::uint32_t angles = 0;  // console: AI +0x14C (2 ushorts)
};
SockTrack& SockTrackOf(int player);  // (allocated on first use; reset by SocksBuild)
float SocksTrack(int player, const float pos[3]);
// 80098190(socks, pos, -1, -1, rec) on a fresh record (as 800AAC04 does for the players' centre): the record's
// sock byte (+1), 0xFF none; 0xFF too without socks (the original always has them: not in the original).
// rec (optional): the record's 0x38 bytes (+1 sock, +0x2A the index 80098190 ends on, +0x2C a float of the matched
// point), big-endian.
int SocksAt(const float pos[3], std::uint8_t* rec = nullptr);
// Without socks (or for a non-player): +0x601 = 0xFF, +0x602 = 0xFFFF.
void SocksUntrack(int player);
// The track key of a creature: its player slot (0 / 1), else 2 + its index (800D197C tracks any creature with +0xF24
// 0x4000; each has its own +0x600 record).
int SockKeyOf(int player, int index);
// 8009CB2C: the distance along the socks of a track's record (DAT_8019E4F4 for none).
float SocksDistance(int key);
// 800984DC(dist, ..): the point dist further along the socks from a track's record (the record's own point without one).
void SocksAhead(int key, float dist, float out[3]);
// A track's record point (+8, creature +0x608) and its yaw (+0x26, creature +0x626); false without a record.
bool SocksRecordPoint(int key, float out[3], int* yaw);
// The player's sock (record +1; -1 none or no record) and a sock's console address (world +0x2DC's array + s x 0x104;
// 0 without socks).
int SocksPlayerSock(int player);
// The player's sock record +0x2C (creature +0x62C: the float 80098190 matched along the sock; 0 without a record).
float SocksPlayerPlace(int player);
std::uint32_t SocksEntry(int sock);
// 8009C2A4(socks, rec, out, step, mode): the frame of a sock record's place (rec +1 the sock, +2 the point, +4 the
// fraction) from the sock's four splines: at points step apart around it the axes across ((B - A) + (C - D)) and
// along ((B - C) + (A - D)), made orthonormal (up = across x along), as quaternions; by mode: 1 rows lerped frame 1 -> 2,
// 2 quaternion lerp (8000BCB0), 3 slerp (8000BAFC), 4 cubic (8000B5F4), 5 Hermite (8000B8CC; the only one used: the
// callers' DAT_80409790 / 80409B00 are 5, never written), into out's rows (8000B518); others frame 1. Also the widths
// +0x98 / +0x9C (+0x84 / +0x88 with flag 0x800).
void SockFrame(std::uint32_t rec, float out[4][4], int step, int mode);
// 8009CB88 / 8009CBC4 (world +0x2DC, s): sock s (0..31) on (+0x64 & ~0x200) or off (| 0x200; 80098190 skips it).
void SocksEnable(int sock, bool on);
// 8011AA7C..8011ABBC ("playtype=..." in the config): every sock's +0x68 (all 32 slots of 0x104) = type.
void SocksSetPlaytype(int type);
// 8011ADF4 / 8011AE5C / 8011AEC4 loops: every sock record (0x20, 0x104 apart) +0xF0 + field x 4 = v (no socks: nothing).
void SocksSetBurnout(int field, float v);
// The level keywords' copies into every sock record (0x20 x 0x104): +0x6C current_speed= (8011AA30), +0x8C
// campos_seek= (8011AC30), +0x90 camang_seek= (8011AC98). Nothing without socks (world +0x2DC).
void SocksSetField(std::uint32_t off, float v);

// 800AD4C4 mode 1's call: 8009AFE0(socks, pos, changed, positions, looks, count, rec, &eye, &at, &blend,
// &pos_seek, &ang_seek, &shake, &out) with console addresses: pos = camera record +0xDC, rec = its +0x80
// sock record, positions / looks = count x 3 floats; out = a block of eye (+0x00), at (+0x0C), blend (+0x18),
// pos_seek (+0x1C), ang_seek (+0x20), shake (+0x24), out (+0x28, 3 floats), read and written in place.
int SocksCamera(std::uint32_t pos, int changed, std::uint32_t positions, std::uint32_t looks, int count,
                std::uint32_t rec, std::uint32_t out);

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void SocksWorldSwitch(int from, int to);
}  // namespace lsw
