// nu2api nu3d/nudlist.c + ngc/nudlistngc.c: the display-list manager (port). See nudlist.hpp.
//
// Display scene header (PSID, big-endian, offsets self-relative; 80140254):
//   +0x08 command list   +0x10 record count   +0x14 records (0xC: {count, -> material indices,
//   -> command indices}; an item owns one record, or one per LOD)   +0x18 u16 per-record counts
//   +0x28 per-record LOD distances (0 ends an item's run)   +0x2C per-record far distances (0 = camera's)
//   +0x30 / +0x34 record visibility (2 bits each, double-buffered by +0x68)   +0x44 item bounds (0x20:
//   min, max; the SDNB set)   +0x48 item flags (bit 0 = drawn)   +0x4C material-record count   +0x54 ->
//   material records   +0x58 / +0x5C material bits   +0x60 / +0x64 sort ranges (0x24: key, list, ...,
//   +0x20 u16 count, +0x22 u16 first material)   +0x6C / +0x70 instances (0xD0)   +0x74 flags.
// Material record (one per scene material, material +0xCC): +0x0C -> its MTL_CLIP command (kind 1 skips
// the block, 0 enters it), +0x10 the dynamic list's start, +0x18 -> the block's tail command (jumps into
// the dynamic list, which jumps back behind it).
// Instance (0xD0): +0x40 Nu matrix (4x4, row vectors), +0x80 / +0x90 bounds (model space), +0xB0 ->
// LOD records (0xC, as above), +0xB8 flags (2 = drawn), +0xBC -> LOD distances, +0xC4 animated matrix.
//
// The bitmaps and the dynamic lists are native here (the original keeps them in the file and in the
// per-frame buffer 8040ACF0); the command kinds and the MTXLOAD model-view matrices are written into the
// file as on the console.
#include "nu2/nudlist.hpp"

#include "tot/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/nurndr.hpp"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <memory>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace tot {

namespace {

constexpr std::uint32_t kFlagItems = 0x20000000;     // +0x74: the scene's items were culled this frame
constexpr std::uint32_t kFlagInstances = 0x40000000; // +0x74: an instance was added this frame
constexpr std::uint32_t kFlagSnapshot = 0x08000000;  // +0x74: copied lists (80121080's other branch)

// The scene file is our own memory (NuGScn::storage); the manager writes command kinds and matrices
// into it as the original does.
std::uint8_t* mut(const std::uint8_t* p) { return const_cast<std::uint8_t*>(p); }

void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}
void put_bef32(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  put_be32(p, u);
}

// A command in a dynamic list (the original's are 8-byte commands in the per-frame buffer).
struct DynCmd {
  std::uint8_t op = 0;
  const std::uint8_t* payload = nullptr;  // GEOMCALL: the geometry (file)
  Mtx mtx{};                              // TRANSFORM_REF: the model-view (801431F4's output + 4)
  const void* rec = nullptr;              // LIGHTS: a NuLightRecord; 0xA5: a NuAlphaRecord; 0xA6: a NuFogRecord
};

// A block's render-state ids (material record +0x08 -> 0x2C bytes; 8011FCF8 resets them every frame):
// what the block's dynamic list last got from 80143F1C.
struct BlockState {
  std::uint16_t alpha_id = 0xFFFF;   // +0x1E
  std::int32_t version = -1;         // +0x20
  std::uint16_t light_id = 0xFFFF;   // +0x24
  std::uint16_t camera_id = 0xFFFF;  // +0x26
  std::uint16_t fog_id = 0xFFFF;     // +0x28
};

struct MtlRec {
  const std::uint8_t* rec = nullptr;
  std::uint8_t* clip = nullptr;  // +0x0C
  std::uint8_t* tail = nullptr;  // +0x18
  std::vector<DynCmd> build;     // appended this frame (801230AC)
  std::vector<DynCmd> run;       // hooked in by 80123D70 for this frame's run
  bool run_to_next = false;      // 80123D70 without kFlagItems: the list ends at the next block
  BlockState state;              // +0x08
};

struct Scene;
struct SortRange {  // a 0x24-byte record in list LSW1 801B1490
  std::int32_t key = 0;
  Scene* scene = nullptr;
  const std::uint8_t* list = nullptr;
  int first = 0, count = 0;
  bool queued = false;  // +0x14 bit 0x40000000
  std::vector<int> dyn;  // the fake scene's range: its materials' blocks (DAT_LSW1 801B13DC from +0x22)
  // A snapshot scene's copy (80121080's other branch): per material block with commands, its index and the
  // commands appended since the last flush (the copy's list: the block's MTL command, its commands, then 0x84 end).
  bool is_snap = false;
  std::vector<std::pair<int, std::vector<DynCmd>>> snap;
};

struct Scene {
  NuGScn* gscn = nullptr;
  const std::uint8_t* d = nullptr;
  std::uint8_t* cmds = nullptr;
  std::uint32_t flags = 0;  // +0x74
  bool warned = false;
  bool warned_packed = false;
  int records = 0, materials = 0;
  int cur = 0;                                 // +0x68
  std::vector<std::uint8_t> item_bits[2];      // +0x30 / +0x34
  std::vector<std::uint8_t> mtl_bits[2];       // +0x58 / +0x5C
  std::vector<std::uint8_t*> marked;           // +0x7C: MTXLOAD payloads to refresh (80143394)
  std::vector<MtlRec> mrecs;
  std::unordered_map<const std::uint8_t*, NuMtl*> mtl_by_src;
  std::vector<SortRange> ranges;
  NuRenderState state;  // +0x80: the render state at the scene's render (801442AC)
};

std::vector<Scene*> g_scenes;                                  // LSW1 801B0F88: count + list
std::vector<SortRange*> g_sorted;                              // LSW1 801B1490
std::deque<SortRange> g_snaps;  // (port) this frame's snapshot copies (80121080), in the per-frame buffer
std::unordered_map<const std::uint8_t*, std::pair<Scene*, int>> g_tails;
std::vector<std::vector<SortRange*>> g_layers;                 // LSW1 801B1494, DAT_LSW1 801B14B4
std::vector<void (*)()> g_layer_draw;  // (port: NuDlFlushViewportDraw's layers; null for the others)
NuDlCamera g_cam{};
// The fake scene of the dynamic materials (LSW1 801B138C: no file, no items; +0x74 flag 0x40000000 when drawn).
Scene* g_dyn = nullptr;
std::vector<NuMtl*> g_dyn_mtls;                                // DAT_LSW1 801B13DC (by block)
std::unordered_map<const NuMtl*, int> g_dyn_index;
std::deque<SortRange> g_dyn_ranges;                            // DAT_LSW1 801B13F0 (0x24 each)
// Debug views (not the game's behaviour): TOT_DL_ITEMS_ALL also draws the items whose flag bit 0 is clear
// (instance prototypes: that geometry is drawn through instances), TOT_DL_INSTANCES_ALL also draws the
// instances without flag 2 (special objects: the game draws those itself, through 80124E84).
const bool g_debug_all_items = std::getenv("TOT_DL_ITEMS_ALL") != nullptr;
const bool g_debug_all_instances = std::getenv("TOT_DL_INSTANCES_ALL") != nullptr;
NuDlStats g_stats, g_last;
int g_forced_lod = 0;  // DAT_80407D6C
float g_inst_alpha = 1.0f;          // DAT_80407BB0
std::uint32_t g_inst_alpha_flag = 0;  // DAT_80407BAC (DAT_80407BB8 bit 0 mirrors it)

