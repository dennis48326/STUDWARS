// See nutexanm.hpp.
#include "nu2/nutexanm.hpp"

#include "lsw/port.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nufile.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <list>

namespace lsw {

std::uint32_t AIRandomInt();  // 8000C124(0) (game/aiscript.cpp)

namespace {
std::uint32_t g_bits = 0;  // DAT_8040A304
std::uint32_t g_off = 0;   // DAT_8040A300
std::uint32_t g_on = 0;    // DAT_8040A2FC
int g_step = 0;            // DAT_8040A30C
unsigned g_mask = 0;       // DAT_8040A310
float g_dt = 0.0f;         // DAT_8040A308

// DAT_80407BF4: the registered scenes, newest first (nodes {first, next, prev} from the pool of 64 at 80312E50,
// free list DAT_80407BF8; 80015BD0).
constexpr std::size_t kNodes = 64;
std::list<NuTexAnim*> g_scenes;

bool trace_on();

[[noreturn]] void alert(const char* what, int pc) {  // 80009948 (nuerror): fatal
  std::fprintf(stderr, "[texanm] TexAnim Processor Alert: %s at (%d)\n", what, pc);
  std::abort();
}

int rnd(int n) {  // 8000C124(0) % n (a signed remainder)
  const int r = int(AIRandomInt());
  if (n == 0) return r;  // (divw by zero: quotient taken as 0; not reached by the shipped scripts)
  return r - (r / n) * n;
}

// The condition codes of btex / untiltex (a frame against a value).
bool test(int cond, int frame, int v) {
  switch (cond) {
    case 0: return frame == v;
    case 1: return frame < v;
    case 2: return frame > v;
    case 3: return frame <= v;
    case 4: return frame >= v;
    case 5: return frame != v;
    default:
      std::fprintf(stderr, "[texanm] unknown condition code %d\n", cond);  // (nuerror: fatal)
      std::abort();
  }
}

void jump(NuTexAnimState& st, int pc) {  // (a switch entry or an xref)
  st.loops = 0;
  st.pc = pc;
  st.wait = 0;
  st.calls = 0;
}

// The frame into the material (80032AB0) and the rate added to the wait.
void show(NuTexAnimState& st, int frame) {
  st.frame = frame;
  st.mtl->tid = st.frames[frame];  // +0xF4
  static int traced = 0;  // (not in the original)
  if (trace_on() && traced < 200) {
    ++traced;
    std::fprintf(stderr, "[texanm] %s pc %d frame %d tid %d wait %d\n", st.prog->name.c_str(), st.pc, frame, st.mtl->tid, st.wait);
  }
  NuMtlSetTexture(*st.mtl);
}

// 800151CC(state): the processor.
void process(NuTexAnimState& st) {
  const NuTexAnimProg* pr = st.prog;
  if (!pr || !(pr->scene_mask & int(g_mask))) return;
  if (g_off & pr->off_mask)
    for (int b = 0; b < 32; ++b)
      if (g_off & pr->off_mask & (1u << b)) {
        jump(st, pr->off[b]);
        break;
      }
  if (g_on & pr->on_mask)
    for (int b = 0; b < 32; ++b)
      if (g_on & pr->on_mask & (1u << b)) {
        jump(st, pr->on[b]);
        break;
      }
  if (st.wait != 0) {
    st.wait -= g_step;
    if (0 < st.wait) return;
  }
  const std::int16_t* c = pr->code.data();
  const int n = int(pr->code.size());
  bool done = false;
  long guard = 0;  // (not in the original: a program that never ends its step hangs the game there)
  while (!done) {
    if (st.pc < 0 || n <= st.pc || ++guard > 1000000) {
      std::fprintf(stderr, "[texanm] %s: pc %d runs away\n", pr->name.c_str(), st.pc);
      std::abort();
    }
    const int pc = st.pc;
    bool frame_op = true;
    switch (c[pc]) {
      case 0:  // tex n
        show(st, c[pc + 1]);
        st.pc = pc + 2;
        break;
      case 1:  // texr n
        show(st, rnd(c[pc + 1]));
        st.pc = pc + 2;
        break;
      case 2: {  // texadj a, lo, hi
        int f = st.frame + c[pc + 1];
        if (f < c[pc + 2]) f = c[pc + 2];
        if (c[pc + 3] < f) f = c[pc + 3];
        show(st, f);
        st.pc = pc + 4;
        break;
      }
      case 3: {  // texadjr a, b, lo, hi: + a .. b at random
        const int range = c[pc + 2] - c[pc + 1] + 1;
        int f = st.frame + rnd(range) + c[pc + 1];
        if (f < c[pc + 3]) f = c[pc + 3];
        if (c[pc + 4] < f) f = c[pc + 4];
        show(st, f);
        st.pc = pc + 5;
        break;
      }
      default:
        frame_op = false;
        break;
    }
    if (frame_op) {
      st.wait += st.rate;
      if (st.rate_rand != 0) st.wait += rnd(st.rate_rand);
      done = true;
      continue;
    }
    switch (c[pc]) {
      case 4:  // wait n, r
        st.wait += c[pc + 1];
        if (c[pc + 2] != 0) st.wait += rnd(c[pc + 2]);
        done = true;
        st.pc = pc + 3;
        break;
      case 7:  // rate n, r
        st.rate = c[pc + 1];
        st.rate_rand = c[pc + 2];
        st.pc = pc + 3;
        break;
      case 9:  // goto
        st.pc = c[pc + 1];
        break;
      case 10:  // gosub
        if (15 < st.calls) alert("Call Stack Overflow", pc);
        st.calls_ret[st.calls++] = pc + 2;
        st.pc = c[pc + 1];
        break;
      case 0xB:  // btex cond, v, L
        st.pc = test(c[pc + 1], st.frame, c[pc + 2]) ? c[pc + 3] : pc + 4;
        break;
      case 0xC:  // ret
        if (st.calls == 0) alert("Call Stack Underflow", pc);
        st.pc = st.calls_ret[--st.calls];
        break;
      case 0xD: {  // repeat n, r
        if (15 < st.loops) alert("Too Many Nested Repeat Loops", pc);
        int k = c[pc + 1];
        if (c[pc + 2] != 0) k += rnd(c[pc + 2]);
        st.loop_count[st.loops] = k;
        st.pc = pc + 3;
        st.loop_pc[st.loops] = pc + 3;
        ++st.loops;
        break;
      }
      case 0xE: {  // repend
        if (st.loops == 0) alert("REPEND without REPEAT", pc);
        const int l = st.loops - 1;
        if (st.loop_count[l] == 0) {
          st.loops = l;
          st.pc = pc + 1;
        } else {
          st.pc = st.loop_pc[l];
          st.loop_count[l] = int(std::uint32_t(st.loop_count[l]) - 1u);
        }
        break;
      }
      case 0xF: {  // untiltex cond, v
        if (st.loops == 0) alert("UNTILTEX without REPEAT", pc);
        const int l = st.loops - 1;
        if (!test(c[pc + 1], st.frame, c[pc + 2]) && st.loop_count[l] != 0) {
          st.pc = st.loop_pc[l];
          st.loop_count[l] = int(std::uint32_t(st.loop_count[l]) - 1u);
        } else {
          st.pc = pc + 3;
          st.loops = l;
        }
        break;
      }
      case 0x10:  // end
        done = true;
        break;
      case 0x11: {  // xref N: every other animation whose program xdefs N goes there
        const std::int16_t name = c[pc + 1];
        for (NuTexAnim* first : g_scenes)
          for (NuTexAnim* a = first; a; a = a->next) {
            NuTexAnimState& o = a->state;
            if (&o == &st || !o.prog || o.prog->xdefs == 0) continue;
            for (int k = 0; k < o.prog->xdefs; ++k)
              if (o.prog->xdef_name[k] == name) {
                jump(o, o.prog->xdef_pc[k]);
                break;
              }
          }
        st.pc = pc + 2;
        break;
      }
      default:  // (5, 6, 8 ...: the original loops on the same pc for ever)
        std::fprintf(stderr, "[texanm] %s: unknown opcode %d at %d\n", pr->name.c_str(), c[pc], pc);
        std::abort();
    }
  }
  if (st.wait < 0) st.wait = 0;
}

// --- the assembler 80014EC0 ---

NuTexAnimProg* g_progs = nullptr;    // DAT_80407BF0 (the list's head)
std::deque<NuTexAnimProg> g_store;   // (the arena DAT_80408F6C in the original)
std::vector<std::string> g_labels;   // 8020A558 (0x15 each; DAT_8040A2F0 the count; reset per file)
int g_label_pc[64] = {};             // 80312D50 (never reset)
std::vector<std::string> g_xdefs;    // 8020AA98 (0x15 each; DAT_8040A2F4; reset by 80015BD0 only)

int ieq(const char* a, const char* b) { return _stricmp(a, b) == 0; }  // 80155DF4 == 0

[[noreturn]] void fatal(const char* fmt, const char* a, int b = 0) {  // 80009948 (nuerror)
  std::fprintf(stderr, "[texanm] fatal: ");
  std::fprintf(stderr, fmt, a, b);
  std::fprintf(stderr, "\n");
  std::abort();
}

// nufpar on the file's text.
struct FPar {
  const std::string& t;
  std::size_t i = 0;
  std::string line;   // +0x108
  std::size_t p = 0;
  std::string word;   // +0x30A
  int line_no = 0;    // +0x50C
  explicit FPar(const std::string& text) : t(text) {}

