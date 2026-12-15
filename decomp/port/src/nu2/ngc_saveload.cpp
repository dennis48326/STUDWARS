// See ngc_saveload.hpp.
#include "nu2/ngc_saveload.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"

#include <aurora/card.h>
#include <dolphin/card.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

CardStatus g_card;
int g_card_slot_used[3] = {};
std::uint32_t g_card_slot_value[3] = {};

namespace {

constexpr const char* kFileName = "FILE_V6";  // 80193B70
constexpr int kImageSize = 0x6000, kSlotSize = 0x1C04, kSlots = 0x64C, kChecksum = kSlots + 3 * kSlotSize;

alignas(32) std::uint8_t g_image[kImageSize];  // 802935A0
std::uint8_t g_comments[0x40];                 // 80293560 / 80293580
std::uint8_t g_icon[0x400], g_tlut[0x200];     // 802995A0 / 802999A0
CARDFileInfo g_fileinfo;                       // 80299BA0
CARDStat g_stat;                               // 80299BB4
bool g_sdk_init = false;                       // DAT_80408244
std::string g_icon_name;                       // DAT_80408248
int g_reported = 0;                            // DAT_8040824C

int g_dirty = 0;      // DAT_8040A430: probe again from MOUNT
int g_state = 0;      // DAT_8040A434
int g_probe = 0;      // DAT_8040A438
int g_last_probe = 0; // DAT_8040A43C
int g_result = 0;     // DAT_8040A440
int g_cb_done = 0;    // DAT_8040A444
int g_cb_result = 0;  // DAT_8040A448
int g_broken = 0;     // DAT_8040A44C
int g_mounted = 0;    // DAT_8040A450
int g_formatted = 0;  // DAT_8040A454
int g_open = 0;       // DAT_8040A458
int g_read = 0;       // DAT_8040A45C
int g_corrupt = 0;    // DAT_8040A460
s32 g_mem_size = 0, g_sector = 0;   // DAT_8040A464 / A468
s32 g_free_bytes = 0, g_free_files = 0;  // DAT_8040A46C / A470
int g_had_serial = 0, g_has_serial = 0;  // DAT_8040A474 / A480
u64 g_old_serial = 0, g_serial = 0;      // DAT_8040A478 / A488
int g_new_mount = 0;                     // DAT_8040A490
int g_op_slot = 0;                       // DAT_8040A494
void* g_op_buf = nullptr;                // DAT_8040A498
int g_op_size = 0;                       // DAT_8040A49C
std::uint32_t g_op_value = 0;            // DAT_8040A4A0

void put32(std::uint8_t* p, std::uint32_t v) { p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v); }

void cb(s32, s32 result) {  // 80043040
  g_cb_done = 1;
  g_cb_result = result;
}

void detach(s32, s32) {  // 80042FC8
  if (g_open) {
    CARDClose(&g_fileinfo);
    g_read = g_open = g_corrupt = 0;
  }
  if (g_mounted) CARDUnmount(0);
  g_corrupt = g_mounted = g_formatted = g_open = g_read = 0;
}

// The SDK result -> error state ladder repeated through the driver.
void error_state(int r) {
  switch (r) {
    case CARD_RESULT_BROKEN: g_state = 0x17; break;
    case CARD_RESULT_FATAL_ERROR: g_state = 0x15; break;
    case CARD_RESULT_ENCODING: g_state = 0x1A; break;
    case CARD_RESULT_NOCARD: g_state = 0x16; break;
    case CARD_RESULT_IOERROR: g_state = 0x18; break;
    case CARD_RESULT_WRONGDEVICE: g_state = 0x19; break;
    default: break;
  }
}

// The pattern of the "wait for the callback" states: -1 while waiting, 1 done, 0 error.
int wait_cb() {
  if (!g_cb_done) return -1;
  g_result = g_cb_result;
  if (g_cb_result == 0) return 1;
  error_state(g_cb_result);
  return 0;
}

int start(int r) {  // an async call's start result: 1 started, 0 error
  g_result = r;
  if (r == 0) return 1;
  error_state(r);
  return 0;
}

std::uint32_t checksum(int end) {
  std::uint32_t s = 0xDEADBEEF;  // -0x21524111
  for (int i = 0; i < end; ++i) s += g_image[i];
  return s;
}

int mount() {  // 80041388
  g_broken = 0;
  if (g_probe != 0) return error_state(g_probe), 0;
  g_cb_done = 0;
  static std::vector<std::uint8_t> work(CARD_WORKAREA_SIZE);  // 80289560
  if (!start(CARDMountAsync(0, work.data(), detach, cb))) return 0;
  g_card_slot_used[0] = g_card_slot_used[1] = g_card_slot_used[2] = 0;
  g_result = 0;
  return 1;
}