const std::uint8_t* cmd_at(const Scene& sc, std::int32_t index) { return sc.cmds + index * 8; }

// 8011FCF8: clear this frame's bits (and, on registration, mark every record as changed).
void clear_frame(Scene& sc, bool init) {
  if (!init && !(sc.flags & (kFlagItems | kFlagInstances))) return;
  std::fill(sc.mtl_bits[sc.cur].begin(), sc.mtl_bits[sc.cur].end(), 0);
  std::fill(sc.item_bits[sc.cur].begin(), sc.item_bits[sc.cur].end(), 0);
  if (init) std::fill(sc.item_bits[sc.cur ^ 1].begin(), sc.item_bits[sc.cur ^ 1].end(), 0xFF);
  for (MtlRec& m : sc.mrecs) m.build.clear(), m.state = BlockState{};
  sc.flags &= 0x8FFFFFFF;
}

// Nu row-vector transform (8011F588): v * m.
void nu_xform(const float m[4][4], const float v[3], float out[3]) {
  for (int c = 0; c < 3; ++c) out[c] = v[0] * m[0][c] + v[1] * m[1][c] + v[2] * m[2][c] + m[3][c];
}
void nu_mul(const float a[4][4], const float b[4][4], float out[4][4]) {  // LSW1 8000D134: a * b
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + a[r][3] * b[3][c];
}
void read_nu(const std::uint8_t* p, float m[4][4]) {
  for (int i = 0; i < 16; ++i) m[i / 4][i % 4] = bef32(p + i * 4);
}
void read_vec3(const std::uint8_t* p, float v[3]) {
  for (int i = 0; i < 3; ++i) v[i] = bef32(p + i * 4);
}
float dist_sq_to_eye(const float c[3]) {  // 8012F324 -> 8011D258 (NuVecDistSq: squared)
  const float dx = c[0] - g_cam.eye[0], dy = c[1] - g_cam.eye[1], dz = c[2] - g_cam.eye[2];
  return dx * dx + dy * dy + dz * dz;
}

// TOT_DL_CHECK=1 (port check): every rejection of 8013B024 is recomputed through the GX view (column vectors,
// -z forward) with the instance matrix taken as GX rows (801431F4's conversion).
const bool g_check = std::getenv("TOT_DL_CHECK") != nullptr;
long g_check_rejected = 0, g_check_wrong = 0;

bool gx_box_outside(float far_z, const float mn[3], const float mx[3], const float (*m)[4]) {
  bool out[6] = {true, true, true, true, true, true};
  for (int i = 0; i < 8; ++i) {
    const float p[3] = {(i & 1) ? mx[0] : mn[0], (i & 2) ? mx[1] : mn[1], (i & 4) ? mx[2] : mn[2]};
    float w[3] = {p[0], p[1], p[2]};
    if (m)
      for (int r = 0; r < 3; ++r) w[r] = m[0][r] * p[0] + m[1][r] * p[1] + m[2][r] * p[2] + m[3][r];
    float v[3];
    for (int r = 0; r < 3; ++r) v[r] = g_cam.view[r][0] * w[0] + g_cam.view[r][1] * w[1] + g_cam.view[r][2] * w[2] + g_cam.view[r][3];
    const float z = -v[2];
    const float e = 1e-3f * (1.0f + std::fabs(z));
    out[0] &= z < g_cam.near_z + e, out[1] &= z > far_z - e;
    out[2] &= v[0] < -z * g_cam.tan_x + e, out[3] &= v[0] > z * g_cam.tan_x - e;
    out[4] &= v[1] < -z * g_cam.tan_y + e, out[5] &= v[1] > z * g_cam.tan_y - e;
  }
  return out[0] || out[1] || out[2] || out[3] || out[4] || out[5];
}

int frustum_test_nu(float far_z, const float mn[3], const float mx[3], const float (*m)[4]);

// 8013B024: the box against the view frustum; 0 outside, 1 inside, 2 crossing.
int frustum_test(float far_z, const float mn[3], const float mx[3], const float (*m)[4]) {
  const int v = frustum_test_nu(far_z, mn, mx, m);
  if (g_check && !v) {
    ++g_check_rejected;
    if (!gx_box_outside(far_z == 0.0f ? g_cam.far_z : far_z, mn, mx, m)) ++g_check_wrong;
  }
  return v;
}

int frustum_test_nu(float far_z, const float mn[3], const float mx[3], const float (*m)[4]) {
  if (far_z == 0.0f) far_z = g_cam.far_z;
  float M[4][4];
  if (m) nu_mul(m, g_cam.nu_view, M);
  else std::memcpy(M, g_cam.nu_view, sizeof M);
  std::uint8_t all = 0xFF, any = 0;
  for (int i = 0; i < 8; ++i) {
    const float p[3] = {(i & 1) ? mx[0] : mn[0], (i & 2) ? mx[1] : mn[1], (i & 4) ? mx[2] : mn[2]};
    float v[3];
    nu_xform(M, p, v);
    std::uint8_t code = 0;
    if (v[2] < g_cam.near_z) code = 0x20;
    if (far_z < v[2]) code |= 0x10;
    if (v[0] < -v[2] * g_cam.tan_x) code |= 1;
    if (v[2] * g_cam.tan_x < v[0]) code |= 2;
    if (v[1] < -v[2] * g_cam.tan_y) code |= 8;
    if (v[2] * g_cam.tan_y < v[1]) code |= 4;
    all &= code, any |= code;
  }
  return all ? 0 : any ? 2 : 1;
}

// One record visible (801222A8's tail + 80143394): its matrices are refreshed, its materials and its
// 2-bit visibility set.
void mark_record(Scene& sc, int rec, int vis) {
  const std::uint8_t* r = Rel(sc.d + 0x14) + rec * 0xC;
  const std::uint32_t n = be32(r);
  const std::uint8_t* mtls = Rel(r + 4);
  const std::uint8_t* idx = Rel(r + 8);
  for (std::uint32_t k = 0; k < n; ++k) {  // 80143394: the command before each one is its matrix
    std::uint8_t* payload = mut(CmdTarget(cmd_at(sc, std::int32_t(be32(idx + k * 4)) - 1)));
    if (payload && payload[0] == 0) {
      payload[0] = 1;
      sc.marked.push_back(payload);
    }
  }
  for (std::uint32_t k = 0; k < n; ++k) {
    const std::int32_t m = std::int32_t(be32(mtls + k * 4));
    sc.mtl_bits[sc.cur][std::size_t(m >> 3)] |= std::uint8_t(1 << (m & 7));
  }
  sc.item_bits[sc.cur][std::size_t(rec >> 2)] |= std::uint8_t(vis << ((rec % 4) * 2));
}

