// nu2api nucore/nustring.c (port, the parts used so far).
#pragma once

namespace tot {

// 80117208: case-folded compare (80117564 folds a-z), 0 = equal; null a = -1, null b = 1.
int NuStrICmp(const char* a, const char* b);
// 8011710C: case-folded substring search, null when not found.
const char* NuStrIStr(const char* s, const char* sub);
// 801174E8: decimal with an optional leading '-', up to the first non-digit.
int NuStrAToI(const char* s);

}  // namespace tot
