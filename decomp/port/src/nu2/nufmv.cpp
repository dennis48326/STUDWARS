// nu2api nufmv/ngc full-motion video player (port). See nufmv.hpp.
#include "nu2/nufmv.hpp"

#include "nu2/hvqm4.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_reset.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nupad.hpp"
#include "nu2/nurndr.hpp"
#include "platform/pc_audio.hpp"
#include "platform/pc_frame.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "platform/pc_gfx.hpp"

namespace lsw {
namespace {

#include "nu2/hvqm4_tables.inc"

std::uint32_t be32(const std::uint8_t* p) {
  return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
}
std::uint16_t be16(const std::uint8_t* p) { return std::uint16_t(p[0] << 8 | p[1]); }

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_FMV") != nullptr;  // (not in the original)
  return t;
}

constexpr std::uint32_t kRetrace = 0x412B;  // DAT_80408380 (NTSC, VIGetTvFormat 0: the port's format)
constexpr int kVideoBufs = 4;               // 8004876C -> 8004A6A4(.., 4, ..)
constexpr int kAudioBufs = kVideoBufs * 2;  // 8004AF88(.., piVar5[0x17] << 1)
constexpr int kEfbW = 640, kEfbH = 480;     // DAT_803404D8 / DAT_803404DA

// A video buffer (0x18 bytes, 8004B2B0): +0 / +4 ring links, +8 the display queue's next, +0x10 the planes,
// +0x14 shown (1 while queued or on screen: not reusable).
struct VBuf {
  std::vector<std::uint8_t> data;
  int shown = 0;
};
// A reference struct (0x14 bytes at +0x3F4 / +0x408 / +0x41C): +0 valid, +4 waiting to be shown, +8 time, +0xC the
// planes, +0x10 its buffer.
struct Ref {
  int valid = 0, pending = 0;
  std::uint32_t time = 0;
  int buf = -1;
};
// An audio buffer (8004AF88: 0x10 bytes: +0 next, +8 bytes, +0xC data).
struct ABuf {
  std::vector<std::uint8_t> data;
  int bytes = 0;
};

struct Player {
  int file = 0;
  std::uint8_t hdr[0x44] = {};
  std::uint32_t usec = 0;   // +0x28 (header +0x24)
  std::uint32_t gops = 0;   // +0x1C (header +0x18)
  std::uint32_t rate = 0;   // +0x44 (header +0x40)
  int width = 0, height = 0;
  Hvqm4Video* dec = nullptr;
  Hvqm4Audio aud;
  bool has_audio = false;
  // Video pool (+0x64): the free ring (8004B410 / 8004B4D4) and the display queue (8004B474 / 8004B584).
  VBuf vb[kVideoBufs];
  std::deque<int> ring, queue;
  Ref refs[3];
  Ref* r3ec = nullptr;  // +0x3EC (decoded into)
  Ref* r3e8 = nullptr;  // +0x3E8 (past reference)
  Ref* r3f0 = nullptr;  // +0x3F0 (future reference)
  // Audio pool (+0x68): free list, ready queue (8004B10C / 8004B1C8).
  ABuf ab[kAudioBufs];
  std::deque<int> afree, aready;
  // The thread's state.
  std::uint32_t gop = 0;           // uVar5
  std::uint32_t rec = 0, recs = 0;  // uVar9 / uVar8 in the GOP
  bool in_gop = false;
  bool thread_done = false;
  std::vector<std::uint8_t> recbuf;  // +0x398 (grown in 0x8000 steps)
  // Flags.
  int playing = 0;      // +0x39C
  int running = 1;      // +0x3A0
  int preroll = 1;      // +0x3A4
  int stop = 0;         // +0x3B0
  int drop = 0;         // +0x3B8
  int quit = 0;         // +0x3BC
  int field_mode = 0;   // +0x3C0
  int field = 1;        // +0x3C4
  std::uint64_t clock = 0, next = 0;  // +0x3C8 / +0x3D0
  long underruns = 0;   // +0x438
  // A record header kept across a block (the thread resumes there).
  bool have_rec = false;
  std::uint16_t rtype = 0, rsub = 0;
  std::uint32_t rsize = 0;
};

Player* g_p = nullptr;          // DAT_8040A554
int g_state = 0;                // DAT_8040834C
int g_busy = 0;                 // DAT_80408374
int g_have_frame = 0;           // DAT_8040A548
int g_stop_req = 0;             // DAT_8040A558
int (*g_skip)() = nullptr;      // DAT_80408358
float g_xscale = 1.1f;          // DAT_8040835C (8009CC00: DAT_8019E5B8)
float g_yscale = 1.0f;          // DAT_80408360
std::string g_name;             // DAT_802B1260
int g_pic_w = 0, g_pic_h = 0;   // DAT_8040A54C / DAT_8040A550
std::vector<std::uint8_t> g_pic;  // DAT_8040A544 (RGBA8 tiles)
std::uint8_t g_mtl_src[0x11C];
NuMtl g_mtl;
bool g_mtl_made = false;        // DAT_80408354
// The AI (port: a virtual DMA clock; the original's interrupt 800485EC).
bool g_ai_on = false;           // DAT_80408368 (the silent buffer allocated)
int g_ai_cur = -1;              // DAT_80408364 (the buffer in DMA)
double g_ai_left = 0.0;         // samples left in the current DMA
int g_ai_silent = 0;            // DAT_80408370 (bytes)
PcAudioStream* g_stream = nullptr;
GXTexObj g_tex;                 // DAT_802B1240
int g_field_counter = 0;        // (VIGetNextField)

// --- the decoding thread (8004A2AC / 80049F24 / 80049DC0) ---

int take_vbuf(Player& p) {  // 8004B4D4: the first ring buffer not shown
  for (std::size_t i = 0; i < p.ring.size(); ++i) {
    const int b = p.ring[i];
    if (p.vb[b].shown == 0) {
      p.ring.erase(p.ring.begin() + std::ptrdiff_t(i));
      return b;
    }
  }
  return -1;
}

void queue_first_pending(Player& p) {  // the tail of 80049F24 / 8004A2AC: +0x3EC, +0x3E8, then +0x3F0
  Ref* r = nullptr;
  if (p.r3ec->pending == 1) r = p.r3ec;
  else if (p.r3e8->pending == 1) r = p.r3e8;
  else if (p.r3e8->pending == 0 && p.r3ec->pending == 0 && p.r3f0->pending == 1) r = p.r3f0;
  if (!r) return;
  r->pending = 0;
  p.vb[r->buf].shown = 1;
  p.queue.push_back(r->buf);  // 8004B474
}

bool decode_video(Player& p, int sub, const std::uint8_t* d) {  // 80049DC0: false = not decodable (the thread ends)
  const std::uint32_t time = be32(d);
  d += 4;
  if (sub != 0x30) {
    std::swap(p.r3e8, p.r3f0);
    p.r3f0->valid = 0;  // (the old +0x3E8, now +0x3F0)
  }
  if ((sub == 0x20 && p.r3e8->valid == 0) || (sub == 0x30 && p.r3e8->valid == 0 && p.r3f0->valid == 0)) return false;
  std::uint8_t* out = p.vb[p.r3ec->buf].data.data();
  if (sub == 0x10) Hvqm4DecodeI(p.dec, d, out);
  // 80189184 passes the frame being decoded as the second reference (mr r7, r5): a P frame's kind-2 macroblocks
  // (3.5% of them in demointro) read the buffer's own old picture.
  else if (sub == 0x20) Hvqm4DecodePB(p.dec, d, out, p.vb[p.r3e8->buf].data.data(), out);
  else if (sub == 0x30)
    Hvqm4DecodePB(p.dec, d, out, p.vb[p.r3e8->buf].data.data(), p.vb[p.r3f0->buf].data.data());
  else return false;
  p.r3ec->pending = 1, p.r3ec->valid = 1, p.r3ec->time = time;
  if (sub != 0x30) std::swap(p.r3f0, p.r3ec);
  return true;
}

// One step of the thread: true = progressed, false = blocked (or done).
bool thread_step(Player& p) {
  if (p.thread_done) return false;
  if (!p.in_gop) {
    if (p.gop >= p.gops || p.quit) {  // the loop's end
      queue_first_pending(p);  // (8004A2AC after the loop)
      p.thread_done = true;
      return true;
    }
    std::uint8_t g[0x14];
    if (NuFileRead(p.file, g, 0x14) < 1) {
      p.gop = p.gops;
      return true;
    }
    p.recs = be32(g + 8) + be32(g + 0xC);
    p.rec = 0;
    p.in_gop = true;
    if (p.recs == 0) p.in_gop = false, ++p.gop;
    return true;
  }
  if (!p.have_rec) {
    std::uint8_t h[8];
    if (NuFileRead(p.file, h, 8) < 1) return p.gop = p.gops, p.in_gop = false, true;
    p.rtype = be16(h), p.rsub = be16(h + 2), p.rsize = be32(h + 4);
    if (p.recbuf.size() < p.rsize) p.recbuf.resize((p.rsize + 0x7FFF) & ~0x7FFFu);
    if (NuFileRead(p.file, p.recbuf.data(), int(p.rsize)) < 1) return p.gop = p.gops, p.in_gop = false, true;
    p.have_rec = true;
  }
  if (p.rtype == 1) {
    const int b = take_vbuf(p);
    if (b < 0) {  // the wait (8004B4D4 == 0)
      p.preroll = 0;
      if (p.running && p.clock == 0) {  // (+0x3C8 / +0x3CC both 0; 8004BCD8: the file's read is done)
        p.clock = 1;
        p.playing = 1;
        if (g_ai_on) {  // 80049A14 (the callback +0x3DC): AISetDSPSampleRate(0) for 32028, the AI callback, its first call
          if (trace()) std::fprintf(stderr, "[fmv] playback starts (audio %u Hz)\n", p.rate);
          g_ai_cur = -1;
          g_ai_left = 0.0;
        }
      }
      return false;
    }
    if (p.r3ec->buf >= 0) p.ring.push_back(p.r3ec->buf);  // 8004B410
    p.r3ec->buf = b;
    if (!decode_video(p, p.rsub, p.recbuf.data())) {
      p.thread_done = true;  // (80049F24 returns 0: the loop breaks)
      return true;
    }
    queue_first_pending(p);
  } else if (p.rtype == 0) {
    if (p.afree.empty()) return false;  // (8004B16C: VIWaitForRetrace until one is free)
    const int b = p.afree.front();
    p.afree.pop_front();
    const std::uint32_t n = be32(p.recbuf.data());
    ABuf& a = p.ab[b];
    a.bytes = int(n << 2);
    if (a.data.size() < std::size_t(a.bytes)) a.data.resize(std::size_t(a.bytes));
    Hvqm4DecodeAudio(p.aud, p.rsub, n, p.recbuf.data() + 4, 0, a.data.data());
    p.aready.push_back(b);  // 8004B10C
  }
  p.have_rec = false;
  if (++p.rec >= p.recs) p.in_gop = false, ++p.gop;
  return true;
}

void thread_run(Player& p) {
  while (thread_step(p)) {}
  // 8004A2AC's end: with playing set, it waits for the display queue and the audio queue to empty; then +0x3A0 = 0.
  if (p.thread_done && p.running) {
    if (!p.playing || (p.queue.empty() && p.aready.empty())) p.running = 0, p.playing = 0;
  }
}

// --- the AI (800485EC) ---

void ai_send(const std::uint8_t* d, int bytes) {  // the DMA's start: its samples to the PC stream
  if (!g_stream) return;
  const int n = bytes / 4;
  std::vector<float> f(std::size_t(n) * 2);
  for (int i = 0; i < n; ++i) {
    // AI frames: the right channel's s16 first, then the left (as the DSP mixes DMA samples).
    const std::int16_t r = std::int16_t(d[i * 4] << 8 | d[i * 4 + 1]);
    const std::int16_t l = std::int16_t(d[i * 4 + 2] << 8 | d[i * 4 + 3]);
    f[std::size_t(i) * 2] = float(l) / 32768.0f;
    f[std::size_t(i) * 2 + 1] = float(r) / 32768.0f;
  }
  PcAudioStreamPut(g_stream, f.data(), n);
}

void ai_callback(Player& p) {  // 800485EC
  int next = -1;
  if (!p.preroll && p.playing && !p.aready.empty()) {  // 8004ADE0 (+0x3B8: only the latest)
    next = p.aready.front();
    p.aready.pop_front();
    if (p.drop)
      while (!p.aready.empty()) p.afree.push_back(next), next = p.aready.front(), p.aready.pop_front();
  }
  if (g_ai_cur >= 0) p.afree.push_back(g_ai_cur);  // 8004ADBC
  g_ai_cur = next;
  if (next < 0 || p.preroll) {  // (8004AEA4: +0x3A8 = 0)
    g_ai_left += double(g_ai_silent / 4);
    std::vector<std::uint8_t> z(std::size_t(g_ai_silent), 0);
    ai_send(z.data(), g_ai_silent);
    return;
  }
  ABuf& a = p.ab[next];
  // The master volume DAT_804082AC below 1.0 (DAT_801946A0) scales the samples (DAT_80408350 4..6 / 0xB: 0.0, the
  // DVD error states: never on the PC).
  const float v = NuResetVolume();
  if (v < 1.0f)
    for (int i = 0; i + 1 < a.bytes; i += 2) {
      const std::int16_t s = std::int16_t(a.data[std::size_t(i)] << 8 | a.data[std::size_t(i) + 1]);
      const std::int16_t o = std::int16_t(int(float(s) * v));
      a.data[std::size_t(i)] = std::uint8_t(std::uint16_t(o) >> 8), a.data[std::size_t(i) + 1] = std::uint8_t(o);
    }
  g_ai_left += double(a.bytes / 4);
  ai_send(a.data.data(), a.bytes);
}

void ai_retrace(Player& p) {  // a retrace's worth of the AI's DMA
  if (!g_ai_on || !p.playing) return;
  g_ai_left -= double(p.rate) * double(kRetrace) / 1e6;
  while (g_ai_left <= 0.0) ai_callback(p);
}

// --- the display (8004ABE0 / 8004ACF0 / 8004BE2C) ---

bool frame_due(Player& p) {  // 8004ABE0
  if (!p.playing || p.preroll) return false;
  if (p.field_mode == 1) {
    if ((g_field_counter & 1) == p.field) p.clock += p.usec;
  } else {
    p.clock += kRetrace;
  }
  if (p.clock < p.next) return false;
  p.next += p.usec;
  return true;
}

int next_frame(Player& p) {  // 8004ACF0
  if (p.preroll) return -1;
  if (!p.queue.empty()) {
    int b = p.queue.front();
    p.queue.pop_front();
    if (p.drop)
      while (!p.queue.empty()) p.vb[b].shown = 0, b = p.queue.front(), p.queue.pop_front();
    return b;
  }
  ++p.underruns;
  return -1;
}

std::uint8_t yuv_clip(int i) {  // (&DAT_801BAE20)[i]
  const int k = 0x800 + i;
  return k >= 0 && k < 0xC00 ? kYuvMem[k] : std::uint8_t(0);
}
int yuv_tab(int off, unsigned v) {  // the signed BE short tables at 801BA620 / 801BA820 / 801BAA20 / 801BAC20
  return std::int16_t(kYuvMem[off + v * 2] << 8 | kYuvMem[off + v * 2 + 1]);
}

void yuv_to_rgba8(const std::uint8_t* Y, std::uint8_t* dst, int w, int h) {  // 8004BE2C
  const std::uint8_t* U = Y + w * h;               // pbVar12
  const std::uint8_t* V = U + (w >> 1) * (h >> 1);  // pbVar13
  const int tiles_x = w / 4;
  auto put = [](std::uint8_t* o, std::uint32_t v) {
    o[0] = std::uint8_t(v >> 24), o[1] = std::uint8_t(v >> 16), o[2] = std::uint8_t(v >> 8), o[3] = std::uint8_t(v);
  };
  for (int y = 0; y < h; y += 2) {
    const std::uint8_t* r0 = Y + y * w;
    const std::uint8_t* r1 = r0 + w;
    const std::uint8_t* u = U + (y >> 1) * (w >> 1);
    const std::uint8_t* v = V + (y >> 1) * (w >> 1);
    for (int x = 0; x < w; x += 4) {
      std::uint8_t* t = dst + ((y / 4) * tiles_x + x / 4) * 64 + ((y & 2) ? 16 : 0);
      for (int k = 0; k < 2; ++k) {
        const int ir = yuv_tab(0x000, v[(x >> 1) + k]) + 0x40;
        const int ib = yuv_tab(0x600, u[(x >> 1) + k]) + 0x40;
        const int ig = yuv_tab(0x200, u[(x >> 1) + k]) + yuv_tab(0x400, v[(x >> 1) + k]) + 0x40;
        for (int row = 0; row < 2; ++row) {
          const std::uint8_t* s = (row ? r1 : r0) + x + k * 2;
          const unsigned a = s[0], b = s[1];
          put(t + (row * 2 + k) * 4, std::uint32_t(yuv_clip(int(a) + ir)) << 16 | yuv_clip(int(b) + ir) | 0xFF00FF00u);
          put(t + 32 + (row * 2 + k) * 4, std::uint32_t(yuv_clip(int(a) + ig)) << 24 |
                                              std::uint32_t(yuv_clip(int(a) + ib)) << 16 |
                                              std::uint32_t(yuv_clip(int(b) + ig)) << 8 | yuv_clip(int(b) + ib));
        }
      }
    }
  }
}

// --- open / close (8004876C / 8004A6A4 / 8004AB38) ---

Player* open_player() {  // 8004876C
  const int f = NuFileOpen(g_name.c_str(), 0);
  if (!f) return nullptr;
  auto* p = new Player;
  p->file = f;
  if (NuFileRead(f, p->hdr, 0x44) < 1 || std::memcmp(p->hdr, "HVQM4 1.5", 10) != 0) {  // 8004A6A4 errors 3 / 4
    NuFileClose(f);
    delete p;
    return nullptr;
  }
  p->gops = be32(p->hdr + 0x18);
  p->usec = be32(p->hdr + 0x24);
  p->width = be16(p->hdr + 0x34), p->height = be16(p->hdr + 0x36);
  p->rate = be32(p->hdr + 0x40);
  // Field mode (+0x3C0): header flags (+0x3A) & 3 with NTSC and 33366 / 33367 us a frame; the field +0x3C4 = flags & 1.
  if ((p->hdr[0x3A] & 3) && p->usec - 0x8256u < 2) p->field_mode = 1, p->field = p->hdr[0x3A] & 1;
  p->dec = Hvqm4VideoCreate(p->width, p->height, p->hdr[0x38], p->hdr[0x39]);  // 80188758 / 80188778 / 80188810
  // decv_open 80049C5C: the frame size (w x h x (hs x vs + 2) / (hs x vs)), the pool, three buffers to the references.
  const int fs = Hvqm4FrameSize(p->dec);
  for (VBuf& b : p->vb) b.data.assign(std::size_t(fs), 0), b.shown = 0;
  for (int i = 0; i < kVideoBufs; ++i) p->ring.push_back(i);
  p->r3e8 = &p->refs[0], p->r3ec = &p->refs[1], p->r3f0 = &p->refs[2];  // +0x3F4 / +0x408 / +0x41C
  for (Ref& r : p->refs) r.buf = take_vbuf(*p);
  // Audio (+0x44 rate or the header's +0x40 byte): the pool and the decoder's state (80189750).
  p->has_audio = p->rate != 0 || p->hdr[0x3C] != 0;
  if (p->has_audio) {
    std::memcpy(p->aud.hdr, p->hdr + 0x3C, 8);
    const int sz = int((std::uint64_t(p->rate) * p->usec / 1000000 + 0x40) * 4) & 0x1FF80;
    for (ABuf& a : p->ab) a.data.assign(std::size_t(sz), 0), a.bytes = 0;
    for (int i = 0; i < kAudioBufs; ++i) p->afree.push_back(i);
  }
  p->recbuf.resize((be32(p->hdr + 0x28) + 0x7FFF) & ~0x7FFFu);  // +0x398 (the header's largest record)
  // 8004876C: the silent DMA buffer ((rate x us / 250000) & 0xFFFC, aligned) when there is sound.
  if (p->rate) {
    g_ai_silent = int(((std::uint64_t(p->rate) * p->usec / 250000) & 0xFFFC) + 0x1F) & ~0x1F;
    g_ai_on = true;
    if (!g_stream) g_stream = PcAudioStreamCreate(int(p->rate));
  }
  // 8004AEB4 (the start): +0x3A8 0, +0x3B8 0; the thread resumed (8004ABB0).
  if (trace())
    std::fprintf(stderr, "[fmv] %s: %dx%d, %u GOPs, %u us/frame, audio %u Hz (ch %d fmt %d)\n", g_name.c_str(),
                 p->width, p->height, p->gops, p->usec, p->rate, p->hdr[0x3C], p->hdr[0x3E]);
  return p;
}

void close_player(Player* p) {  // 8004AB38 -> 8004A578
  if (!p) return;
  if (trace())
    std::fprintf(stderr, "[fmv] closed: GOP %u / %u, underruns %ld, outside reads %ld\n", p->gop, p->gops,
                 p->underruns, Hvqm4OutsideReads());
  NuFileClose(p->file);
  Hvqm4VideoDestroy(p->dec);
  delete p;
}

void step() {  // 80048998
  if (g_busy) return;
  g_busy = 1;
  if (g_state == 1) {
    g_p = open_player();
    if (g_p) {
      g_state = 2;
      g_busy = 0;
      return;
    }
    // (open failed: the state stays 1, tried again next call; the stop ends it)
  } else if (g_state == 0) {
    g_have_frame = 0;
  } else if (g_state == 2) {
    Player& p = *g_p;
    thread_run(p);  // (port: the thread's turn)
    if (p.running == 0) {
      g_state = 3;
    } else {
      if (frame_due(p)) {
        const int b = next_frame(p);
        if (b >= 0) {
          yuv_to_rgba8(p.vb[b].data.data(), g_pic.data(), g_pic_w, g_pic_h);
          p.vb[b].shown = 0;  // 8004ACE8(buf, 0)
          g_have_frame = 1;
        }
      }
      ai_retrace(p);
    }
  } else if (g_state == 3) {
    // The AI back to its silent buffer (AIInitDMA, 8016FCB0, 8016FBE4(old callback), 80046068, AISetDSPSampleRate 0).
    if (g_stream) PcAudioStreamClear(g_stream);
    g_ai_on = false;
    close_player(g_p);
    g_p = nullptr;
    g_state = g_stop_req == 0 ? 1 : 0;
  }
  g_busy = 0;
}

void request_stop() {  // 8004AF70
  if (g_p) g_p->stop = 1, g_p->quit = 1;
}

void draw() {  // 80048B04's quad
  Mtx44 ortho;
  // (DAT_801946F0 = 0, DAT_801946F4 = -1; PC: 4:3 in the middle in widescreen, pc_gfx.hpp)
  PcOrtho43(ortho, 0.0f, float(kEfbH), 0.0f, float(kEfbW), 0.0f, -1.0f);
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  NuMtlStateReset();  // 80031524
  NuMtlBind(g_mtl);   // 800316D4
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_S16, 0);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_U16, 0);
  const std::int16_t x0 = std::int16_t(int(float(kEfbW) * (1.0f - g_xscale) * 0.5f));  // (DAT_80194700 1, 80194704 0.5)
  const std::int16_t y0 = std::int16_t(int(float(kEfbH) * (1.0f - g_yscale) * 0.5f));
  const std::int16_t x1 = std::int16_t(kEfbW - x0), y1 = std::int16_t(kEfbH - y0);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  GXPosition3s16(x0, y0, 0), GXColor1u32(0x7F7F7F7F), GXTexCoord2u16(0, 0);
  GXPosition3s16(x1, y0, 0), GXColor1u32(0x7F7F7F7F), GXTexCoord2u16(1, 0);
  GXPosition3s16(x1, y1, 0), GXColor1u32(0x7F7F7F7F), GXTexCoord2u16(1, 1);
  GXPosition3s16(x0, y1, 0), GXColor1u32(0x7F7F7F7F), GXTexCoord2u16(0, 1);
  GXEnd();
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);  // (port: back to the frame's projection)
}