// 801222A8: the items. Its second input is the scene record's +0x120 block (8011FBD8): with portals (+0x138) and
// DAT_80401C74 (1), an item without flag 8 (TOT; LSW1: flags & 0xC == 4) is seen only when the portal walk marked it
// (+0x13C); the others count as seen. (+0x144, a second bitmap, is cleared by 8011FBD8 and filled only by 8012FEC4
// for a scene with +0x134 set, which no file block sets: the port leaves it out.)
// LOD: the squared distance from the eye to the bounds' centre (8012F324 -> 8011D258, NuVecDistSq) against the run's
// distances (Stud Wars took the plain distance); in the packed form (+0x74 bit 0x20000) the squared distance to the
// bounds' first corner, and 8013B4A8 for the view test (not ported: 8013B024's stands in).
void cull_items(Scene& sc) {
  const int count = std::int32_t(be32(sc.d + 0x10));
  const std::uint8_t* lods = Rel(sc.d + 0x28);
  const std::uint8_t* fars = Rel(sc.d + 0x2C);
  const std::uint8_t* bounds = sc.gscn->bounds_b;  // +0x44 (80140254's param_3[3])
  const std::uint8_t* iflags = Rel(sc.d + 0x48);
  const bool packed = be32(sc.d + 0x74) & 0x20000;
  if (packed && !sc.warned_packed) sc.warned_packed = true, stub_hit(0x8013B4A8, "packed item bounds' view test");
  auto lod_at = [&](int r) { return bef32(lods + r * 4); };
  int rec = 0;
  int item = 0;
  for (; rec < count; ++item) {
    ++g_stats.items;
    bool seen = true;
    if (sc.gscn->has_portals && !NuPortalsOff() && !(iflags[item] & 8)) seen = NuPortalItemSeen(item);
    const bool drawn = (seen && (iflags[item] & 1)) || g_debug_all_items;
    float mn[3], mx[3];
    read_vec3(bounds + item * 0x20, mn);
    read_vec3(bounds + item * 0x20 + 0x10, mx);
    int next;
    if (lod_at(rec) == 0.0f) {
      next = rec + 1;
      if (drawn)
        if (const int v = frustum_test(bef32(fars + rec * 4), mn, mx, nullptr)) mark_record(sc, rec, v), ++g_stats.items_visible;
    } else {
      int sel = rec;
      if (drawn) {
        float dist;
        if (packed) {
          const float d[3] = {g_cam.eye[0] - mn[0], g_cam.eye[1] - mn[1], g_cam.eye[2] - mn[2]};
          dist = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        } else {
          const float c[3] = {(mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f, (mn[2] + mx[2]) * 0.5f};
          dist = dist_sq_to_eye(c);
        }
        while (dist < lod_at(sel)) ++sel;
        if (const int v = frustum_test(bef32(fars + sel * 4), mn, mx, nullptr)) mark_record(sc, sel, v), ++g_stats.items_visible;
      }
      next = sel + 1;
      if (lod_at(sel) != 0.0f) {  // skip the rest of this item's run (to the record after its 0)
        int k = sel;
        while (lod_at(k + 1) != 0.0f) ++k;
        next = k + 2;
      }
    }
    rec = next;
  }
  if (item != sc.gscn->bounds_count && !sc.warned) {  // the bounds set (SDNB) has one entry per item
    sc.warned = true;
    std::fprintf(stderr, "[nudlist] %d items, %d bounds\n", item, sc.gscn->bounds_count);
  }
}

// 80143428: the marked MTXLOADs get view x world (+0x34) into their matrix (+4).
void refresh_matrices(Scene& sc) {
  for (std::uint8_t* p : sc.marked) {
    Mtx world, mv;
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 4; ++c) world[r][c] = bef32(p + 0x34 + (r * 4 + c) * 4);
    MTXConcat(g_cam.view, world, mv);
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 4; ++c) put_bef32(p + 4 + (r * 4 + c) * 4, mv[r][c]);
    p[0] = 0;
  }
  sc.marked.clear();  // (80143318 at the next update)
}

// 80143F1C: bring a block's dynamic list up to a render state: a LIGHTS command when the lights changed,
// an 0xA6 command when the fog changed (LSW1 800A039C sets the fog every level frame), an 0xA5 command when the alpha
// changed (the CAMERA 0x9A part: its id never changes here).
void state_cmds(MtlRec& mr, NuRenderState& st) {
  BlockState& b = mr.state;
  if (b.version == st.version) return;
  if (b.light_id != st.light_id) {
    DynCmd c;
    c.op = NUDL_LIGHTS;
    c.rec = NuLightRecordOf(st);
    mr.build.push_back(c);
    b.light_id = st.light_id;
  }
  if (b.camera_id != st.camera_id) stub_hit(0x8002D770, "CAMERA state command"), b.camera_id = st.camera_id;
  if (b.fog_id != st.fog_id) {
    DynCmd c;
    c.op = 0xA6;
    c.rec = NuFogRecordOf(st, g_cam.near_z, g_cam.far_z);  // (DAT_8040AD5C / 58: the camera's near / far here)
    mr.build.push_back(c);
    b.fog_id = st.fog_id;
  }
  if (b.alpha_id != st.alpha_id) {
    DynCmd c;
    c.op = 0xA5;
    c.rec = NuAlphaRecordOf(st);
    mr.build.push_back(c);
    b.alpha_id = st.alpha_id;
  }
  b.version = st.version;
}

// A skinned draw (801230AC with flag 2, from 80124BA0): the palette and morph weights.
struct SkinArgs {
  const float (*palette)[4][4] = nullptr;
  const float* morph = nullptr;
};

// 80142314's geometry (face-on instances) lives in the per-frame buffer on the console; the port keeps a
// frame's records for kFaceOnFrames frames (aurora reads display lists after the frame is submitted).
struct FaceOnBuf {
  std::unique_ptr<std::uint8_t[]> mem;
  std::uint8_t* base = nullptr;
  std::size_t size = 0;
};
constexpr int kFaceOnFrames = 4;
std::vector<FaceOnBuf> g_faceon[kFaceOnFrames];
int g_faceon_cur = 0;

