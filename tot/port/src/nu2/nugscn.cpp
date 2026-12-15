#include "nu2/nugscn.hpp"

#include "nu2/nufile.hpp"
#include "nu2/numemfile.hpp"
#include "tot/port.hpp"

#include <cstdio>

namespace tot {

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
      case 0x484E4942: {  // "HNIB": a count, then that many offsets (relocated by the name table's address)
        s->binhCount = f.readInt();
        s->binhTable = f.pos;
        f.seek(s->binhCount * 4, 1);  // (the original relocates each: name table + offset)
        s->binhList = f.pos;
        f.seek(s->binhCount * 4, 1);
        s->binhCount = 0;  // (the 0NIB blocks that follow fill the list again)
        break;
      }
      case 0x304E4942:  // "0NIB": one entry of the HNIB list = this block's data
        ++s->binhCount;
        break;
      case 0x30545353: stub_hit(0x8013F9AC, "NuGScnRead: 0TSS"); break;
      case 0x3030534D: stub_hit(0x8013EF60, "NuGScnRead: 00SM"); break;
      case 0x30534154: stub_hit(0x8013F0A4, "NuGScnRead: 0SAT"); break;
      case 0x33414C41: {  // "3ALA" (TOT-only: LSW1 had BILA): the animation library's offset table
        s->animCount = std::int16_t(f.readInt());
        f.readInt();
        s->animLib = f.pos;
        if (s->animCount > 0) stub_hit(0x80135248, "NuGScnRead: 3ALA animations");
        break;
      }
      case 0x30545354: stub_hit(0x80140108, "NuGScnRead: 0TST (textures)"); break;
      case 0x42494C41: stub_hit(0x8013F478, "NuGScnRead: BILA (NuGScnReadAnims)"); break;
      case 0x44494E49: stub_hit(0x80135768, "NuGScnRead: DINI"); break;
      case 0x50534241: stub_hit(0x80119804, "NuGScnRead: PSBA / ONYD / TDKN"); break;
      case 0x4C42544E: {  // "LBTN": the name table
        const int n = f.readInt();
        s->names = f.pos;
        f.seek(n, 1);
        break;
      }
      case 0x4C424149: stub_hit(0x8013F2E4, "NuGScnRead: LBAI"); break;
      case 0x4F4E5944: stub_hit(0x80119804, "NuGScnRead: PSBA / ONYD / TDKN"); break;
      case 0x53444E42: {  // "SDNB"
        const int a = f.readInt(), b = f.readInt();
        if (a < 0) {
          s->bdnsCount0 = 0, s->bdnsCount1 = b, s->bdnsA = -1, s->bdnsB = f.pos, s->bdnsPacked = true;
        } else {
          f.readInt(), f.readInt();
          s->bdnsCount0 = b, s->bdnsA = f.pos;
          f.seek(b * 16, 1);
          s->bdnsCount1 = b, s->bdnsB = f.pos;
        }
        f.seek(s->bdnsCount1 * 32, 1);
        break;
      }
      case 0x50534944:  // "PSID": the display scene
        std::fprintf(stderr, "Reading Display Scene.....\n");
        s->display = f.pos;
        stub_hit(0x80140254, "NuGScnRead: PSID (the display scene)");
        break;
      case 0x54444B4E: stub_hit(0x80119804, "NuGScnRead: PSBA / ONYD / TDKN"); break;
      case 0x54524F50: stub_hit(0x8013F7A0, "NuGScnRead: TROP"); break;
      default: break;  // (e.g. "2OND": no case in TOT's reader)
    }
    NuFileendBlockRead(f);
    s->blocks.back().second = f.pos - start;
  }
  NuFileendBlockRead(f);
  return s;
}

}  // namespace tot