bool setup(const char* name) {  // 80048E48
  g_name = name;
  for (char& c : g_name)
    if (c == '\\') c = '/';
  int f = NuFileOpen(g_name.c_str(), 0);
  if (!f) {
    g_name = "movies/ntsc/test.h4m";  // (801947BC)
    f = NuFileOpen(g_name.c_str(), 0);
    if (!f) return false;
  }
  std::uint8_t h[0x80];
  NuFileRead(f, h, 0x80);
  NuFileClose(f);
  g_pic_w = be16(h + 0x34), g_pic_h = be16(h + 0x36);
  g_pic.assign(std::size_t(g_pic_w) * g_pic_h * 4, 0);
  if (!g_mtl_made) {  // numtl 80024C40(1, 10): the defaults of 80024A34, layer 10
    std::memset(g_mtl_src, 0, sizeof g_mtl_src);
    g_mtl_src[0xB9] = 1, g_mtl_src[0xC2] = 1, g_mtl_src[0xC7] = 1, g_mtl_src[0xBF] = 2;
    g_mtl_src[0xA7] = 10;
    g_mtl_src[0xBB] = 1, g_mtl_src[0xBC] = 1, g_mtl_src[0xC0] = 1;
    const float one = 1.0f;  // DAT_801947D4
    std::uint32_t u;
    std::memcpy(&u, &one, 4);
    g_mtl_src[0xF0] = std::uint8_t(u >> 24), g_mtl_src[0xF1] = std::uint8_t(u >> 16);
    g_mtl_src[0xF2] = std::uint8_t(u >> 8), g_mtl_src[0xF3] = std::uint8_t(u);
    g_mtl_made = true;
  }
  g_mtl = NuMtl{};
  g_mtl.src = g_mtl_src;
  g_mtl.tid = -100;  // +0xF4 = 0xFFFFFF9C
  NuMtlCompile(g_mtl);  // (port: compiled here; the original's material is compiled where dynamic materials are)
  g_stop_req = 0;
  g_state = 1;
  return true;
}

}  // namespace