// 80142314(buffer, sprites, m): a face-on record (+0x04 0 = the camera's up, else world up; +0x08 count;
// +0x0C -> 0x18-byte sprites {x, y, z, half width, half height, colour ARGB}) as GX quads in world space:
// each sprite at m x its point, its corners -+ right x w -+ up x h x s, s = sqrt((|m row 0|^2 + |m row 1|^2)
// x 0.5) (DAT_LSW1 80191CAC), right / up = columns 0 / 1 of the Nu view (LSW1 801B1638, 8012F050). Vertices: f32
// position, RGBA8 colour (the file's RGB, alpha / 2), s16 UV frac 14 (0x3FFF = 1). The geometry record (0x50
// bytes): kind 1, flags 0x10E80, the display list (0 pad, GX_QUADS, count x 4).
const std::uint8_t* faceon_geom(const std::uint8_t* src, const float (*m)[4]) {
  const std::uint32_t n = be32(src + 8);
  const std::uint8_t* spr = Rel(src + 0xC);
  if (!n || !spr) return nullptr;
  const std::size_t verts = std::size_t(n) * 4 * 0x14;
  const std::size_t dl = (4 + verts + 31) & ~std::size_t(31);
  FaceOnBuf b;
  b.mem = std::make_unique<std::uint8_t[]>(dl + 0x50 + 32);  // (zeroed)
  std::uint8_t* base = b.mem.get() + ((32 - (reinterpret_cast<std::uintptr_t>(b.mem.get()) & 31)) & 31);
  const float(&V)[4][4] = g_cam.nu_view;  // 8012F050: LSW1 801B1638
  auto len2 = [](const float* r) { return r[2] * r[2] + r[0] * r[0] + r[1] * r[1]; };  // 8011F67C
  const float s = std::sqrt((len2(m[0]) + len2(m[1])) * 0.5f);  // 8011F4AC
  const bool upright = be32(src + 4) != 0;
  std::uint8_t* o = base + 4;
  for (std::uint32_t i = 0; i < n; ++i) {
    const std::uint8_t* e = spr + i * 0x18;
    const float x = bef32(e), y = bef32(e + 4), z = bef32(e + 8);
    const float p[3] = {z * m[2][0] + x * m[0][0] + y * m[1][0] + m[3][0], z * m[2][1] + x * m[0][1] + y * m[1][1] + m[3][1],
                        z * m[2][2] + x * m[0][2] + y * m[1][2] + m[3][2]};
    const float w = s * bef32(e + 0xC), h = s * bef32(e + 0x10);
    const float X[3] = {w * V[0][0], w * V[1][0], w * V[2][0]};
    float Y[3];
    if (upright) Y[0] = 0.0f, Y[1] = h, Y[2] = 0.0f;  // (DAT_LSW1 80191CB0 = 0)
    else Y[0] = h * V[0][1], Y[1] = h * V[1][1], Y[2] = h * V[2][1];
    const std::uint32_t colour = (std::uint32_t(e[0x15]) << 24) | (std::uint32_t(e[0x16]) << 16) |
                                 (std::uint32_t(e[0x17]) << 8) | std::uint32_t(e[0x14] >> 1);
    const float sx[4] = {-1, 1, 1, -1}, sy[4] = {1, 1, -1, -1};
    const std::uint16_t u[4] = {0, 0x3FFF, 0x3FFF, 0}, v[4] = {0, 0, 0x3FFF, 0x3FFF};
    for (int k = 0; k < 4; ++k, o += 0x14) {
      for (int a = 0; a < 3; ++a) put_bef32(o + a * 4, p[a] + sx[k] * X[a] + sy[k] * Y[a]);
      put_be32(o + 0xC, colour);
      o[0x10] = std::uint8_t(u[k] >> 8), o[0x11] = std::uint8_t(u[k]);
      o[0x12] = std::uint8_t(v[k] >> 8), o[0x13] = std::uint8_t(v[k]);
    }
  }
  const std::uint32_t count = n * 4;
  base[0] = 0, base[1] = 0x80, base[2] = std::uint8_t(count >> 8), base[3] = std::uint8_t(count);
  std::uint8_t* rec = base + dl;
  rec[0] = 1;
  put_be32(rec + 4, 0x10E80u);
  put_be32(rec + 0x24, std::uint32_t(std::int32_t(base - (rec + 0x24))));
  put_be32(rec + 0x28, std::uint32_t(dl));
  b.base = base, b.size = dl + 0x50;
  g_faceon[g_faceon_cur].push_back(std::move(b));
  return rec;
}

// 801230AC: one instance. Flag 0 (skin null): culled, its geometry drawn at m (+ the geometry's offset);
// flag 2 (skin): not culled, each geometry's skinned copy (801429A0) drawn at m (801431F4 without the
// geometry's offset): TRANSFORM_REF, 0x99 (the copy; no handler in LSW1 801B18DC), 0x98 GEOMCALL.
// 8012C424 (TOT): an instance's wind sway from its +0xCA (strength) and +0xC8 (seed): a phase from the seed's
// random value (NuRandFloat_2 8011C4D4) x 2 pi plus the wind clock (DAT_80401BF4, read by 8012CD20; no code writes
// it, so 0: each instance keeps one fixed lean) x seed / 65535; x = (sin p + 0.5 sin 2.1p + 0.25 sin 4.2p) x s,
// z = (cos 1.1p + 0.5 cos 2.3p + 0.25 cos 4.4p) x s, s = strength / 65535 (x DAT_80401BEC / BF0 = 1).
void wind_offset(int strength, int seed, float* x, float* z) {
  const float s = float(strength) / 65535.0f * 1.0f;
  const float k = float(seed) / 65535.0f * 1.0f;
  std::uint32_t r = std::uint32_t(seed);
  r = r * 0x19660Du + 0x3C6EF35Fu;
  const std::uint32_t bits = (r & 0x7FFFFFu) | 0x3F800000u;
  float rnd;
  std::memcpy(&rnd, &bits, 4);
  rnd -= 1.0f;
  const float clock = 0.0f;  // DAT_80401BF4
  const float p = clock * k + rnd * 3.142f + rnd * 3.142f;  // DAT_8021272C
  auto ang = [&](float f) { return std::uint32_t(int(p * f * 10430.378f)); };  // DAT_8021273C
  *x = ((NuSin(ang(1.0f)) + NuSin(ang(2.1f)) * 0.5f) + NuSin(ang(4.2f)) * 0.25f) * s;
  *z = ((NuCos(ang(1.1f)) + NuCos(ang(2.3f)) * 0.5f) + NuCos(ang(4.4f)) * 0.25f) * s;
}