int wait_mount() {  // 800414F8
  if (!g_cb_done) return -1;
  g_result = g_cb_result;
  // (DAT_80408240, a forced wrong device: 0.)
  if (g_result == CARD_RESULT_BROKEN || g_result == CARD_RESULT_ENCODING || g_result == 0) {
    g_mounted = 1;
    if (g_result == 0) g_formatted = 1;
  }
  if (g_result == CARD_RESULT_BROKEN) g_broken = 1;
  if (g_result != CARD_RESULT_NOCARD) {
    g_new_mount = 1;
    if (g_has_serial) g_had_serial = 1, g_old_serial = g_serial;
    if (CARDGetSerialNo(0, &g_serial) == 0) g_has_serial = g_serial != 0;
  }
  if (g_result == 0 || g_result == CARD_RESULT_BROKEN) return 1;
  error_state(g_result);
  return 0;
}

int wait_check() {  // 80041674
  if (!g_cb_done) return -1;
  g_result = g_cb_result;
  if (g_cb_result != 0) return error_state(g_cb_result), 0;
  g_result = CARDFreeBlocks(0, &g_free_bytes, &g_free_files);
  if (g_result != 0) return error_state(g_result), 0;
  return g_broken ? 2 : 1;
}

int open_file() {  // 800417CC
  if (g_probe != 0) return error_state(g_probe), 0;
  g_result = CARDOpen(0, kFileName, &g_fileinfo);
  if (g_result == 0) g_open = 1;
  else if (g_result != CARD_RESULT_NOFILE) return error_state(g_result), 0;
  return 1;
}

int read_file() {  // 80041CE8
  if (g_probe != 0) return error_state(g_probe), 0;
  g_cb_done = 0;
  return start(CARDReadAsync(&g_fileinfo, g_image, kImageSize, 0, cb));
}

int wait_read() {  // 80041E30
  const int r = wait_cb();
  if (r != 1) return r;
  for (int i = 0; i < 3; ++i) g_card_slot_used[i] = int(be32(g_image + 0x640 + i * 4));
  for (int i = 0; i < 3; ++i)
    if (g_card_slot_used[i]) g_card_slot_value[i] = be32(g_image + kSlots + i * kSlotSize);
  g_corrupt = be32(g_image + kChecksum) != checksum(kChecksum);
  g_read = 1;
  return 1;
}

int create_file() {  // 80041914
  if (g_probe != 0) return error_state(g_probe), 0;
  g_cb_done = 0;
  const int r = start(CARDCreateAsync(0, kFileName, u32((0x5FFF / g_sector + 1) * g_sector), &g_fileinfo, cb));
  if (r) g_open = 1;
  return r;
}

int save_file() {  // 80041F98
  if (g_probe != 0) return error_state(g_probe), 0;
  const int slot = g_op_slot;
  if (slot >= 0 && slot < 3) g_card_slot_value[slot] = g_op_value, g_card_slot_used[slot] = 1;
  std::memcpy(g_image, g_comments, 0x40);
  std::memcpy(g_image + 0x40, g_icon, 0x400);
  std::memcpy(g_image + 0x440, g_tlut, 0x200);
  for (int i = 0; i < 3; ++i) put32(g_image + 0x640 + i * 4, std::uint32_t(g_card_slot_used[i]));
  for (int i = 0; i < 3; ++i)
    if (i == slot) {
      std::uint8_t* s = g_image + kSlots + i * kSlotSize;
      put32(s, g_op_value);
      std::memset(s + 4, 0, 0x1C00);
      std::memcpy(s + 4, g_op_buf, std::size_t(g_op_size));
    }
  put32(g_image + kChecksum, checksum(kChecksum));
  g_cb_done = 0;
  return start(CARDWriteAsync(&g_fileinfo, g_image, kImageSize, 0, cb));
}

int save_status() {  // 80042378
  if (g_probe != 0) return error_state(g_probe), 0;
  // PC: the status is read first (the original edits a record it never reads here; the SDK's CARDSetStatus
  // takes only the icon / banner / comment fields).
  CARDGetStatus(0, g_fileinfo.fileNo, &g_stat);
  CARDSetIconFormat(&g_stat, 0, CARD_STAT_ICON_C8);   // +0x34 & 0xFFFC | 1
  CARDSetIconSpeed(&g_stat, 0, CARD_STAT_SPEED_SLOW);  // +0x36 | 3
  g_stat.bannerFormat &= 0xFB;                         // +0x2E
  g_stat.iconAddr = 0x40;
  g_stat.commentAddr = 0;
  g_cb_done = 0;
  return start(CARDSetStatusAsync(0, g_fileinfo.fileNo, &g_stat, cb));
}

