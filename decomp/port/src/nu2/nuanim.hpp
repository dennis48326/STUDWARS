// nu2api nu3d/nuanim.c (port): character animations.
//
// A .ca3 file is "ANI4" (NuAnimDataLoadBuff 80018DA8 -> 8002163C: words 9..14 are file-relative offsets):
//   +0x04 u16 joints  +0x06 u16 frames  +0x08 u16 row stride (bytes)  +0x0A u16 length (time units)
//   +0x0C u16  +0x0E u16 start time  +0x1C / +0x20 float constant offset / scale
//   [9] +0x24 -> {scale, offset} float pairs, one per packed channel
//   [10] +0x28 -> u16 constants (channel code c >= 0x10 reads constant c - 0x10)
//   [11] +0x2C -> u16 channel codes, 9 per joint (3 groups x 3: translation, rotation, scale)
//   [12] +0x30 -> packed rows: one per 4 frames, one u32 per packed channel (code 6)
//   [13] +0x34 -> u8 joint flags (1 rotation, 2 translation, 8 scale, 0x10 parent scale undone,
//                 0x20 the bind rotation applied, 0x40 a root's scale reset)
//   [14] +0x38, then the name (+0x3C).
// A .can file is the older format 2 (8001678C's relocation, evaluated by 80016A98 ...): not ported yet.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lsw {

struct NuHGobj;

// A joint turn (creature +0xF60, 0x34 bytes, up to three; the head turn's 800FB6B0 ... fill them), given to every
// pose path (800944CC -> 80019248 / 80019A54 / 80018F78): the joint (+0x30) goes through the model's map (+0x20,
// below +0x7D). Flags +0x31: 1 rotation added (8 / 0x10 / 0x20: x / y / z then clamped to [min, max] as 16-bit
// angles), 2 translation added, 4 scale added.
struct NuJointTurn {
  float rot[3] = {};        // +0x00 (radians)
  float trans[3] = {};      // +0x0C
  float scale[3] = {};      // +0x18
  std::int16_t max[3] = {}; // +0x24 (x, y, z)
  std::int16_t min[3] = {}; // +0x2A
  std::uint8_t joint = 0;   // +0x30
  std::uint8_t flags = 0;   // +0x31
};

struct NuAnim {
  std::unique_ptr<std::uint8_t[]> storage;
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
  bool ani4 = false;
  // A format-2 animation inside a cut file (gcutscn: the file's pointers already file offsets): data = the cut
  // file, cut_anim = the anim record in it (no .can header; not owned).
  const std::uint8_t* cut_anim = nullptr;
  // An ANI4 animation inside a cut file: data = its header, its pointers file offsets (8002163C made them absolute):
  // base = the header's file offset, taken off them.
  std::uint32_t base = 0;
  const std::uint8_t* At(std::uint32_t off) const { return off ? data - base + off : nullptr; }
};
// A view of a cut file's format-2 animation record (entries +0x48 / character anims).
NuAnim NuAnimCutView(const std::uint8_t* file, std::uint32_t anim_off);

// 80018D00: load an animation file (null when missing). (The original fixes up ANI4 offsets in place.)
std::unique_ptr<NuAnim> NuAnimLoad(const char* path);
// 800215F0: the animation's length in time units (ANI4: +0x0A; the old format: its first float).
float NuAnimLength(const NuAnim& a);

// One joint's decoded key (80407C38's records, 0x24 bytes): translation, rotation (radians), scale.
struct NuAnimKey {
  float t[3], r[3], s[3];
};

// 80020BC8: the keys of joints [first, first + count) at time t (time units; the caller passes time - 1).
void NuAnimDecode(const NuAnim& a, float t, int count, int first, std::vector<NuAnimKey>& keys);

// 80019248's ANI4 branch: 8001BD70 (decode at time - 1) then 8001B22C (compose): the model-space joint
// matrices (Nu row vectors) of hg at time t.
// turns / nturns: the joint turns (8001AF8C on the keys between the two).
void NuAnimPose(const NuHGobj& hg, const NuAnim& a, float t, float (*joint)[4][4],
                const NuJointTurn* turns = nullptr, int nturns = 0);
// Format 2 (.can): 80016A98's time record + 80019248 / 80017EA0 / 80016E28. False if the anim isn't format 2.
bool NuAnimPoseCan(const NuHGobj& hg, const NuAnim& a, float t, float (*joint)[4][4],
                   const NuJointTurn* turns = nullptr, int nturns = 0);
// 80019248's joint callback argument (8001B22C / 80017EA0 for joint 0): the root joint's translation at t as
// (x, y, -z), zeros when the anim has none. False when no joint is composed.
bool NuAnimRootOut(const NuHGobj& hg, const NuAnim& a, float t, float out[3]);
// 80021010: keys (already holding a pose for count joints) moved toward anim a at time t by w: absent groups
// x (1 - w) (scale + w), present ones + (v - key) x w (rotation differences over pi taken the short way).
void NuAnimDecodeBlend(const NuAnim& a, float t, float w, int count, int first, std::vector<NuAnimKey>& keys);
// 80019A54 with no callback (80019F30): anim a at time ta blended toward b at tb by w.
// ANI4: 8001BD70 plain + blend, then 8001B7E8; format 2: two 80016A98 records, 8001752C per joint. False when
// the two formats differ or are the old one.
bool NuAnimPoseBlend(const NuHGobj& hg, const NuAnim& a, float ta, const NuAnim& b, float tb, float w,
                     float (*joint)[4][4], const NuJointTurn* turns = nullptr, int nturns = 0);

