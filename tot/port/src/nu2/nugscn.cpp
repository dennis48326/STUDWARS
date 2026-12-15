#include "nu2/nugscn.hpp"

#include "nu2/nufile.hpp"
#include "nu2/numemfile.hpp"
#include "tot/port.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace tot {

namespace {

const std::uint8_t* g_textures[kTexSlots] = {};  // DAT_80403A70 (DAT_80403A6C slots)

constexpr std::uint32_t kAni4 = 0x414E4934, kAni3 = 0x414E4933;

// 8013C1A8: textures (0TST). {count, count x 0x3C-byte headers, image data}; each header's mip offsets (+0xC, +0xA of
// them) and TLUT offset (+0x38) resolved in place, then registered (NuTexCreate) and the id kept.
void read_textures(NuMemFile& f, NuGScn& s) {
  const int count = f.readInt();
  s.texHeaders = f.addr();  // +0x08
  s.tids.assign(std::size_t(std::max(0, count)), 0);  // +0x00 (count x 4 from the scene heap, cleared), +0x04
  for (int i = 0; i < count; ++i) s.tids[std::size_t(i)] = NuTexCreate(s.texHeaders + i * 0x3C);
}

// 8013EF60: materials (00SM). {count, unused, count x 0x124 bytes}: +0xFC texture index -> id (-1 -> none); then
// +0xB4 next material index -> material (-1 -> none).
void read_materials(NuMemFile& f, NuGScn& s) {
  const int count = f.readInt();
  f.readInt();
  s.mtls.assign(std::size_t(std::max(0, count)), nullptr);
  s.mtlStorage.clear();
  for (int i = 0; i < count; ++i) {
    auto m = std::make_unique<NuMtl>();
    m->src = f.addr();
    m->index = i;
    const std::int32_t t = std::int32_t(be32(m->src + 0xFC));
    if (t == -1) m->tid = 0;
    else if (t >= 0 && t < int(s.tids.size())) m->tid = s.tids[std::size_t(t)];
    else std::fprintf(stderr, "[nugscn] material %d: texture %d of %zu\n", i, t, s.tids.size());
    s.mtls[std::size_t(i)] = m.get();
    s.mtlStorage.push_back(std::move(m));
    f.seek(0x124, 1);
  }
  for (NuMtl* m : s.mtls) {
    const std::int32_t n = std::int32_t(be32(m->src + 0xB4));
    if (n >= 0 && n < count) m->next = s.mtls[std::size_t(n)];
    else if (n != -1) std::fprintf(stderr, "[nugscn] material %d: next %d of %d\n", m->index, n, count);
  }
}

// 8013F9AC: splines (0TSS). {count, size of the records}, then per spline an 8-byte record {s16 point count, (s16),
// name offset into LBTN} followed by its points (count x 12).
void read_splines(NuMemFile& f, NuGScn& s) {
  const int n = f.readInt();
  const int size = f.readInt();
  const std::uint8_t* rec = f.addr();
  f.seek(size, 1);
  if (!s.names) std::fprintf(stderr, "[nugscn] spline set before the name table\n");
  s.splines.assign(std::size_t(std::max(0, n)), NuSpline{});
  for (NuSpline& sp : s.splines) {
    sp.count = std::int16_t(be16(rec));
    sp.name = reinterpret_cast<const char*>(s.names) + be32(rec + 4);
    rec += 8;
    sp.points = rec;  // (the name -> stride table is null: stride 12, the points stay behind their record)
    rec += sp.count * 12;
  }
}

// 8013F0A4: texture animations (0SAT). {count, unused, count x 0x20, pool size, the shorts pool}.
void read_tex_anims(NuMemFile& f, NuGScn& s) {
  const int count = f.readInt();
  f.readInt();
  const std::uint8_t* recs = f.addr();
  f.seek(count * 0x20, 1);
  f.readInt();
  const std::uint8_t* pool = f.addr();
  s.texAnims.assign(std::size_t(std::max(0, count)), NuTexAnim{});
  for (int i = 0; i < count; ++i) {
    const std::uint8_t* r = recs + i * 0x20;
    NuTexAnim& a = s.texAnims[std::size_t(i)];
    const std::uint8_t* fr = pool + std::int32_t(be32(r + 8)) * 2;
    const int n = std::int16_t(be16(r + 0xC));
    for (int k = 0; k < n; ++k) {
      const int t = std::int16_t(be16(fr + k * 2));
      a.frames.push_back(std::int16_t(t >= 0 && t < int(s.tids.size()) ? s.tids[std::size_t(t)] : 0));
    }
    a.name = reinterpret_cast<const char*>(s.names) + be32(r + 0x18);
    a.script = reinterpret_cast<const char*>(s.names) + be32(r + 0x1C);
    const int m = std::int32_t(be32(r + 0x10));
    a.mtl = m >= 0 && m < int(s.mtls.size()) ? s.mtls[std::size_t(m)] : nullptr;
  }
  if (count > 0) stub_hit(0x80126DD0, "texture animation programs (80126D7C / 80126DD0 / 80126EF8)");
}

// 8013F2E4: instance animations (LBAI). {count, unused, count x 0x60}; display instances with +0xC4 != -1 point at
// their record (the instance's matrix copied into it), then count x 0x40 for the matrices (+0x50).
void read_inst_anims(NuMemFile& f, NuGScn& s) {
  s.instAnimCount = std::int16_t(f.readInt());  // (stored as a short at +0x48)
  f.readInt();
  s.instAnims = f.addr();
  const int n = DispInstanceCount(s);
  const std::uint8_t* inst = DispInstances(s);
  s.instAnimOf.assign(std::size_t(std::max(0, n)), -1);
  for (int i = 0; inst && i < n; ++i) {
    const std::int32_t k = std::int32_t(be32(inst + i * 0xD0 + 0xC4));
    if (k == -1) continue;
    if (k < 0 || k >= s.instAnimCount) {
      std::fprintf(stderr, "[nugscn] instance %d: animation record %d of %d\n", i, k, s.instAnimCount);
      continue;
    }
    s.instAnimOf[std::size_t(i)] = k;
  }
}

// 8013F478 NuGScnReadAnims (BILA, as LSW1's 80028860) / the 3ALA case: {count, unused, count x -> animation}.
void read_anims(NuMemFile& f, NuGScn& s, bool ani4) {
  const int count = ani4 ? std::int16_t(f.readInt()) : f.readInt();
  f.readInt();
  const std::uint8_t* arr = f.addr();
  s.animsAni4 = ani4;
  s.anims.assign(std::size_t(std::max(0, count)), nullptr);
  for (int i = 0; i < count; ++i) {
    const std::uint8_t* a = Rel(arr + i * 4);
    s.anims[std::size_t(i)] = a;
    // 80135248 (NuAnimAni4Relocate, = LSW1 8002163C): an "ANI4"'s offsets +0x24..+0x38 are relative to the
    // animation itself (resolved on use); an "ANI3" is rebased by its own +4.
    if (a && ani4 && be32(a) != kAni4 && be32(a) != kAni3)
      std::fprintf(stderr, "[nugscn] 3ALA animation %d: tag %08X\n", i, be32(a));
  }
}

// 80119804: PSBA / ONYD / TDKN.
NuRelocBlob read_blob(NuMemFile& f) {
  NuRelocBlob b;
  const std::uint8_t* p = f.addr();
  const std::uint8_t* table = p + std::int32_t(be32(p));
  b.fixups = std::int32_t(be32(table));
  b.data = p + 4;
  return b;
}

// 8013F7A0: the portal set (TROP), as LSW1's 80028B88.
void read_portals(NuMemFile& f, NuGScn& s) {
  NuPortalSet& ps = s.portals;
  f.readInt();
  ps.portal_count = f.readShort();
  ps.room_count = f.readShort();
  ps.list_a_count = f.readShort();
  ps.plane_count = f.readShort();
  ps.vert_count = f.readShort();
  ps.list_b_count = f.readShort();
  // (+0xE4 = 0x100)
  ps.list_a = f.addr(), f.seek(ps.list_a_count * 2, 1);
  ps.planes = f.addr(), f.seek(ps.plane_count * 16, 1);
  ps.list_b = f.addr(), f.seek(ps.list_b_count * 2, 1);
  ps.verts = f.addr(), f.seek(ps.vert_count * 12, 1);
  ps.rooms = f.addr(), f.seek(ps.room_count * 0x18, 1);
  ps.portals = f.addr(), f.seek(ps.portal_count * 0x20, 1);
  s.hasPortals = true;
}

}  // namespace

