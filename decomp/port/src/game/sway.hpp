// Two library object tables updated with the players' centres (800434C8 / 80043128) and drawn after the level
// scene (80043D8C / 80043328). Nothing in this build fills them: their headers are only ever cleared (80043F1C /
// 80043050 from 800CA018), and no code or data forms a pointer into them otherwise. So the updates only advance
// their noise counters and the scans find no group.
//
// - 80348080: 256 groups of 0x40 bytes (+0 used, +2 player push on, +4/+8 the draw's matrix words, +0xC the items,
//   +0x10..+0x18 the centre, +0x1C on, +0x1D near the eye, +0x1E items, +0x20 eye radius^2, +0x24 / +0x28 the push
//   ranges, +0x30 / +0x34 the draw's near / far radii); items 0x40 bytes (+0x10 / +0x18 sway x / z, +0x14 bend,
//   +0x2C damping, +0x30 position, +0x3C height). 800434C8 bends them with three sine counters (+0x1F5 / +0x85 /
//   +0x179 a frame) and pushes them away from the nearest player.
// - 80347074: 64 groups of 0x40 bytes whose items (+0x14, 0x40 bytes) get a terrain object (80059EA4 / 8005A6F4)
//   while a player is within the range DAT_80193D68 and lose it (8005A160) after.
#pragma once

namespace lsw {

void SwayReset();                              // 80043F1C + 80043050 (800CA018)
void SwayUpdate(const float* const centres[8]);  // 800434C8 + 80043128 (8009FB78, the players' +0x90 centres)
void SwayDraw();                               // 80043D8C + 80043328 (8009EB80 / 8011E1EC, after the scene)

}  // namespace lsw
