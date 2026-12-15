// nu2api nucore/nufile.c (port, the parts used so far). TOT's file layer sits at 8011xxxx (LSW1: 8000xxxx).
#pragma once

namespace tot {

// 80110E90: the whole file into dst; bytes loaded, 0 when missing, empty or larger than max. (Pack files
// (DAT_80401978, fn_80111630) and the other handle kinds are not ported yet: logged.)
int NuFileLoadBuffer(const char* name, void* dst, int max);
// The size of a disc file, -1 when missing (PC helper over the FST).
int NuFileSize(const char* name);

}  // namespace tot