int NuTexCreate(const std::uint8_t* header) {  // 8013C1A8 -> 8014B83C
  for (int i = 0; i < kTexSlots; ++i)
    if (!g_textures[i]) {
      g_textures[i] = header;
      return i + 1;
    }
  std::fprintf(stderr, "No textures left\n");
  return 0;  // (-1 + 1)
}

const std::uint8_t* NuTexHeader(int id) { return id >= 1 && id <= kTexSlots ? g_textures[id - 1] : nullptr; }

void NuTexDestroy(int id) {
  if (id >= 1 && id <= kTexSlots) g_textures[id - 1] = nullptr;
}

NuGScn::~NuGScn() {
  for (int id : tids) NuTexDestroy(id);
}

std::string NuStrChangeExt(const char* name, const char* ext) {  // 80116CA8
  std::string s = name ? name : "";
  if (!name || !ext) return s;
  const std::size_t dot = s.rfind('.');
  const std::size_t slash = s.rfind('/'), back = s.rfind('\\');
  std::size_t sep = std::string::npos;
  if (slash != std::string::npos) sep = slash;
  if (back != std::string::npos && (sep == std::string::npos || back > sep)) sep = back;
  if (dot != std::string::npos && (sep == std::string::npos || dot > sep))
    return s.substr(0, dot + 1) + std::string(ext).substr(0, 3);
  return s + "." + ext;  // (DAT_80210204 = ".")
}