void NuFmvBindTexture() {  // 80049B04
  static std::uint8_t black[0x400];
  if (g_have_frame == 0) {
    std::memset(black, 0, sizeof black);
    GXInitTexObj(&g_tex, black, 16, 16, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  } else {
    GXInitTexObj(&g_tex, g_pic.data(), std::uint16_t(g_pic_w), std::uint16_t(g_pic_h), GX_TF_RGBA8, GX_CLAMP, GX_CLAMP,
                 GX_FALSE);
  }
  GXInitTexObjLOD(&g_tex, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);  // (DAT_80194B0C = 0)
  GXLoadTexObj(&g_tex, GX_TEXMAP0);
}

bool NuFmvPlay(const char* name, int (*skip)(), bool (*frame)()) {  // 8004901C
  NuPadRumbleStop(0), NuPadRumbleStop(1);  // 80035050 x 2
  NuPadRead();  // 800340E0
  g_yscale = 1.0f;  // DAT_80194B04 (the NTSC intro / outro / midtro names: 0.6, none on the disc)
  g_skip = skip;
  bool alive = true;
  const bool made = setup(name);  // 80048E48
  g_stop_req = 1;  // DAT_8040A558 = 1 (so the end of the movie, state 3, goes to 0 rather than playing it again)
  if (!made) {
    std::fprintf(stderr, "[fmv] Failed to create movie mtl %s\n", name);  // (8000995C, line 0x443)
  } else {
    while (g_state != 0) {  // 80048B04
      if (g_skip && g_skip() == 1) request_stop();
      ++g_field_counter;
      step();  // 80036D50 -> 80048998
      NuRndrClearQuad(0x100, 0);  // 800356FC (the frame reset: in PcFrameBoundary), 800365E8(0x100, 0): black
      if (g_have_frame && !PcHeadless()) draw();
      if (!frame()) {  // 80036858 (+ the port's frame boundary)
        alive = false;
        break;
      }
      NuPadRead();  // 800340E0
    }
    // The stop: from 1 to 0; from 2 the request, then 80048998 x 10 a retrace until 0.
    g_stop_req = 1;
    if (g_state == 1) {
      g_state = 0;
    } else {
      if (g_state == 2) request_stop();
      for (int guard = 0; g_state != 0 && guard < 100000; ++guard)
        for (int i = 0; i < 10; ++i) step();
    }
  }
  g_skip = nullptr;  // DAT_80408358 = 0
  return alive;
}

}  // namespace lsw
