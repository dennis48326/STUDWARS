// nu2api nucore/nustring.c (port). These are byte-identical to LSW1's (tot/analysis/lsw1_match.tsv: "same"), so
// the code follows Stud Wars' port of them; the addresses are TOT's.
#include "nu2/nustring.hpp"

namespace tot {

namespace {
int fold(int c) { return (c >= 'a' && c <= 'z') ? c - 0x20 : c; }  // 80117564
}  // namespace

int NuStrICmp(const char* a, const char* b) {  // 80117208
  if (!a) return -1;
  if (!b) return 1;
  for (;; ++a, ++b) {
    const int x = fold(static_cast<unsigned char>(*a)), y = fold(static_cast<unsigned char>(*b));
    if (x > y) return 1;
    if (x < y) return -1;
    if (!x || !y) return 0;
  }
}

const char* NuStrIStr(const char* s, const char* sub) {  // 8011710C
  for (; *s; ++s) {
    const char *p = s, *q = sub;
    while (*q && *p && fold(static_cast<unsigned char>(*p)) == fold(static_cast<unsigned char>(*q))) ++p, ++q;
    if (!*q) return s;
  }
  return nullptr;
}

int NuStrAToI(const char* s) {  // 801174E8 (TOT's: LSW1's 80008000 changed slightly, same behaviour)
  int sign = 0, v = 0;
  int c = static_cast<signed char>(*s++);
  if (c == '-') sign = -1, c = static_cast<signed char>(*s++);
  while (unsigned(c - '0') < 10) v = v * 10 + c - '0', c = static_cast<signed char>(*s++);
  return sign ? v * sign : v;
}

}  // namespace tot
