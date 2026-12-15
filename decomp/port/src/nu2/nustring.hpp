// nu2api nucore/nustring.c (port, the parts used so far).
#pragma once
#include <string>

namespace lsw {

// 80007900 NuStrChangeExt: the name with its extension replaced by ext (3 characters; the original
// writes exactly three after the dot). A name with no extension after its last '/' or '\' gets "." + ext.
std::string NuStrChangeExt(const char* name, const char* ext);
// 80007DA4: case-folded compare (80008074 folds a-z), 0 = equal; null a = -1, null b = 1.
int NuStrICmp(const char* a, const char* b);
// 80007CA8: case-folded substring search, null when not found.
const char* NuStrIStr(const char* s, const char* sub);

}  // namespace lsw