NuGScn* NuGScnLoad(const char* path, int copies) {  // 8013FF10
  const std::string name = NuStrChangeExt(path, "csc");  // (DAT_80214150)
  const int size = NuFileSize(name.c_str());  // 80110D38 (-1: missing)
  if (size <= 0) return nullptr;
  auto* s = new NuGScn;
  s->path = name;
  s->data.resize(std::size_t(size));
  if (NuFileLoadBuffer(name.c_str(), s->data.data(), size) != size) {
    delete s;
    return nullptr;
  }
  NuGScnRead(s);
  if (copies > 1) stub_hit(0x80121480, "scene record copies (NuGScnLoad with copies > 1)");
  return s;
}

NuGScn* NuGScnRead(NuGScn* s) {  // 80140B20
  NuMemFile f{s->data.data(), int(s->data.size()), 0};  // NuMemFileOpen 80114A4C
  NuFileBeginBlkRead(f, 0x3032554E);  // "02UN"
  s->version = f.readInt();
  f.readInt();
  if (s->version < 2) std::fprintf(stderr, "Scene file out of date. Reconvert: %s\n", s->path.c_str());
  if (s->version > 2) std::fprintf(stderr, "Rebuild code. Executable out of date\n");
  for (std::uint32_t tag; (tag = NuFileBeginBlkRead(f, 0)) != 0;) {
    s->blocks.push_back({tag, 0});
    const int start = f.pos - 8;
    switch (tag) {
      case 0x484E4942: {  // "HNIB": a count, then that many name offsets (+ the name table), then the 0NIB list
        s->binhCount = f.readInt();
        s->binhTable = f.addr();
        f.seek(s->binhCount * 4, 1);
        s->binh.clear();  // +0x11C = here
        f.seek(s->binhCount * 4, 1);
        s->binhCount = 0;  // (each 0NIB that follows adds itself)
        break;
      }
      case 0x304E4942:  // "0NIB"
        s->binh.push_back(f.addr());
        ++s->binhCount;
        break;
      case 0x30545353: read_splines(f, *s); break;      // "0TSS" 8013F9AC
      case 0x3030534D: read_materials(f, *s); break;    // "00SM" 8013EF60
      case 0x30534154: read_tex_anims(f, *s); break;    // "0SAT" 8013F0A4
      case 0x33414C41: read_anims(f, *s, true); break;  // "3ALA" (TOT)
      case 0x30545354: read_textures(f, *s); break;     // "0TST" 80140108
      case 0x42494C41: read_anims(f, *s, false); break; // "BILA" 8013F478
      case 0x44494E49:  // "DINI" 80135768: {count, unused, data}
        s->diniCount = f.readInt();
        f.readInt();
        s->dini = f.addr();
        break;
      case 0x50534241: s->psba = read_blob(f); break;   // "PSBA"
      case 0x4C42544E: {  // "LBTN": the name table
        const int n = f.readInt();
        s->names = f.addr();
        f.seek(n, 1);
        break;
      }
      case 0x4C424149: read_inst_anims(f, *s); break;   // "LBAI" 8013F2E4
      case 0x4F4E5944: s->onyd = read_blob(f); break;   // "ONYD"
      case 0x53444E42: {  // "SDNB"
        const int a = f.readInt(), b = f.readInt();
        if (a < 0) {
          s->boundsCount0 = 0, s->boundsCount = b, s->boundsA = nullptr, s->boundsB = f.addr(), s->boundsPacked = true;
        } else {
          f.readInt(), f.readInt();
          s->boundsCount0 = b, s->boundsA = f.addr();
          f.seek(b * 16, 1);
          s->boundsCount = b, s->boundsB = f.addr();
        }
        f.seek(s->boundsCount * 32, 1);
        break;
      }
      case 0x50534944:  // "PSID": the display scene (80140254: its offsets resolved, materials compiled, registered)
        if (std::getenv("TOT_OSREPORT")) std::fprintf(stderr, "Reading Display Scene.....\n");
        s->disp = f.addr();
        stub_hit(0x80140254, "NuGScnRead: PSID (display scene set-up: materials, display lists)");
        break;
      case 0x54444B4E: s->tdkn = read_blob(f); break;   // "TDKN"
      case 0x54524F50: read_portals(f, *s); break;      // "TROP" 8013F7A0
      default: break;  // (e.g. "2OND": no case in TOT's reader)
    }
    NuFileendBlockRead(f);
    s->blocks.back().second = f.pos - start;
  }
  NuFileendBlockRead(f);
  return s;
}

}  // namespace tot