bool add_instance(Scene& sc, const std::uint8_t* inst, const float (*m_in)[4], const SkinArgs* skin = nullptr) {
  ++g_stats.instances;
  // 8012CD30 (TOT): with +0xCA set, the matrix's Y row leans by the wind offset along its X and Z rows.
  float wm[4][4];
  const float (*m)[4] = m_in;
  if (const int strength = std::int16_t(be16(inst + 0xCA))) {
    float x, z;
    wind_offset(strength, std::int16_t(be16(inst + 0xC8)), &x, &z);
    std::memcpy(wm, m_in, sizeof wm);
    for (int c = 0; c < 4; ++c) wm[1][c] = m_in[2][c] * z + m_in[0][c] * x + m_in[1][c];
    m = wm;
  }
  float mn[3], mx[3];
  read_vec3(inst + 0x80, mn);
  read_vec3(inst + 0x90, mx);
  if (!skin && !frustum_test(0.0f, mn, mx, m)) return false;  // (801230AC returns 0)
  ++g_stats.instances_visible;
  const std::uint8_t* lods = Rel(inst + 0xBC);
  const std::uint8_t* recs = Rel(inst + 0xB0);
  if (bef32(lods) != 0.0f && g_forced_lod != 0) {
    // DAT_80407D6C: up to that many records on, stopping at a 0 distance (LSW1 80011A4C..LSW1 80011A8C).
    int k = 0;
    while (k != g_forced_lod) {
      ++k;
      if (bef32(lods + k * 4) == 0.0f) break;
    }
    recs += k * 0xC;
  } else if (bef32(lods) != 0.0f) {
    const float c0[3] = {(mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f, (mn[2] + mx[2]) * 0.5f};
    float c[3];
    nu_xform(m, c0, c);
    const float dist = std::max(0.0f, dist_sq_to_eye(c));  // (squared, as the items')
    int k = 0;
    while (dist < bef32(lods + k * 4)) ++k;
    recs += k * 0xC;
  }
  const std::uint32_t n = be32(recs);
  const std::uint8_t* mtls = Rel(recs + 4);
  const std::uint8_t* idx = Rel(recs + 8);
  for (std::uint32_t i = 0; i < n; ++i) {
    // (The global material overrides DAT_80407DB8 / DBC are not set.)
    const std::int32_t mi = std::int32_t(be32(mtls + i * 4));
    if (mi < 0 || mi >= int(sc.gscn->mtls.size())) continue;
    const std::uint8_t* c = cmd_at(sc, std::int32_t(be32(idx + i * 4)));
    // (TOT draws the indexed material only; LSW1 went on down its +0xB4 chain.)
    for (NuMtl* mtl = sc.gscn->mtls[std::size_t(mi)]; mtl; mtl = nullptr) {
      sc.flags |= kFlagInstances;
      sc.mtl_bits[sc.cur][std::size_t(mtl->index >> 3)] |= std::uint8_t(1 << (mtl->index & 7));
      MtlRec& mr = sc.mrecs[std::size_t(mtl->index)];
      // LSW1 8002DBA8 with the instance alpha (DAT_80407BB0 / DAT_80407BAC, 80124FCC), then 80143F1C with the
      // global render state.
      NuRenderStateSetAlpha(g_inst_alpha, g_inst_alpha_flag);
      state_cmds(mr, NuRenderStateGlobal());
      if (c[0] != NUDL_FACEON) {
        const std::uint8_t* geom = CmdTarget(c);
        if (skin) {
          const NuGeomSkin* copy = NuGeomSkinCopy(geom, skin->palette, skin->morph);
          if (!copy) break;
          Mtx w;
          for (int r = 0; r < 3; ++r) {
            for (int col = 0; col < 3; ++col) w[r][col] = m[col][r];
            w[r][3] = m[3][r];
          }
          DynCmd t;
          t.op = NUDL_TRANSFORM_REF;
          MTXConcat(g_cam.view, w, t.mtx);
          DynCmd g;
          g.op = 0x98;
          g.payload = geom;
          g.rec = copy;
          mr.build.push_back(t);
          mr.build.push_back(g);
          break;
        }
        const NuGeomSkin* copy = NuGeomInstanceCopy(geom, mtl->src);  // 8014273C
        // 801431F4: the Nu matrix as GX rows, the geometry's offset (+0x44..) added, then view x that.
        Mtx w;
        for (int r = 0; r < 3; ++r) {
          for (int col = 0; col < 3; ++col) w[r][col] = m[col][r];
          w[r][3] = m[3][r] + bef32(geom + 0x44 + r * 4);
        }
        DynCmd t;
        t.op = NUDL_TRANSFORM_REF;
        MTXConcat(g_cam.view, w, t.mtx);
        DynCmd g;
        g.op = copy ? 0x98 : NUDL_GEOMCALL;  // (the copy: 0x82 on the copied geometry in the original)
        g.payload = geom;
        g.rec = copy;
        mr.build.push_back(t);
        mr.build.push_back(g);
        break;
      }
      // A face-on instance: FACEON_TRANSFORM (8014224C: view x DAT_LSW1 801B0F08, the identity), then FACEON (the
      // quads 80142314 makes; run by the GEOMCALL handler 80145F8C).
      if (const std::uint8_t* q = faceon_geom(CmdTarget(c), m)) {
        DynCmd t;
        t.op = NUDL_TRANSFORM_REF;
        MTXCopy(g_cam.view, t.mtx);
        DynCmd g;
        g.op = NUDL_GEOMCALL;
        g.payload = q;
        mr.build.push_back(t);
        mr.build.push_back(g);
      }
    }
  }
  NuRenderStateSetAlpha(0.0f, 0);  // LSW1 8002DBA8(0, 0, 0, 0, 0)
  return true;
}

// 80122708: record kinds from the visibility that changed since last frame (the record's commands and
// the matrix command before each: 0 when hidden, 3 when drawn).
void apply_items(Scene& sc) {
  const std::uint8_t* cnt = Rel(sc.d + 0x18);
  const std::uint8_t* records = Rel(sc.d + 0x14);
  const auto& now = sc.item_bits[sc.cur];
  const auto& before = sc.item_bits[sc.cur ^ 1];
  for (int rec = 0; rec < sc.records; ++rec) {
    if ((rec & 15) == 0 && std::memcmp(&now[std::size_t(rec >> 2)], &before[std::size_t(rec >> 2)], 4) == 0) {
      rec += 15;
      continue;
    }
    const int v = (now[std::size_t(rec >> 2)] >> ((rec % 4) * 2)) & 3;
    const std::uint8_t kind = v ? 3 : 0;
    const std::uint8_t* idx = Rel(records + rec * 0xC + 8);
    for (int k = 0, n = be16(cnt + rec * 2); k < n; ++k) {
      std::uint8_t* c = mut(cmd_at(sc, std::int32_t(be32(idx + k * 4))));
      c[1] = kind;
      c[-7] = kind;
    }
  }
}

// 80123C74: material blocks entered (MTL_CLIP kind 0) or skipped (1) by the bits that changed.
void apply_materials(Scene& sc) {
  if (sc.mrecs.empty() || !sc.d) return;  // (the fake scene: its blocks are entered by their lists)
  const auto& now = sc.mtl_bits[sc.cur];
  const auto& before = sc.mtl_bits[sc.cur ^ 1];
  for (int i = 0; i < sc.materials; ++i) {
    if ((i & 7) == 0 && now[std::size_t(i >> 3)] == before[std::size_t(i >> 3)]) {
      i += 7;
      continue;
    }
    sc.mrecs[std::size_t(i)].clip[1] = ((now[std::size_t(i >> 3)] >> (i & 7)) & 1) ? 0 : 1;
  }
}

// 80123D70: the dynamic lists of entered blocks are hooked in behind their tails.
// For a scene whose items were culled, each entered block whose list isn't empty (or the first after
// another scene's) gets the scene's render state (80143F1C with +0x80): the block's tail runs before the
// block's items, so its last LIGHTS command lights them.
void hook_dynamic_lists() {
  const NuRenderState* last = nullptr;  // iVar7
  for (SortRange* r : g_sorted) {
    Scene& sc = *r->scene;
    if (!(sc.flags & (kFlagItems | kFlagInstances))) continue;
    for (int i = 0; i < r->count; ++i) {
      MtlRec& mr = sc.mrecs[std::size_t(r->list ? r->first + i : r->dyn[std::size_t(i)])];
      mr.run.clear();
      if (mr.clip && mr.clip[1] != 0) continue;
      if (!(sc.flags & kFlagItems)) {
        last = nullptr;
      } else if (!mr.build.empty() || last != &sc.state) {
        state_cmds(mr, sc.state);
        last = &sc.state;
      }
      mr.run.swap(mr.build);
      mr.run_to_next = !(sc.flags & kFlagItems);
    }
  }
  for (Scene* sc : g_scenes) NuRenderStateFrameReset(sc->state);  // LSW1 8002DBE4
}

void run_list(const std::uint8_t* c);
void call_handler(std::uint8_t op, const std::uint8_t* payload);

// A block's dynamic list.
void run_cmds(const std::vector<DynCmd>& cmds) {
  for (const DynCmd& d : cmds) {
    if (d.op == NUDL_TRANSFORM_REF) NuGeomLoadMatrix(d.mtx);
    else if (d.op == NUDL_LIGHTS) NuLightUse(static_cast<const NuLightRecord*>(d.rec));  // LSW1 80033E94
    else if (d.op == 0xA5) NuMtlAlphaCmd(static_cast<const NuAlphaRecord*>(d.rec));  // 80149EC0
    else if (d.op == 0xA6) NuFogUse(static_cast<const NuFogRecord*>(d.rec));  // LSW1 80033E9C
    else if (d.op == 0x98 && d.rec)  // 80145F8C on a skinned copy
      (NuGeomDraw(d.payload, static_cast<const NuGeomSkin*>(d.rec)) ? g_stats.geometry_drawn
                                                                    : g_stats.geometry_refused)++;
    else call_handler(d.op, d.payload);
  }
}
void run_dyn(const MtlRec& mr) { run_cmds(mr.run); }

// A snapshot scene's copied range (run by 80143124 like any list): per block its material, then its commands.
void run_snapshot_range(const SortRange& r) {
  NuGeomResetState();  // (80143124's start)
  const Scene& sc = *r.scene;
  for (const auto& [mi, cmds] : r.snap) {
    NuMtl* mtl = nullptr;
    for (NuMtl* m : sc.gscn->mtls)
      for (NuMtl* k = m; k && !mtl; k = k->next)
        if (k->index == mi) mtl = k;
    if (!mtl) continue;
    NuMtlBind(*mtl);  // 80148AFC (the block's MTL command)
    run_cmds(cmds);
  }
}

// The fake scene's range (80120594's lists: per block MTL, then the dynamic list; blocks not drawn this
// frame are jumped over).
void run_dynamic_range(const SortRange& r) {
  NuGeomResetState();  // (80143124's start)
  for (int i : r.dyn) {
    const MtlRec& mr = g_dyn->mrecs[std::size_t(i)];
    if (mr.run.empty()) continue;
    NuMtlBind(*g_dyn_mtls[std::size_t(i)]);  // 80148AFC
    run_dyn(mr);
  }
}

// The handler table LSW1 801B18DC (op - 0x80).
void call_handler(std::uint8_t op, const std::uint8_t* payload) {
  switch (op) {
    case NUDL_MTL: {  // 80148AFC
      for (Scene* sc : g_scenes)
        if (auto it = sc->mtl_by_src.find(payload); it != sc->mtl_by_src.end()) {
          NuMtlBind(*it->second);
          break;
        }
      break;
    }
    case NUDL_GEOMCALL:
    case 0x98:  // 80145F8C
      (NuGeomDraw(payload) ? g_stats.geometry_drawn : g_stats.geometry_refused)++;
      break;
    case NUDL_MTXLOAD:
    case NUDL_TRANSFORM_REF: NuDlMtxLoad(payload); break;  // 80147E60
    // Face-on commands inside a scene's own lists (instances get theirs in add_instance: 8014224C /
    // 80142314). The table runs them through the same handlers; not seen in a scene's lists yet.
    case NUDL_FACEON: stub_hit(0x8002EC3C, "FACEON sprite"); break;
    case NUDL_FACEON_TRANSFORM: stub_hit(0x80030A64, "FACEON_TRANSFORM"); break;
    case NUDL_GEOMCALL2D: stub_hit(0x80037364, "GEOMCALL2D"); break;
    case NUDL_LIGHTS: stub_hit(0x80033E94, "LIGHTS in a scene's own list"); break;
    case 0xA5: stub_hit(0x80032958, "alpha command in a scene's own list"); break;
    case 0xA6: stub_hit(0x80033E9C, "fog command"); break;
    case NUDL_CAMERA: stub_hit(0x80037B80, "CAMERA"); break;
    default: break;  // no handler
  }
}

// 80143124: kind 0 next, 1 jump, 3 run the handler then next, 4 stop.
void run_list(const std::uint8_t* c) {
  NuGeomResetState();  // 80147E30 / 8014F980
  for (long guard = 0; c && guard < 4000000; ++guard) {
    ++g_stats.commands_run;
    const std::uint8_t kind = c[1];
    if (kind == 4) return;
    if (kind == 3) {
      call_handler(c[0], CmdTarget(c));
      c += 8;
    } else if (kind == 1) {
      if (auto it = g_tails.find(c); it != g_tails.end()) {
        // A block's tail: its dynamic list (80123D70), then back behind the tail, or on to the next
        // block when the scene's items weren't culled this frame.
        MtlRec& mr = it->second.first->mrecs[std::size_t(it->second.second)];
        run_dyn(mr);
        c = (!mr.run.empty() && mr.run_to_next) ? CmdTarget(mr.clip) : c + 8;
      } else {
        c = CmdTarget(c);
      }
    } else {
      c += 8;  // 0 (and 2, which the original never sees)
    }
  }
  if (c) stub_hit(0x8002BFC0, "command list without an end");
}

}  // namespace

