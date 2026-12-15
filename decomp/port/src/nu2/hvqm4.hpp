// nu2api nufmv/ngc: the HVQM4 1.5 decoder (Hudson's video codec, linked into the DOL at 8018392C .. 8018A110) and the
// audio decoders the player calls (801897DC). Port of the library as the DOL has it; see nufmv.hpp for the player.
//
// Video (decoder context: the player's +0x48, 0xC bytes: +0 the state, +4 / +6 width / height, +8 / +9 the chroma
// sampling; the state is one allocation of 8018879C's size):
//   80188758 -> 8018432C  the constant tables (clip 8030F168, 8030F368, 8030F3A8)
//   80188778              width / height / sampling from the file header (+0x34)
//   80188810              the three planes (8018468C), the trees' and readers' pointers, the block maps' borders
//   80188C74              an I frame (16 bit streams; trees A..D; types 80184AD8, DC 80184D9C, the DC window
//                         80184F88, the blocks 80186004)
//   80189184 = 801891A8   a P or B frame (19 streams; trees A..F; macroblocks 8018831C)
// Every block is 4 x 4: a smooth gradient from its DC and its neighbours (8018532C), flat (type 8), 16 raw bytes
// (type 6), or vector-quantised: n basis blocks from the DC window (I) or the luma reference (P/B) (801854C4 /
// 80186D18). P / B macroblocks (8 x 8 luma) are intra, or motion-compensated from one reference at half-pel
// precision (8018626C / 80186308 / 801864A4 / 80186650) with an optional VQ residual.
//
// Audio (801897DC(state, record, samples, data, part, out)): the state is the file header's 8 bytes at +0x3C
// {channels, bits, format (0x80: halved count), ?, rate} with the ADPCM predictors after it; format 0 = Hudson
// ADPCM (mono 80189934, stereo 80189B30), 1 = 16-bit PCM (80189D74 / 80189E94), 4 = DPCM tables (stereo
// 80189FFC). Record subtypes 1 / 3 begin with a header (1: packed s16 predictor + 7-bit step index; 3: s16 + u8).
// The output is the AI's DMA layout: 4 bytes a frame, big-endian s16 pairs; mono writes both halves.
#pragma once
#include <cstdint>
#include <vector>

namespace lsw {

struct Hvqm4Video;

// 8018879C(ctx): the state's size for width x height and the sampling (h, v: 1 or 2).
int Hvqm4StateSize(int width, int height, int hsamp, int vsamp);
// 80188758 + 80188778 + 80188810: a decoder for the file's video (one allocation; the block maps cleared as the
// player's memory is (8004876C clears its pool)).
Hvqm4Video* Hvqm4VideoCreate(int width, int height, int hsamp, int vsamp);
void Hvqm4VideoDestroy(Hvqm4Video* v);
// A frame's planes: Y (w x h), then U and V (w >> hs x h >> vs), contiguous as the player's buffers are.
int Hvqm4FrameSize(const Hvqm4Video* v);
// 80188C74(ctx, data, out): an I frame. `data` is the record after its 4-byte time stamp.
void Hvqm4DecodeI(Hvqm4Video* v, const std::uint8_t* data, std::uint8_t* out);
// 801891A8(ctx, data, out, ref1, ref2): a B frame, or a P frame through 80189184 (which passes ref2 = out).
void Hvqm4DecodePB(Hvqm4Video* v, const std::uint8_t* data, std::uint8_t* out, const std::uint8_t* ref1,
                   const std::uint8_t* ref2);
// Reads outside the planes the decoder makes (motion / basis positions past the edges; the original reads the
// neighbouring memory). Counted for the tests.
long Hvqm4OutsideReads();

// 80189750: the audio state (the header's 8 bytes at +0x3C, the predictors cleared as the pool is).
struct Hvqm4Audio {
  std::uint8_t hdr[8] = {};  // {channels, bits, format, ?, rate (BE)}
  int st[4] = {};            // +8: predictor / step index, channel A then B
};
// 801897DC(state, record subtype, samples, data, part, out): decodes one audio record into `out` (AI layout,
// 4 bytes a frame); returns the bytes written (samples x 4), 0 for an unknown format.
int Hvqm4DecodeAudio(Hvqm4Audio& a, int subtype, std::uint32_t samples, const std::uint8_t* data, int part,
                     std::uint8_t* out);

}  // namespace lsw
