// nu2api nu3d/ngc/nurndr.c (port, part): the frame's render begin and its scratch pools.
//
// 8013EA48 (and its twin 8013EAA4, called from 80182380) begins a frame's rendering and always returns 1:
//   DAT_8040A33C = 0         the frame's clear flags (8013EB20 stores them, 8013CD0C files them with the frame)
//   DAT_80407D80 = 0xF00     the blend-shape deformer block pool (0xF00 bytes at LSW1 802198A4, taken from the top)
//   DAT_80407D84 = 0x800     the deformer weight pool (0x800 words at LSW1 8021D8A4, taken from the top)
//   LSW1 8021A7A4: 0x400 bytes cleared (no code reads it by that address: find_refs shows only these two clears).
// 8013E918(n): a block of n x 4 + 0x18 bytes from the first pool, cleared; null with "No free blend shape deformer
// weights" (nuerror, ngc_obj line 0x466) when it runs out. 8013ED78(n): n words from the second pool, not cleared; its
// test reads the FIRST pool's count (DAT_80407D80), so running out of words is never reported (kept).
// Their users are the cut characters' morph targets (8012B54C / 8012B6D0, not ported yet).
// 8013EB20(flags, colour) stores the frame's clear: DAT_8040A33C = flags (0xB00 / 0xE00 / 0xF00 / 0x300 by caller),
// DAT_8040A340 = colour (0, or 0x80808080 in NuInitHardware). The float its callers pass in f1 is not read.
// 8013EB50 calls it with the same registers (the "two-colour" branch of 80003D6C / 80003E70 / 800F26CC, taken
// when DAT_8040A628 != DAT_8040A62C: LSW1 800B594C writes both through its pointer argument; they differ on Factory_G
// and the status screen).
// 8013CD0C (and its twin LSW1 800275E0, called from 80003E70 and the debris draw 80182380) ends a render: the viewport
// flush 80121080 (NuDlFlushViewport: the queued sort ranges become a layer, -1 when none), then one frame record
// filed at DAT_80407DE4 (then + 1): clear flags LSW1 8021F8A4[i], colour LSW1 8021F8E4[i], layer LSW1 8021F924[i], post flag
// LSW1 8021F964[i] = DAT_80407DD8 (set only by LSW1 80027C00: then DAT_80407DD8 = 0). No bound test: 16 entries each array.
// The swap 8013CE34 walks the records in order: a non-zero clear different from the last one is done
// (8014E1E4(flags, colour) + 80148944 / 80147E50 / 8014FD90), a layer >= 0 runs (8012430C), the post flag runs
// LSW1 8002E4D8; then DAT_80407DE4 = 0.
// PORT: the port runs the display lists in its scene view (platform/scene_view.cpp), not by record, so the records
// are filed at the original's points (frame order kept) with the layer -1 where the port flushes elsewhere;
// the debris passes flush at their own point and file their layer. The clears (8014E1E4) are drawn when set
// (NuRndrClear), with the walk's rule; NuRndrSwap (frame_boundary) runs the post flags and resets the count.
// 8014E1E4's colour: GXSetChanMatColor of (c & 0x7F) << 1, (c >> 8 & 0x7F) << 1, (c >> 16 & 0x7F) << 1, alpha 0x3F,
// so the 0x80 bytes the game passes (0x80808080, 0x80000000) clear to black.
#pragma once
#include <cstdint>

namespace tot {

int NuRndrBegin();                          // 8013EA48 / 8013EAA4
std::uint32_t NuRndrClearFlags();           // DAT_8040A33C
std::uint32_t NuRndrClearColour();          // DAT_8040A340
void NuRndrClear(std::uint32_t flags, std::uint32_t colour);  // 8013EB20 (and 8013EB50)
struct NuRndrRecord {
  std::uint32_t flags = 0, colour = 0;  // LSW1 8021F8A4 / LSW1 8021F8E4
  int layer = -1;                       // LSW1 8021F924
  std::uint32_t post = 0;               // LSW1 8021F964
};
// (Port.) While on, a clear that passes the walk's rule is held and run at the start of the layer its record's end
// files (a layer of its own when the record has none): for a record whose layer is built after earlier layers
// (the main frame's depth clear before the 2D pass's items).
void NuRndrDeferClears(bool on);
// 8014E1E4(flags, colour) called directly (the movie player 801645F8, colour only 0x100 black, every frame before
// its picture): the clear quad alone, without the walk's state reset 80148944 after it. Nothing in headless runs.
void NuRndrClearQuad(std::uint32_t flags, std::uint32_t colour);
int NuRndrEnd(int layer = -1);          // 8013CD0C / LSW1 800275E0 (layer = 80121080's result; returns the record index)
int NuRndrRecordCount();                // DAT_80407DE4
const NuRndrRecord& NuRndrRecordAt(int i);
void NuRndrSwap();                      // 8013CE34's record walk (port: LSW1 8002E4D8 for post records, the count reset)
void NuRndrSetPost();                   // LSW1 80027C00: DAT_80407DD8 = 1 (the next record's post flag)
// (Port: the swap's walk runs the layers and the post in record order. The layer of the last record with one at
// or before the first post record: the post runs after it (-1: before every layer; -2: no post record.)
int NuRndrPostAfterLayer();
void* NuRndrDeformerBlock(int n);           // 8013E918
float* NuRndrDeformerWeights(int n);        // 8013ED78
float NuRndrDeformerWeight(const float* block, int i);  // a block's weight i (block + 0x18 + i x 4)

}  // namespace tot