int format_card() {  // 80041BB4
  if (g_probe != 0) return error_state(g_probe), 0;
  g_cb_done = 0;
  // (aurora's card.h does not declare CARDFormatAsync; its async calls finish at once, so: the sync call + cb.)
  const s32 r = CARDFormat(0);
  if (r == 0) cb(0, r);
  return start(r);
}

int delete_file() {  // 80041A74
  if (g_probe != 0) return error_state(g_probe), 0;
  g_cb_done = 0;
  const int r = start(CARDDeleteAsync(0, kFileName, cb));
  if (r) g_open = 0, g_corrupt = 0;
  return r;
}

const char* state_name(int s) {  // 80040E48
  static const char* const k[] = {"",           "NULL",       "MOUNT",          "WAITMOUNT",   "CHECK",      "WAITCHECK",
                                  "OPENFILE",   "READFILE",   "WAITREADFILE",   "CREATE",      "WAITCREATE", "READY",
                                  "LOAD",       "SAVE",       "WAITSAVE",       "SAVESTATUS",  "WAITSAVESTATUS",
                                  "FORMAT",     "WAITFORMAT", "DELETE",         "WAITDELETE",  "FATALERROR", "NOCARD",
                                  "BROKEN",     "IOERROR",    "WRONGDEVICE",    "ENCODING"};
  return s >= 0 && s <= 0x1A ? k[s] : "";
}

void status() {  // 800424F4
  const int s = g_state;
  if (s == 0xB || s == 0x15) g_card.done = 1, g_card.failed = 0;
  else if (s >= 0x16 && s <= 0x1A) g_card.done = 1, g_card.failed = 3;
  else if (s >= 2 && s <= 6) g_card.done = 3, g_card.failed = 0;
  else if (s == 1 || (s >= 9 && s <= 0x13)) g_card.done = 0, g_card.failed = 0;  // (7 / 8: unchanged)
  g_card.free_blocks = 0;
  g_card.card = -1;
  g_card.formatted = g_card.read = g_card.file = g_card.corrupt = g_card.busy_write = g_card.busy_mount = 0;
  g_card.changed = 0;
  if (g_new_mount == 1) {
    g_card.changed = 1;
    if (g_had_serial && g_has_serial && g_old_serial == g_serial) g_card.changed = 0;
  }
  g_new_mount = 0;
  if (s == 0x19) {
    g_card.card = 1;
    return;
  }
  if (s == 0x18) {
    g_card.card = 3;
    return;
  }
  if (!g_mounted) return;
  g_card.card = 2;
  g_card.free_blocks = (g_free_files > 0 && g_sector != 0) ? g_free_bytes / g_sector : 0;
  g_card.formatted = g_formatted != 0;
  if (g_open) {
    g_card.file = 1;
    if (!g_corrupt) {
      g_card.corrupt = 0;
      if (g_read) g_card.read = 1;
    } else {
      g_card.corrupt = 1;
    }
  }
  if ((s >= 0xD && s <= 0x10) || s == 9 || s == 10 || (s >= 0x11 && s <= 0x14)) g_card.busy_write = 1;
  if ((s >= 2 && s <= 5) || s == 7 || s == 8) g_card.busy_mount = 1;
}

}  // namespace

void CardInit(const char* icon_name, const char* comments) {  // 800411EC
  if (!g_sdk_init) {
    // PC: the card lives in LSW_MEMCARD_DIR, else %APPDATA%\LSW\memcard, as a folder of .gci files (so real
    // GameCube saves can be dropped in); aurora needs the game / maker codes a disc would give.
    std::string dir;
    if (const char* d = std::getenv("LSW_MEMCARD_DIR")) dir = d;
    else if (const char* a = std::getenv("APPDATA")) dir = std::string(a) + "\\LSW\\memcard";
    if (!dir.empty()) {
      std::string mk = "cmd /c mkdir \"" + dir + "\" >nul 2>nul";
      std::system(mk.c_str());
      // (CARDSetBasePath needs the game name aurora does not have yet; the override takes the folder as it is:
      // the card is <dir>\USA\Card A.)
      aurora_card_set_base_dir(dir.c_str());
    }
    CARDSetLoadType(CARD_GCIFOLDER);
    CARDInit("GL5E", "4F");
    g_sdk_init = true;
  }
  std::memset(g_image, 0, sizeof g_image);
  g_new_mount = 0;
  g_dirty = 1;
  g_state = 1;
  g_mounted = g_formatted = g_open = g_read = g_corrupt = 0;
  g_has_serial = g_had_serial = 0;
  g_icon_name = icon_name ? icon_name : "";
  std::memset(g_comments, 0, sizeof g_comments);
  if (comments) std::memcpy(g_comments, comments, 0x40);
  else g_comments[0] = 'X', g_comments[0x21] = 'X';
}

