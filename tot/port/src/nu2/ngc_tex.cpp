#include "nu2/ngc_tex.hpp"

#include <cstdio>

namespace tot {

namespace {
const std::uint8_t* g_textures[kTexSlots] = {};
}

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

}  // namespace tot
