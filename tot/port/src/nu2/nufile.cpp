#include "nu2/nufile.hpp"

#include "platform/gcm_disc.hpp"
#include "tot/port.hpp"

namespace tot {

int NuFileSize(const char* name) {
  if (!name || !*name) return -1;
  const GcmDisc::File* f = Disc().find(name);
  return f ? int(f->size) : -1;
}

int NuFileLoadBuffer(const char* name, void* dst, int max) {  // 80110E90
  // (DAT_80401978: an open pack is searched first (fn_80111630); none is open at boot.)
  const GcmDisc::File* f = name && *name ? Disc().find(name) : nullptr;
  if (!f) return 0;  // (nufile_ngc_8011A748: the file is not on the disc)
  const int size = int(f->size);
  if (max < size || size == 0) return 0;
  return int(Disc().image().read_at(f->offset, dst, std::size_t(size)));
}

}  // namespace tot
