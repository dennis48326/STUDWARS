// nu2api nucore/nustring.c (port).
#include "nu2/nustring.hpp"

namespace lsw {

std::string NuStrChangeExt(const char* name, const char* ext) {  // 80007900
  std::string s = name ? name : "";
  if (!name || !ext) return s;
  const std::size_t dot = s.rfind('.');
  const std::size_t slash = s.rfind('/'), back = s.rfind('\\');
  std::size_t sep = std::string::npos;
  if (slash != std::string::npos) sep = slash;
  if (back != std::string::npos && (sep == std::string::npos || back > sep)) sep = back;
  if (dot != std::string::npos && (sep == std::string::npos || dot > sep))
    return s.substr(0, dot + 1) + std::string(ext).substr(0, 3);  // pcVar5[1..3] = ext[0..2], then NUL
  return s + "." + ext;  // DAT_8018DA4C = "."
}

namespace {
int fold(int c) { return (c >= 'a' && c <= 'z') ? c - 0x20 : c; }  // 80008074
}  // namespace

int NuStrICmp(const char* a, const char* b) {  // 80007DA4
  if (!a) return -1;
  if (!b) return 1;
  for (;; ++a, ++b) {
    const int x = fold(static_cast<unsigned char>(*a)), y = fold(static_cast<unsigned char>(*b));
    if (x > y) return 1;
    if (x < y) return -1;
    if (!x || !y) return 0;
  }
}

const char* NuStrIStr(const char* s, const char* sub) {  // 80007CA8
  for (; *s; ++s) {
    const char *p = s, *q = sub;
    while (*q && *p && fold(static_cast<unsigned char>(*p)) == fold(static_cast<unsigned char>(*q))) ++p, ++q;
    if (!*q) return s;
  }
  return nullptr;
}

}  // namespace lsw