NuDlCamera NuDlMakeCamera(const Mtx view, float fovy_deg, float aspect, float near_z, float far_z) {
  NuDlCamera cam{};
  MTXCopy(view, cam.view);
  // Nu view = the GX view with z negated (the game's cameras look down +z), as row vectors.
  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 3; ++r) cam.nu_view[c][r] = view[r][c] * (r == 2 ? -1.0f : 1.0f);
    cam.nu_view[c][3] = c == 3 ? 1.0f : 0.0f;
  }
  Mtx inv;
  MTXInverse(view, inv);
  cam.eye[0] = inv[0][3], cam.eye[1] = inv[1][3], cam.eye[2] = inv[2][3];
  cam.near_z = near_z, cam.far_z = far_z;
  cam.tan_y = std::tan(fovy_deg * 0.5f * 3.14159265f / 180.0f);
  cam.tan_x = cam.tan_y * aspect;  // 8040AD40 = 8040AD3C / (height / width)
  return cam;
}

void NuDlSetCamera(const NuDlCamera& cam) {
  g_cam = cam;
  NuLightSetView(cam.view);  // (8014FC6C: LSW1 80340434)
}

namespace {
int g_render_plane = 0;  // DAT_80407D20
}

int NuMtlSetCurrentRenderPlane(int plane) {  // 8013BF4C
  if (unsigned(plane) > 0x17u)
    std::fprintf(stderr, "[numtl] NuMtlSetCurrentRenderPlane out of range: %d\n", plane);  // (ngc_obj line 0x3D9)
  const int old = g_render_plane;
  g_render_plane = plane;
  return old;
}

int NuMtlCurrentRenderPlane() { return g_render_plane; }

void NuDlSetSnapshot(NuGScn& s) {  // (a +0x74 |= 0x8000000 on the display scene, as LSW1 800CA308 does for things.gsc)
  for (Scene* sc : g_scenes)
    if (sc->gscn == &s) sc->flags |= kFlagSnapshot;
}

