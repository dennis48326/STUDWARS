// nu2api nu3d/ngc/ngc_mtl.c: the texture table (8021FCB0, 0x400 slots, cleared at 80031874's init).
#include "nu2/ngc_tex.hpp"

#include <cstdio>

namespace lsw {

namespace {
const std::uint8_t* g_textures[0x400] = {};
}

int NuTexCreate(const std::uint8_t* header) {  // 80024F44 -> 80033F30
  for (int i = 0; i < 0x400; ++i)
    if (!g_textures[i]) {
      g_textures[i] = header;
      return i + 1;
    }
  std::fprintf(stderr, "[ngc_mtl] No textures left\n");  // OSPanic, line 0xB84
  return 0;
}

const std::uint8_t* NuTexHeader(int id) { return id >= 1 && id <= 0x400 ? g_textures[id - 1] : nullptr; }

void NuTexDestroy(int id) {
  if (id >= 1 && id <= 0x400) g_textures[id - 1] = nullptr;
}

}  // namespace lsw