void CardLoadIcon() {  // 800410B8
  if (g_icon_name.empty()) return;
  const std::string name = g_icon_name + ".ctx";  // (nutex 80024DC8)
  const int size = NuFileSize(name.c_str());
  if (size <= 0x3C) return;
  std::vector<std::uint8_t> f(static_cast<std::size_t>(size));
  NuFileLoadBuffer(name.c_str(), f.data(), size);
  auto rel = [&](std::size_t field) { return field + be32(f.data() + field); };  // field-relative offsets
  const std::size_t img = rel(0x0C), pal = rel(0x38);
  if (img + 0x400 <= f.size()) std::memcpy(g_icon, f.data() + img, 0x400);
  if (pal + 0x200 <= f.size()) std::memcpy(g_tlut, f.data() + pal, 0x200);
}

void CardTick() {  // 80042730
  s32 r;
  do r = CARDProbeEx(0, &g_mem_size, &g_sector);
  while (r == CARD_RESULT_BUSY);
  if (r == 0 && g_sector > 0x2000) r = CARD_RESULT_WRONGDEVICE;
  if (g_dirty || r != g_last_probe) g_state = 2;
  g_probe = r;
  g_last_probe = r;
  if (g_state != g_reported) {
    static const bool trace = std::getenv("LSW_TRACE_CARD") != nullptr;
    if (trace) std::fprintf(stderr, "[card] NGCCARD_STATE_%s\n", state_name(g_state));
    g_reported = g_state;
  }
  int ok = 0, next = 0;
  switch (g_state) {
    case 2:
      if (g_open) {
        CARDClose(&g_fileinfo);
        g_open = g_corrupt = g_read = 0;
      }
      if (g_mounted) CARDUnmount(0), g_mounted = 0;
      ok = mount(), next = 3;
      break;
    case 3: ok = wait_mount(), next = 4; break;
    case 4:
      g_cb_done = 0;
      ok = start(CARDCheckAsync(0, cb)), next = 5;
      break;
    case 5: {
      const int c = wait_check();
      if (c == 2) ok = 1, next = 2;
      else ok = c, next = 6;
      break;
    }
    case 6: ok = open_file(), next = g_open ? 7 : 0xB; break;
    case 7: ok = read_file(), next = 8; break;
    case 8: ok = wait_read(), next = 0xB; break;
    case 9: ok = create_file(), next = 0xA; break;
    case 0xA: ok = wait_cb(), next = 0xD; break;
    case 0xC:
      for (int i = 0; i < 3; ++i)
        if (i == g_op_slot) std::memcpy(g_op_buf, g_image + kSlots + i * kSlotSize + 4, std::size_t(g_op_size));
      ok = 1, next = 0xB;
      break;
    case 0xD: ok = save_file(), next = 0xE; break;
    case 0xE: ok = wait_cb(), next = 0xF; break;
    case 0xF: ok = save_status(), next = 0x10; break;
    case 0x10:
    case 0x12:
    case 0x14: ok = wait_cb(), next = 2; break;
    case 0x11: ok = format_card(), next = 0x12; break;
    case 0x13: ok = delete_file(), next = 0x14; break;
    case 0x15:
    case 0x16:
    case 0x18:
    case 0x19:
      if (g_open) CARDClose(&g_fileinfo), g_open = g_corrupt = g_read = 0;
      if (g_mounted) CARDUnmount(0), g_mounted = 0;
      break;
    default: break;  // 1 NULL, 0xB READY, 0x17 BROKEN, 0x1A ENCODING
  }
  if (ok == 1) g_state = next;
  g_dirty = 0;
  status();
}

void CardLoad(int slot, void* dst, int size) {  // 80042E6C
  if (size > 0x1C00) {
    std::fprintf(stderr, "[card] Save data too large\n");
    return;
  }
  if (g_state != 0xB) return;
  g_state = 0xC;
  g_op_slot = slot, g_op_buf = dst, g_op_size = size;
  status();
}

void CardSave(int slot, const void* src, int size, std::uint32_t value) {  // 80042EE0
  if (size > 0x1C00) {
    std::fprintf(stderr, "[card] Save data too large\n");
    return;
  }
  if (g_state != 0xB) return;
  g_state = 0xD;
  g_op_slot = slot, g_op_buf = const_cast<void*>(src), g_op_size = size, g_op_value = value;
  status();
}

void CardDeleteFile() {  // 80042F58
  if (g_state != 0xB) return;
  g_state = 0x13;
  status();
}

void CardCreateFile() {  // 80042F8C
  if (g_state != 0xB) return;
  g_state = 9;
  g_op_slot = -1;
  status();
}

void CardFormat() {  // 80042E28
  if (g_state == 0xB || g_state == 0x1A || g_state == 0x17) {
    g_state = 0x11;
    status();
  }
}

int CardState() { return g_state; }

}  // namespace lsw