void NuDlRegisterScene(NuGScn& s) {  // 8012130C
  if (!s.disp) return;
  auto* sc = new Scene;
  sc->gscn = &s;
  sc->d = s.disp;
  sc->cmds = mut(DispCommands(s));
  sc->flags = be32(s.disp + 0x74) & ~kFlagSnapshot;  // (8012130C clears 0x08000000)
  sc->records = std::int32_t(be32(s.disp + 0x10));
  sc->materials = std::int32_t(be32(s.disp + 0x4C));
  for (auto& b : sc->item_bits) b.assign(std::size_t(((sc->records + 3) / 4 + 4) & ~3), 0);
  for (auto& b : sc->mtl_bits) b.assign(std::size_t(((sc->materials + 7) / 8 + 4) & ~3), 0);
  for (NuMtl* m : s.mtls) sc->mtl_by_src[m->src] = m;
  const std::uint8_t* list = Rel(s.disp + 0x54);
  for (int i = 0; i < sc->materials; ++i) {
    MtlRec mr;
    mr.rec = Rel(list + i * 4);
    mr.clip = mut(Rel(mr.rec + 0x0C));
    mr.tail = mut(Rel(mr.rec + 0x18));
    sc->mrecs.push_back(std::move(mr));
  }
  for (int i = 0; i < sc->materials; ++i) g_tails[sc->mrecs[std::size_t(i)].tail] = {sc, i};
  const int n = std::int32_t(be32(s.disp + 0x60));
  const std::uint8_t* r = Rel(s.disp + 0x64);
  sc->ranges.resize(std::size_t(n));
  for (int i = 0; i < n; ++i) {
    SortRange& sr = sc->ranges[std::size_t(i)];
    const std::uint8_t* p = r + i * 0x24;
    sr.key = std::int32_t(be32(p));
    if (g_render_plane != 0) sr.key += g_render_plane * 0x20000;  // (the original adds it in place)
    if (std::getenv("TOT_TRACE_RENDER_PLANE") && g_render_plane != 0 && i == 0)
      std::fprintf(stderr, "[render plane] scene with %d ranges at plane %d (first key %#x)\n", n, g_render_plane,
                   unsigned(sr.key));
    sr.scene = sc;
    sr.list = Rel(p + 4);
    sr.count = be16(p + 0x20);
    sr.first = be16(p + 0x22);
    // Sorted insert: before the first range whose key isn't lower.
    auto at = std::find_if(g_sorted.begin(), g_sorted.end(), [&](SortRange* o) { return !(o->key < sr.key); });
    g_sorted.insert(at, &sr);
  }
  g_scenes.push_back(sc);
  clear_frame(*sc, true);
}

void NuDlUnregisterScene(NuGScn& s) {
  for (auto it = g_scenes.begin(); it != g_scenes.end(); ++it) {
    Scene* sc = *it;
    if (sc->gscn != &s) continue;
    g_sorted.erase(std::remove_if(g_sorted.begin(), g_sorted.end(), [&](SortRange* r) { return r->scene == sc; }),
                   g_sorted.end());
    for (auto& layer : g_layers)
      layer.erase(std::remove_if(layer.begin(), layer.end(), [&](SortRange* r) { return r->scene == sc; }), layer.end());
    for (const MtlRec& m : sc->mrecs) g_tails.erase(m.tail);
    g_scenes.erase(it);
    delete sc;
    return;
  }
}

void NuDlRenderScene(NuGScn& s) {  // 80141204 -> 80122B98
  Scene* sc = nullptr;
  for (Scene* x : g_scenes)
    if (x->gscn == &s) sc = x;
  if (!sc) return;
  if (sc->flags & kFlagItems) {
    std::fprintf(stderr, "[nudlist] Cannot render a display scene twice in a frame\n");
    return;
  }
  NuRenderStateSnapshot(sc->state);  // 801442AC (+0x80)
  // 8011FBD8 (DAT_80407B70 = 1): with portals (+0x1C8, DAT_80407C94 = 1) the portal walk 80131DD0 / 80131A88.
  // (Its other parts, +0x1B4 / +0x1B8 / +0x1BC and 8012FEC4's +0x1C4, are not in the port's scene record.)
  if (s.has_portals) {
    NuPortalItems items;
    items.count = s.bounds_count;
    items.spheres = s.bounds_a;
    items.boxes = s.bounds_b;
    items.always = s.disp ? Rel(s.disp + 0x88) : nullptr;  // (80140254 resolves it: versions > 1, all of them)
    NuPortalWalk(s.portals, items, g_cam);
  }
  cull_items(*sc);
  if (sc->records) sc->flags |= kFlagItems;
  refresh_matrices(*sc);
  const int n = std::int32_t(be32(sc->d + 0x6C));
  const std::uint8_t* inst = Rel(sc->d + 0x70);
  for (int i = 0; i < n; ++i, inst += 0xD0) {
    if (!(be32(inst + 0xB8) & 2) && !g_debug_all_instances) continue;
    // +0xC4: the instance's animation record (LBAI), drawn with its matrix; else its own (+0x40). (The record's
    // matrix is the instance's +0x00 at load; playing the record's animation is not ported yet, so it stays there.)
    float m[4][4];
    if (i < int(s.instAnimOf.size()) && s.instAnimOf[std::size_t(i)] >= 0) read_nu(inst + 0x00, m);
    else read_nu(inst + 0x40, m);
    add_instance(*sc, inst, m);
  }
}

void NuDlSetInstanceAlpha(float alpha, int on) {  // 80124FCC
  g_inst_alpha_flag = std::uint32_t(on);
  if (on) g_inst_alpha = alpha;
}

int NuDlDrawInstance(NuGScn& s, const std::uint8_t* inst, const float m[4][4]) {  // 801230AC (one instance)
  for (Scene* sc : g_scenes)
    if (sc->gscn == &s) return add_instance(*sc, inst, m) ? 1 : 0;
  return 0;
}

void NuDlDrawSkinned(NuGScn& s, const std::uint8_t* inst, const float m[4][4], const float (*palette)[4][4],
                     const float* morph) {  // 801230AC with flag 2
  SkinArgs a;
  a.palette = palette;
  a.morph = morph;
  for (Scene* sc : g_scenes)
    if (sc->gscn == &s) {
      add_instance(*sc, inst, m, &a);
      return;
    }
}

int NuDlFrustumTest(float far_z, const float mn[3], const float mx[3], const float m[4][4]) {  // 8013B024
  return frustum_test(far_z, mn, mx, m);
}

// 8012F238(r, p, m): the sphere (p through m, then the Nu view LSW1 801B1638) against the view: true when outside. In
// view space: near / far (LSW1 803132B0 / LSW1 803132B4) grown by r, then the four side planes LSW1 801B1878 (8011AEE4; built by
// 8012E6B4 from the camera: (z tan_x -+ x) k, k = 1 / sqrt(tan_x^2 + 1), and (z sin +- y cos) for the vertical
// half angle) each at least -r.
bool NuViewSphereOutside(float r, const float p[3], const float m[4][4]) {
  float M[4][4];
  if (m) nu_mul(m, g_cam.nu_view, M);
  else std::memcpy(M, g_cam.nu_view, sizeof M);
  float v[3];
  nu_xform(M, p, v);
  if (!(0.0f <= v[2] - g_cam.near_z + r) || !(0.0f <= g_cam.far_z - v[2] + r)) return true;  // DAT_LSW1 80190E54
  const float kx = 1.0f / std::sqrt(g_cam.tan_x * g_cam.tan_x + 1.0f);
  const float ky = 1.0f / std::sqrt(g_cam.tan_y * g_cam.tan_y + 1.0f);  // cos of the half angle
  const float d[4] = {(v[2] * g_cam.tan_x - v[0]) * kx, (v[2] * g_cam.tan_x + v[0]) * kx,
                      (v[1] + v[2] * g_cam.tan_y) * ky, (v[2] * g_cam.tan_y - v[1]) * ky};
  return !(-r <= d[0] && -r <= d[1] && -r <= d[2]) || d[3] < -r;
}