  // 80006398: the next line (its length, 0 at the end). ';' outside quotes starts a comment; a line with nothing but
  // blanks goes on into the next.
  bool next_line() {
    line.clear();
    p = 0;
    bool seen = false, q = false;
    while (i < t.size()) {
      const char c = t[i++];
      if (c == '\r' || c == '\n') {
        if (c == '\r' && i < t.size() && t[i] == '\n') ++i;
        ++line_no;
        if (seen) return true;
        continue;
      }
      if (c == ';' && !q) {
        while (i < t.size() && t[i] != '\r' && t[i] != '\n') ++i;
        continue;
      }
      if (c == '"') q = !q;
      if (c != ' ' && c != '\t') seen = true;
      line += c;
    }
    return seen;
  }
  // 800068F4: the next word (blanks and commas separate, quotes group and are dropped); its length.
  int next_word() {
    word.clear();
    bool q = false;
    while (p < line.size() && (line[p] == ' ' || line[p] == '\t' || line[p] == ',')) ++p;
    while (p < line.size()) {
      const char c = line[p];
      if (!q && (c == ' ' || c == '\t' || c == ',')) break;
      ++p;
      if (c == '"') {
        q = !q;
        continue;
      }
      word += c;
    }
    if (p < line.size()) ++p;
    return int(word.size());
  }
  // 80006E1C: a number: "$hex", "0xhex", else decimal (0 for none).
  int next_int() {
    next_word();
    const char* s = word.c_str();
    if (!*s) return 0;
    if (s[0] == '$') return int(std::strtoul(s + 1, nullptr, 16));                                    // NuHexStringToI
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return int(std::strtoul(s + 2, nullptr, 16));
    return int(std::strtol(s, nullptr, 10));  // 80007FF8
  }
};

NuTexAnimProg* g_cur = nullptr;  // DAT_8040A2F8

void emit(int v) { g_cur->code.push_back(std::int16_t(v)); }

// The label / name lookups: the word cut to 20 characters, found (case-insensitive) or added.
int find_add(std::vector<std::string>& names, std::string w, std::size_t max, const char* full) {
  if (w.size() > 0x14) w.resize(0x14);
  for (std::size_t k = 0; k < names.size(); ++k)
    if (ieq(names[k].c_str(), w.c_str())) return int(k);
  if (names.size() >= max) fatal("%s", full);
  names.push_back(w);
  return int(names.size()) - 1;
}
int label_index(const std::string& w) {
  return find_add(g_labels, w, 64, "Tex Anim Assembler Fatal Error: too many labels");
}
int xdef_index(const std::string& w) {
  return find_add(g_xdefs, w, 256, "Tex Anim Assembler Fatal Error: too many xdefs");
}

// The condition word of btex / untiltex.
int condition(FPar& f) {
  f.next_word();
  const char* w = f.word.c_str();
  if (w[0] == '<') return w[1] == '=' ? 3 : w[1] == '>' ? 5 : 1;
  if (w[0] == '!') return 5;
  if (w[0] == '=') return 0;
  if (w[0] == '>') return w[1] == '=' ? 4 : 2;
  fatal("unknown condition '%s' at line %d", w, f.line_no);
}

std::int16_t ticks(int frames) {  // n x (1/60) x 4096, in single precision
  return std::int16_t(int(float(frames) * (1.0f / 60.0f) * 4096.0f));  // DAT_8018FCF8 / DAT_8018FCFC
}

// The command table 801B14E8.
struct Cmd {
  const char* name;
  void (*fn)(FPar&);
};
const Cmd kCmds[] = {
    {"scriptmask", [](FPar& f) { g_cur->scene_mask = std::int16_t(f.next_int()); }},  // 80015F7C
    {"tex", [](FPar& f) { emit(0); emit(f.next_int()); }},                             // 80015FA4
    {"texr", [](FPar& f) { emit(1); emit(f.next_int()); }},                            // 80016000
    {"texadj", [](FPar& f) {                                                           // 8001605C
       const int a = f.next_int(), b = f.next_int(), c = f.next_int();
       emit(2); emit(a); emit(b); emit(c);
     }},
    {"texadjr", [](FPar& f) {  // 800143B8
       const int a = f.next_int(), b = f.next_int(), c = f.next_int(), d = f.next_int();
       emit(3); emit(a); emit(b); emit(c); emit(d);
     }},
    {"wait", [](FPar& f) {  // 8001448C
       const int n = f.next_int(), r = f.next_int();
       emit(4); emit(ticks(n)); emit(ticks(r));
     }},
    {"rate", [](FPar& f) {  // 8001459C
       const int n = f.next_int(), r = f.next_int();
       emit(7); emit(ticks(n)); emit(ticks(r));
     }},
    {"on", [](FPar& f) {  // 8001610C
       const unsigned b = unsigned(f.next_int());
       if (b >= 32) fatal("on: bit %s out of range", f.word.c_str());  // (not checked in the original)
       g_cur->on[b] = int(g_cur->code.size());
       g_cur->on_mask |= 1u << b;
     }},
    {"off", [](FPar& f) {  // 80016154
       const unsigned b = unsigned(f.next_int());
       if (b >= 32) fatal("off: bit %s out of range", f.word.c_str());  // (not checked in the original)
       g_cur->off[b] = int(g_cur->code.size());
       g_cur->off_mask |= 1u << b;
     }},
    {"label", [](FPar& f) {  // 8001619C
       f.next_word();
       g_label_pc[label_index(f.word)] = int(g_cur->code.size());
     }},
    {"goto", [](FPar& f) { f.next_word(); emit(9); emit(label_index(f.word)); }},  // 800147CC
    {"btex", [](FPar& f) {                                                        // 80014A1C
       const int c = condition(f);
       const int v = f.next_int();
       f.next_word();
       const int l = label_index(f.word);
       emit(0xB); emit(c); emit(v); emit(l);
     }},
    {"gosub", [](FPar& f) { f.next_word(); emit(10); emit(label_index(f.word)); }},  // 80014C5C
    {"ret", [](FPar&) { emit(0xC); }},                                              // 800162A0
    {"repeat", [](FPar& f) {                                                        // 800162C8
       int n = f.next_int();
       if (n == 0) n = 0xFFFF;
       const int r = f.next_int();
       emit(0xD); emit(n); emit(r);
     }},
    {"repend", [](FPar&) { emit(0xE); }},  // 80016360
    {"untiltex", [](FPar& f) {             // 80014D84
       const int c = condition(f);
       const int v = f.next_int();
       emit(0xF); emit(c); emit(v);
     }},
    {"end", [](FPar&) { emit(0x10); }},  // 80016388
    {"scriptname", [](FPar& f) {         // 800163B0
       f.next_word();
       g_cur->name = f.word.substr(0, 0x20);
     }},
    {"xdef", [](FPar& f) {  // 800146AC
       f.next_word();
       const int k = xdef_index(f.word);
       if (g_cur->xdefs >= 32) fatal("xdef: more than 32 in %s", g_cur->name.c_str());  // (not checked in the original)
       g_cur->xdef_name[g_cur->xdefs] = std::int16_t(k);
       g_cur->xdef_pc[g_cur->xdefs] = std::int16_t(g_cur->code.size());
       ++g_cur->xdefs;
     }},
    {"xref", [](FPar& f) { f.next_word(); emit(0x11); emit(xdef_index(f.word)); }},  // 800148F4
};

// 80014274: the label indices of goto / gosub / btex replaced by their pcs.
void fix_labels(NuTexAnimProg& pr) {
  std::vector<std::int16_t>& c = pr.code;
  std::size_t i = 0;
  while (i < c.size()) {
    int len = 0, at = -1;
    switch (c[i]) {
      case 0: case 1: case 0x11: len = 2; break;
      case 2: case 0xB: len = 4; break;
      case 3: len = 5; break;
      case 4: case 7: case 0xD: case 0xF: len = 3; break;
      case 9: case 10: len = 2; break;
      case 0xC: case 0xE: case 0x10: len = 1; break;
      default:  // (5, 6, 8 and others: the original loops for ever)
        fatal("texanm fix-up: unknown opcode in %s", pr.name.c_str());
    }
    if (c[i] == 9 || c[i] == 10) at = int(i) + 1;
    if (c[i] == 0xB) at = int(i) + 3;
    if (at >= 0 && std::size_t(at) < c.size()) c[std::size_t(at)] = std::int16_t(g_label_pc[c[std::size_t(at)] & 63]);
    i += std::size_t(len);
  }
}

bool trace_on() {
  static const bool t = std::getenv("LSW_TRACE_TEXANM") != nullptr;  // (not in the original)
  return t;
}
}  // namespace

void NuTexAnimInit() {
  g_progs = nullptr;
  g_scenes.clear();
  g_on = 0;
  g_xdefs.clear();
  g_bits = 0;
  g_off = 0;
}

const NuTexAnimProg* NuTexAnimAssemble(const char* path) {
  g_labels.clear();  // (the 0x540 bytes of 8020A558 cleared, DAT_8040A2F0 = 0)
  const int size = NuFileSize(path);  // (80006C78: nufpar open)
  if (size < 0) return nullptr;
  std::string text(std::size_t(size), '\0');
  if (size > 0 && NuFileLoadBuffer(path, text.data(), size) != size) return nullptr;
  g_store.emplace_back();
  NuTexAnimProg& pr = g_store.back();
  g_cur = &pr;
  FPar f(text);
  while (f.next_line()) {
    const int n = f.next_word();
    if (!n) continue;
    bool found = false;
    for (const Cmd& c : kCmds)  // 800069F4
      if (ieq(c.name, f.word.c_str())) {
        c.fn(f);
        found = true;
        break;
      }
    if (found || f.word.empty()) continue;
    if (f.word.back() == ':') {  // a label definition
      f.word.pop_back();
      g_label_pc[label_index(f.word)] = int(pr.code.size());
    }
  }
  fix_labels(pr);
  pr.next = g_progs;
  if (g_progs) g_progs->prev = &pr;
  pr.prev = nullptr;
  g_progs = &pr;
  if (trace_on()) {
    std::fprintf(stderr, "[texanm] %s: \"%s\" mask %d on %08X off %08X xdefs %d code", path, pr.name.c_str(),
                 pr.scene_mask, pr.on_mask, pr.off_mask, pr.xdefs);
    for (std::int16_t v : pr.code) std::fprintf(stderr, " %d", v);
    std::fprintf(stderr, "\n");
  }
  return &pr;
}

void NuTexAnimAssembleAll() {
  static const char* const kList[] = {  // 801BC904
      "ats\\anakinspod.ats", "ats\\anakinbows.ats", "ats\\anakinkilling.ats", "ats\\blink_01.ats",
      "ats\\blink_02.ats", "ats\\blink_03.ats", "ats\\boost1.ats", "ats\\boost2.ats", "ats\\boost3.ats",
      "ats\\boost4.ats", "ats\\coin.ats", "ats\\coin_pause.ats", "ats\\control.ats", "ats\\gasganospod.ats",
      "ats\\helpobi.ats", "ats\\hologram1.ats", "ats\\hologramnoise.ats", "ats\\lightening1.ats",
      "ats\\quidie.ats", "ats\\sebulbaspod.ats", "ats\\sebulbaspod.ats", "ats\\sidius.ats", "ats\\play8.ats"};
  for (const char* p : kList)
    if (!NuTexAnimAssemble(p)) std::fprintf(stderr, "Unable to load animated texture script \"%s\"\n", p);  // (NuDebugMsg)
}

const NuTexAnimProg* NuTexAnimFindProg(const char* name) {
  for (const NuTexAnimProg* p = g_progs; p; p = p->next)
    if (ieq(p->name.c_str(), name)) return p;
  return nullptr;
}

void NuTexAnimStateInit(NuTexAnimState& st, NuMtl* mtl, const std::int16_t* frames, const NuTexAnimProg* prog) {
  st.prog = prog;
  st.mtl = mtl;
  st.frames = frames;
  st.frame = 0;
  st.pc = 0;
  st.loops = 0;
  st.calls = 0;
  st.rate = 0;
  st.rate_rand = 0;
  st.wait = 0;
  st.flags &= 0x7FFFFFFFu;  // (in a buffer: not numem's)
}

void NuTexAnimRegister(NuTexAnim* first) {
  // (8000A8A8 / 8000A8A4 around: interrupts off / on)
  if (g_scenes.size() >= kNodes) return;  // (the pool empty: not registered)
  g_scenes.push_front(first);
}

void NuTexAnimUnregister(NuTexAnim* first) {
  auto it = std::find(g_scenes.begin(), g_scenes.end(), first);
  if (it != g_scenes.end()) g_scenes.erase(it);
}

void NuTexAnimSignals(std::uint32_t bits) {
  const std::uint32_t old = g_bits;
  g_bits = bits;
  g_off = (bits ^ old) & ~bits;
  g_on = (bits ^ old) & bits;
  static const bool trace = std::getenv("LSW_TRACE_TEXANM") != nullptr;  // (not in the original)
  if (trace && (g_on | g_off)) std::fprintf(stderr, "[texanm] switches %08X (on %08X, off %08X)\n", bits, g_on, g_off);
}

void NuTexAnimUpdate() {
  g_step = 0x44;
  g_mask = 0xFFFF;
  g_dt = 1.0f / 60.0f;  // DAT_8018FF24
  (void)g_step, (void)g_mask, (void)g_dt;
  for (NuTexAnim* first : g_scenes)
    for (NuTexAnim* a = first; a; a = a->next) process(a->state);  // (records with a state, +0x14)
}

std::uint32_t NuTexAnimSignalsOn() { return g_on; }
std::uint32_t NuTexAnimSignalsOff() { return g_off; }

}  // namespace lsw