// 80016A98 + 800187F4 on a cut file's format-2 animation (gcutscn: pointers already file offsets): node's matrix
// at time t (the camera system's animated cameras).
void NuAnimCutNode(const std::uint8_t* file, const std::uint8_t* anim, float t, int node, float m[4][4],
                   bool scale = true);
// Curve c of node at time t (80016A98, then the constant when the curve's type byte is 0, else 80016E28).
float NuAnimCutValue(const std::uint8_t* file, const std::uint8_t* anim, float t, int node, int c);
// 80016A98 + the curve values of node 0 of a cut file's format-2 animation at time t: values[i] for the first n
// curves (a constant where its flag byte is 0, else 80016E28); the count of curves (+6) is returned. joint_flags =
// the node's flag byte (+0x14[0]).
// 80020788: a cut file's ANI4 animation (anim at file offset a, its header pointers relocated to file offsets), joint
// `joint`'s channels (u16 +0x0C of them) at time t (time units; the callers pass time - 1) into out (up to max_out).
// Returns the channel count.
int NuAnimCutAni4(const std::uint8_t* file, std::size_t size, std::uint32_t a, float t, int joint, float* out,
                  int max_out);
// DAT_80407CC8: set by the cut finish (8003B118) around its systems: ANI4 frames go to the end extra (+0x10).
extern bool g_cut_ani4_end;
int NuAnimCutCurves(const std::uint8_t* file, const std::uint8_t* anim, float t, float* values, int n,
                    int* joint_flags);
// 80019634: a .cbs (format-2) animation's morph-target weights at time t, per drawn layer (n layer indices, null =
// layer 0 only): a list of n deformer blocks (80027378, weights at +0x18; null for a negative layer), for
// NuHGobjDraw's morph argument. Null when there is no animation or no layer.
const float* const* NuAnimMorphWeights(const NuAnim* a, float t, int n, const short* layers);
// 800197B8: the same for two animations, b x blend + a x (1 - blend) (a curve one lacks = 0).
const float* const* NuAnimMorphBlend(const NuAnim* a, float ta, const NuAnim* b, float tb, float blend, int n,
                                     const short* layers);
// 8000D010: a rotation matrix from three u16-style angles (x, y, z).
void NuMtxRotateXYZ(float m[4][4], int ax, int ay, int az);

}  // namespace lsw

namespace lsw {

// ---- The older format 2 (scene instance animations, the scene's BILA block; 8001678C relocates the .can
// files of the same layout). All fields big-endian in the file; "->" = a self-relative offset (Rel).
//   anim:  +0x00 float end time (frames, from 1), +0x08 int block count (32 frames each), +0x0C -> blocks
//   block: +0x00 int node count, +0x08 -> node pointers (->)
//   node:  +0x00 u32 flags (1 rotation, 8 scale), +0x04 -> 9 floats (translation, rotation (radians),
//          scale: the values of absent curves), +0x08 -> curve pointers (->, null = constant),
//          +0x0C s8 curve count (9)
//   curve: +0x00..+0x03 the block's 32 key bits (byte 3 = frames 1..8 ... byte 0 = frames 25..32),
//          +0x04 -> keys (0x10: time, 1 / (next - this), tangent, value), +0x08 u32 key count,
//          +0x0C u32 flags (1 stepped; with 2 the nearer key)
// 80016944's result: the time within the animation and the key bits up to it.
struct NuAnimTime {
  float t = 0.0f;     // [0] the clamped time
  float frac = 0.0f;  // [1] time - 32 x block (not written for a one-frame animation)
  int block = 0;      // [2]
  int mask = 0;       // [3] the bits up to the frame within its byte
  int byte = 0;       // [4] the byte of the frame's bit (0 = frames 1..8)
  int bit = 0;        // [5]
};
// 80016944(t, anim, out).
void NuAnimTimeOf(float t, const std::uint8_t* anim, NuAnimTime& out);
// 80016C84(curve, time): the curve's value (Hermite between the keys around the time).
float NuAnimCurveValue(const std::uint8_t* curve, const NuAnimTime& at);
// 80018558(node, time, m): the node's matrix: rotation (flag 1, else identity), scale (flag 8), translation,
// then z mirrored (m[0][2], m[1][2], m[3][2], m[2][0], m[2][1], m[2][3] negated).
void NuAnimNodeMatrix(const std::uint8_t* node, const NuAnimTime& at, float m[4][4]);
// The node 80029050 evaluates: the time's block's first node (null when the anim has none).
const std::uint8_t* NuAnimFirstNode(const std::uint8_t* anim, const NuAnimTime& at);

}  // namespace lsw