int NuDlFlushViewport() {  // 80121080
  std::vector<SortRange*> layer;
  for (SortRange* r : g_sorted) {
    if (r->scene->flags & kFlagSnapshot) {
      // A snapshot scene (things.gsc, LSW1 800CA308): with instances added this frame (+0x74 & 0x40000000), a copy of
      // each block's commands appended since the last flush (+0x10 .. +0x14) goes into this layer; the block's list
      // is then emptied (+0x14 = +0x10) and its state cache reset (+0x1E, +0x20, +0x24..+0x28 = -1; +0x08 0, +0x14
      // -1), so what is added later (the 2D pass's HUD icons) goes into a later layer. The scene's own range is
      // never filed.
      if (r->scene->flags & kFlagInstances) {
        g_snaps.emplace_back();
        SortRange& c = g_snaps.back();
        c.key = r->key, c.scene = r->scene, c.queued = true, c.is_snap = true;
        Scene& sc = *r->scene;
        for (int i = 0; i < r->count; ++i) {
          const int mi = r->list ? r->first + i : r->dyn[std::size_t(i)];
          MtlRec& mr = sc.mrecs[std::size_t(mi)];
          if (mr.build.empty()) continue;
          c.snap.emplace_back(mi, std::move(mr.build));
          mr.build.clear();
          mr.state = BlockState{};
        }
        layer.push_back(&c);
      }
      continue;
    }
    if (!r->queued && (r->scene->flags & (kFlagItems | kFlagInstances))) {
      layer.push_back(r);
      r->queued = true;
    }
  }
  if (layer.empty()) return -1;
  g_layers.push_back(std::move(layer));
  g_layer_draw.resize(g_layers.size());
  return int(g_layers.size()) - 1;
}

int NuDlFlushViewportDraw(void (*draw)()) {
  g_layers.emplace_back();
  g_layer_draw.resize(g_layers.size());
  g_layer_draw.back() = draw;
  return int(g_layers.size()) - 1;
}

void NuDlSetLayerDraw(int layer, void (*draw)()) {
  if (layer < 0 || layer >= int(g_layers.size())) return;
  g_layer_draw.resize(g_layers.size());
  g_layer_draw[std::size_t(layer)] = draw;
}

void NuDlUpdate() {  // 80124154
  // (80120594: dynamic materials, none yet.)
  for (Scene* sc : g_scenes) {
    if (sc->flags & kFlagItems) apply_items(*sc);
    if (sc->flags & (kFlagItems | kFlagInstances)) apply_materials(*sc);
  }
  hook_dynamic_lists();
}

void NuDlRun(int layer) {  // 8012430C
  if (layer < 0 || layer >= int(g_layers.size())) return;
  if (std::size_t(layer) < g_layer_draw.size() && g_layer_draw[std::size_t(layer)]) g_layer_draw[std::size_t(layer)]();
  for (SortRange* r : g_layers[std::size_t(layer)]) {
    if (r->is_snap) run_snapshot_range(*r);
    else if (r->list) run_list(r->list);
    else run_dynamic_range(*r);
  }
}

void NuDlRunAll() {
  const int post = NuRndrPostAfterLayer();
  if (post == -1) NuJointShadowsRun(true);  // 8013CE34: LSW1 8002E4D8 for a post record (in record order)
  for (int i = 0; i < int(g_layers.size()); ++i) {
    NuDlRun(i);
    if (i == post) NuJointShadowsRun(true);
  }
}

const NuDlCamera& NuDlCurrentCamera() { return g_cam; }

void NuDlRegisterDynamicMaterial(NuMtl& m, int key) {  // 80124430 + 80120594's insertion
  if (g_dyn_index.count(&m)) return;
  if (!g_dyn) {
    g_dyn = new Scene;
    g_scenes.push_back(g_dyn);
  }
  SortRange* range = nullptr;
  for (SortRange& r : g_dyn_ranges)
    if (r.key == key) range = &r;
  if (!range) {
    if (g_dyn_ranges.size() >= 0x40)  // (line 0x5CE)
      std::fprintf(stderr, "[nudlist] Max number of available sort priorities reached\n");
    g_dyn_ranges.emplace_back();
    range = &g_dyn_ranges.back();
    range->key = key;
    range->scene = g_dyn;
    // After the ranges with a lower key, before the first that isn't lower.
    auto at = std::find_if(g_sorted.begin(), g_sorted.end(), [&](SortRange* o) { return !(o->key < key); });
    g_sorted.insert(at, range);
  }
  const int i = int(g_dyn->mrecs.size());
  g_dyn->mrecs.emplace_back();
  g_dyn_mtls.push_back(&m);
  g_dyn_index[&m] = i;
  range->dyn.push_back(i);
  range->count = int(range->dyn.size());
  ++g_dyn->materials;
}

void NuDlDrawDynamic(NuMtl& m, const std::uint8_t* geom) {  // 8013DAC8's end
  auto it = g_dyn_index.find(&m);
  if (it == g_dyn_index.end()) return;
  MtlRec& mr = g_dyn->mrecs[std::size_t(it->second)];
  g_dyn->flags |= kFlagInstances;
  state_cmds(mr, NuRenderStateGlobal());  // 80143F1C(.., &DAT_LSW1 803127F0)
  DynCmd t;
  t.op = NUDL_TRANSFORM_REF;
  MTXCopy(g_cam.view, t.mtx);  // 801431F4: view x identity (DAT_LSW1 801B0F08)
  DynCmd g;
  g.op = NUDL_GEOMCALL;
  g.payload = geom;
  mr.build.push_back(t);
  mr.build.push_back(g);
}

void NuDlEndFrame() {  // 80124218
  for (Scene* sc : g_scenes) {
    sc->cur ^= 1;
    clear_frame(*sc, false);
  }
  g_layers.clear();
  g_layer_draw.clear();
  g_snaps.clear();  // (the copies live in the frame's buffer)
  for (SortRange* r : g_sorted) r->queued = false;
  g_last = g_stats;
  g_stats = NuDlStats{};
  NuLightFrameEnd();     // (the per-frame buffer)
  NuGeomSkinFrameEnd();  // (the skinned copies live in it too)
  g_faceon_cur = (g_faceon_cur + 1) % kFaceOnFrames;  // (the face-on quads too: kept a few frames, then freed)
  for (FaceOnBuf& b : g_faceon[g_faceon_cur]) NuGeomForget(b.base, b.size);
  g_faceon[g_faceon_cur].clear();
}

const NuDlStats& NuDlLastStats() { return g_last; }

void NuDlCheckReport() {
  if (g_check)
    std::fprintf(stderr, "[nudlist] check: %ld boxes rejected by 8013B024, %ld of them not outside one plane of the GX "
                 "view frustum\n", g_check_rejected, g_check_wrong);
}

void NuDlSetForcedLod(int k) { g_forced_lod = k; }

}  // namespace tot
