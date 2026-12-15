// gameapi ai/aisys/aiscript.c (port): the AI scripts. See aiscript.hpp.
#include <set>
#include "game/sfx_queue.hpp"
#include "game/pathcnx.hpp"
#include "game/force_moves.hpp"
#include "game/force_throw.hpp"
#include "game/turrets.hpp"
#include "game/main.hpp"
#include "game/aiscript.hpp"
#include "nu2/nustring.hpp"
#include "game/level_sounds.hpp"
#include "game/camera.hpp"
#include "game/head_turn.hpp"
#include "game/aisys.hpp"
#include "game/aiaware.hpp"
#include "game/gamepad.hpp"
#include "game/aimove.hpp"
#include "nu2/numath.hpp"
#include "game/creature.hpp"
#include "game/minicut.hpp"
#include "nu2/gcutscn.hpp"
#include "game/level_cbs.hpp"
#include "game/socksys.hpp"
#include "game/emitters.hpp"
#include "game/hints.hpp"
#include "game/force.hpp"
#include "game/obstacles.hpp"
#include "game/character.hpp"
#include "game/pickups.hpp"
#include "game/level.hpp"
#include "game/level_doors.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuspecial.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "game/parts.hpp"
#include "game/debris.hpp"
#include "nu2/nufile.hpp"

#include <map>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#ifndef _WIN32
#include <strings.h>
#endif

namespace lsw {

int CurrentLevelId();  // main.cpp: DAT_804093AC

namespace {
bool word_c_is_stub(const ScpWordC* w);  // (LSW_STUB_SURVEY, below)
bool word_a_is_stub(const ScpWordA* w);
void stub_survey_word(const char* name, std::uint32_t addr, bool stub, const std::string& script, const std::string& state);

#include "game/aiscript_words.inc"

std::vector<std::unique_ptr<Script>> g_global;  // DAT_8040AF30

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_SCRIPTS") != nullptr;
  return t;
}

int ieq(const char* a, const char* b) {  // nustring_80007DA4 == 0 (case-insensitive)
#ifdef _WIN32
  return _stricmp(a, b) == 0;
#else
  return strcasecmp(a, b) == 0;
#endif
}

// nustring_80007CA8: the first case-insensitive occurrence of b in a (null none).
const char* istrstr(const char* a, const char* b) {
  for (; *a; ++a) {
    const char *p = a, *q = b;
    while (*q && *p && std::tolower(static_cast<unsigned char>(*p)) == std::tolower(static_cast<unsigned char>(*q))) {
      ++p;
      ++q;
    }
    if (!*q) return a;
  }
  return nullptr;
}

int atoi_(const char* s) {  // nustring_80007FF8
  int sign = 0, v = 0;
  if (*s == '-') {
    sign = -1;
    ++s;
  }
  while (unsigned(*s - '0') < 10) v = v * 10 + (*s++ - '0');
  return sign ? v * sign : v;
}

float atof_(const char* s) { return float(std::atof(s)); }  // fn_800077E8

// fn_8000C038: the game's random float in [0, 1) (DAT_80407B40 = x 0x19660D + 0x3C6EF35F; seed 0 at boot, 8000C108
// reseeds). Its other 60-odd callers are not in the port, so the sequence differs from the original's.
std::uint32_t g_seed = 0;
float rand01() {
  g_seed = g_seed * 0x19660Du + 0x3C6EF35Fu;
  const std::uint32_t bits = (g_seed & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}

// --- the file parser (nufpar) ---

// 80006398: the next line. A ';' outside quotes ends it; lines with no character but blanks are skipped.
struct Lines {
  const std::string& t;
  std::size_t i = 0;
  explicit Lines(const std::string& text) : t(text) {}
  bool next(std::string& out) {
    out.clear();
    bool seen = false, q = false;
    while (i < t.size()) {
      const char c = t[i++];
      if (c == '\r' || c == '\n') {
        if (c == '\r' && i < t.size()) ++i;  // (the character after a CR is skipped)
        if (seen) return true;
        out.clear();
        continue;
      }
      if (c == '"') {
        q = !q;
        out += c;
        seen = true;
        continue;
      }
      if (c == ' ' || c == '\t') {
        out += c;
        continue;
      }
      if (c == ';' && !q) {
        while (i < t.size() && t[i] != '\r' && t[i] != '\n') ++i;
        if (seen) return true;
        out.clear();
        continue;
      }
      out += c;
      seen = true;
    }
    return seen;
  }
};

// 800068F4: the next word of the line. Blanks and commas separate; quotes group and are dropped ("" is a word).
struct Words {
  std::string line;
  std::size_t p = 0;
  std::string tok() {
    std::string r;
    bool q = false, sawq = false;
    while (p < line.size()) {
      const char c = line[p];
      if ((c == ' ' || c == '\t' || c == ',') && !q) {
        if (!r.empty()) {
          ++p;
          return r;
        }
      } else if (c == '"') {
        q = !q;
        sawq = true;
      } else {
        r += c;
      }
      ++p;
      if (sawq && !q && r.empty()) return r;
    }
    return r;
  }
};

const ScpWordC* find_cond(const std::string& n) {
  for (const ScpWordC& w : kGameCond)  // (DAT_80408CC8 first)
    if (ieq(w.name, n.c_str())) return &w;
  for (const ScpWordC& w : kSysCond)
    if (ieq(w.name, n.c_str())) return &w;
  return nullptr;
}
const ScpWordA* find_action(const std::string& n) {
  for (const ScpWordA& w : kGameAct)  // (DAT_80408CCC first)
    if (ieq(w.name, n.c_str())) return &w;
  for (const ScpWordA& w : kSysAct)
    if (ieq(w.name, n.c_str())) return &w;
  return nullptr;
}

// 8007D248's state while one file is read (DAT_80408CB8.. / CC0 / CC4 / CD0 / CD4).
struct Parser {
  Lines lines;
  Script& s;
  int depth = 0;                                   // nufpar +0x540: the table stack (0 = 801BC068, 1 = 801BC040)
  ScpState* state = nullptr;                       // DAT_80408CC4
  std::vector<std::unique_ptr<ScpRef>>* refs = nullptr;  // DAT_80408CD0
  Parser(const std::string& text, Script& sc) : lines(text), s(sc) {}

  bool line(Words& w) {
    w.p = 0;
    return lines.next(w.line);
  }

  // 8007BFD8: "if <word> ["arg"] <op> <value> [goto <state> | and]" lines up to "}".
  void conditions(std::vector<ScpCond>& out) {
    Words w;
    for (;;) {
      if (!line(w)) return;
      std::string t = w.tok();
      if (t == "}") return;
      if (!ieq(t.c_str(), "IF")) continue;
      t = w.tok();
      const ScpWordC* word = find_cond(t);
      if (!word) continue;
      ScpCond c;
      c.w = word;
      stub_survey_word(word->name, word->eval_addr, word_c_is_stub(word), s.name, state ? state->name : std::string());  // (LSW_STUB_SURVEY)
      auto op = [](const std::string& x, std::uint8_t& o) {
        if (x == "=" || x == "==") o = 0;
        else if (x == "<") o = 1;
        else if (x == ">") o = 2;
        else if (x == "!=") o = 3;
        else return false;
        return true;
      };
      t = w.tok();
      if (!op(t, c.op)) {
        c.arg = t;  // (the argument, then the operator)
        t = w.tok();
        op(t, c.op);
      }
      t = w.tok();
      if (const char* pm = istrstr(t.c_str(), "param")) {
        c.param = std::uint8_t(atoi_(pm));  // (atoi of "param...": 0)
        c.use_param = c.param < 4;
      } else {
        for (int i = 0; i < 4; ++i)
          if (!s.param_name[i].empty() && ieq(s.param_name[i].c_str(), t.c_str())) {
            c.use_param = true;
            c.param = std::uint8_t(i);
            break;
          }
      }
      if (!c.use_param) c.value = atof_(t.c_str());
      t = w.tok();
      if (ieq(t.c_str(), "goto")) c.goto_name = w.tok();
      else if (ieq(t.c_str(), "and")) c.and_next = true;
      out.push_back(std::move(c));
    }
  }

  // 8007C534: "<word> ["arg"]..." lines up to "}".
  void actions(std::vector<ScpAction>& out) {
    Words w;
    for (;;) {
      if (!line(w)) return;
      const std::string t = w.tok();
      if (t == "}") return;
      const ScpWordA* word = find_action(t);
      if (!word) continue;
      ScpAction a;
      a.w = word;
      stub_survey_word(word->name, word->addr, word_a_is_stub(word), s.name, state ? state->name : std::string());  // (LSW_STUB_SURVEY)
      for (;;) {
        std::string x = w.tok();
        if (x.empty() || 64 <= a.args.size()) break;
        a.args.push_back(std::move(x));
      }
      out.push_back(std::move(a));
    }
  }

  // 8007CE54: Script= / ReturnState= / Source= / CONDITIONS lines up to "}". Without Script= it is dropped;
  // without Source= both lists are searched.
  void refscript() {
    if (!refs) return;
    auto r = std::make_unique<ScpRef>();
    Words w;
    while (line(w)) {
      const std::string t = w.tok();
      if (t.empty()) continue;
      if (t == "}") break;
      if (const char* p = istrstr(t.c_str(), "Script")) r->script = p + 7;
      else if (const char* p2 = istrstr(t.c_str(), "ReturnState")) r->ret = p2 + 12;
      else if (ieq(t.c_str(), "CONDITIONS")) conditions(r->conds);
      else if (istrstr(t.c_str(), "Source")) {
        if (istrstr(t.c_str(), "Global")) r->src |= 0x80000000u;
        else if (istrstr(t.c_str(), "Level")) r->src |= 0x40000000u;
      }
    }
    if (r->script.empty()) {
      std::fprintf(stderr, "[script] %s: xRefScript (no Script=)\n", s.name.c_str());  // (8000995C's warning)
      return;
    }
    if (!(r->src & 0xC0000000u)) r->src |= 0xC0000000u;
    refs->push_back(std::move(r));
  }

  // 800069F4: the line's first word dispatched in the current table.
  void dispatch(Words& w) {
    const std::string t = w.tok();
    if (t.empty() || t[0] == ';') return;
    if (depth == 0) {  // 801BC068
      if (ieq(t.c_str(), "STATE")) parse_state(w);
      else if (ieq(t.c_str(), "PARAM")) param(w);
      else if (ieq(t.c_str(), "REFERENCESCRIPT")) refscript();
      else if (ieq(t.c_str(), "DERIVEFROMSCRIPT")) stub_hit(0x8007CC34, "script: DERIVEFROMSCRIPT (unused on the disc)");
    } else {  // 801BC040
      if (ieq(t.c_str(), "CONDITIONS")) conditions(state->conds);
      else if (ieq(t.c_str(), "ACTIONS")) actions(state->actions);
      else if (ieq(t.c_str(), "REFERENCESCRIPT")) refscript();
      else if (t == "}") {
        if (0 <= depth) --depth;  // 80083A4C -> 80006E04
      }
    }
  }

  // 8007CAFC: "PARAM <0..3> <name> <value>".
  void param(Words& w) {
    std::string n = w.tok();
    int i = 0;
    if (!n.empty()) {
      if (n[0] == '$') i = int(std::strtoul(n.c_str() + 1, nullptr, 16));
      else if (n[0] == '0' && (n[1] == 'x' || n[1] == 'X')) i = int(std::strtoul(n.c_str() + 2, nullptr, 16));
      else i = atoi_(n.c_str());
    }
    if (unsigned(i) >= 4) return;
    const std::string name = w.tok();
    if (name.empty()) return;
    s.param_name[i] = name;
    const std::string v = w.tok();
    s.param_value[i] = v.empty() ? 0.0f : atof_(v.c_str());
  }

  // 8007C8A4: "STATE <name>": "Base" goes first. Its lines are read here to the end of the file: after its "}"
  // the outer table is current again, so the next STATE nests (and a REFERENCESCRIPT outside a state still goes
  // to the last state's list).
  void parse_state(Words& w) {
    const std::string n = w.tok();
    if (n.empty()) return;
    auto st = std::make_unique<ScpState>();
    st->name = n;
    ScpState* p = st.get();
    if (ieq(n.c_str(), "Base")) s.states.insert(s.states.begin(), std::move(st));
    else s.states.push_back(std::move(st));
    state = p;
    refs = &p->refs;
    if (depth < 7) ++depth;  // 80006DD4(801BC040)
    Words l;
    while (line(l)) dispatch(l);
    if (0 <= depth) --depth;  // 80006E04
    state = nullptr;
    refs = nullptr;
  }

  void run() {
    Words w;
    while (line(w)) {
      refs = &s.refs;  // DAT_80408CD0 = script +0x40 before each top-level line
      dispatch(w);
    }
  }
};

ScpState* state_by_name(Script& s, const std::string& n) {
  if (n.empty()) return nullptr;
  for (auto& st : s.states)
    if (ieq(st->name.c_str(), n.c_str())) return st.get();
  return nullptr;
}

void resolve_gotos(Script& s) {  // 8007D248's end (+0x20)
  for (auto& st : s.states)
    for (ScpCond& c : st->conds) c.target = state_by_name(s, c.goto_name);
}

// 8007D248: one script from "<dir>\<name>".
std::unique_ptr<Script> parse_file(const std::string& dir, const std::string& file) {
  const std::string path = dir + "\\" + file;
  const int n = NuFileSize(path.c_str());
  if (n <= 0) return nullptr;
  std::string text(std::size_t(n), '\0');
  if (NuFileLoadBuffer(path.c_str(), text.data(), n) != n) return nullptr;
  if (const char* d = std::getenv("LSW_DUMP_SCRIPTS")) {  // (not in the original) the text to <d>/<file>
    if (FILE* f = std::fopen((std::string(d) + "/" + [&] { std::string t = dir + "_" + file; for (char& ch : t) if (ch == 92 || ch == 47 || ch == 58) ch = 95; return t; }()).c_str(), "wb")) {
      std::fwrite(text.data(), 1, text.size(), f);
      std::fclose(f);
    }
  }
  auto s = std::make_unique<Script>();
  const std::size_t dot = file.rfind('.');
  s->name = file.substr(0, dot);  // (nustring_80007BFC of the name without ".scp")
  Parser p(text, *s);
  p.run();
  resolve_gotos(*s);
  return s;
}

// 8007E3CC: script.txt's names, each "<name>.scp".
void load_folder(const std::string& dir, std::vector<std::unique_ptr<Script>>& out, bool level) {
  const std::string list = dir + "\\script.txt";
  const int n = NuFileSize(list.c_str());
  if (n <= 0) return;
  std::string text(std::size_t(n), '\0');
  if (NuFileLoadBuffer(list.c_str(), text.data(), n) != n) return;
  Lines ls(text);
  Words w;
  std::vector<std::string> names;
  while (ls.next(w.line)) {
    w.p = 0;
    names.push_back(w.tok() + ".scp");
  }
  int states = 0;
  for (const std::string& f : names) {
    auto s = parse_file(dir, f);
    if (!s) continue;
    if (level) s->flags |= 0x80000000u;
    states += int(s->states.size());
    out.push_back(std::move(s));
  }
  std::fprintf(stderr, "[script] %s: %zu scripts, %d states\n", dir.c_str(), out.size(), states);
  // (8007E064, DERIVEFROMSCRIPT's merge: no shipped script derives.)
}

Script* find_in(std::vector<std::unique_ptr<Script>>& v, const char* name);
}  // namespace

void AIScriptsSoundUsers(LevelWorld& w, AiSys* s) {  // 8013560C
  const std::vector<std::unique_ptr<Script>>& list = s ? s->scripts : g_global;
  for (const std::unique_ptr<Script>& sc : list)
    for (const std::unique_ptr<ScpState>& st : sc->states)
      for (const ScpAction& a : st->actions) {
        if (!a.w || a.w->addr != 0x80134C48) continue;  // (the word's handler: PlaySfx)
        for (const std::string& arg : a.args)
          if (const char* n = NuStrIStr(arg.c_str(), "name=")) LevelSoundUserAdd(w, nullptr, n + 5, -1);
      }
}

namespace {
Script* find_in(std::vector<std::unique_ptr<Script>>& v, const char* name) {
  for (auto& s : v)
    if (ieq(name, s->name.c_str())) return s.get();
  return nullptr;
}

// 8007E550: a script's references resolved (level list first when Source=Level, then the global one, else the
// global "default"); ReturnState in this script; their conditions' parse.
void link_refs(AiSys& sys, Script& sc) {
  auto resolve = [&](ScpRef& r) -> Script* {
    if (!r.script.empty()) {
      if (r.src & 0x40000000u)
        if (Script* f = find_in(sys.scripts, r.script.c_str())) return f;
      if (r.src & 0x80000000u)
        if (Script* f = find_in(g_global, r.script.c_str())) return f;
    }
    return find_in(g_global, "default");
  };
  auto parse_conds = [&](std::vector<ScpCond>& cs) {
    for (ScpCond& c : cs)
      if (c.w && c.w->parse) c.parsed = c.w->parse(&sys, c.arg);
  };
  for (std::size_t i = 0; i < sc.refs.size();) {
    ScpRef& r = *sc.refs[i];
    r.resolved = resolve(r);
    if (!r.resolved || r.resolved == &sc) {
      sc.refs.erase(sc.refs.begin() + std::ptrdiff_t(i));
      continue;
    }
    r.ret_state = state_by_name(sc, r.ret);
    parse_conds(r.conds);
    ++i;
  }
  for (auto& st : sc.states)
    for (auto& rp : st->refs) {
      ScpRef& r = *rp;
      r.resolved = resolve(r);
      // (The original removes an unresolved or self reference from the script's list (+0x40), not the state's:
      // the state keeps it. No shipped state references its own script.)
      if (!r.resolved || r.resolved == &sc) stub_hit(0x8007E550, "script: a state reference to itself / nothing");
      r.ret_state = state_by_name(sc, r.ret);
      parse_conds(r.conds);
    }
}

void link_script(AiSys& sys, Script& sc) {  // 8007E97C's body per script
  for (auto& st : sc.states)
    for (ScpCond& c : st->conds)
      if (c.w && c.w->parse) c.parsed = c.w->parse(&sys, c.arg);
  sc.base = state_by_name(sc, "Base");
  link_refs(sys, sc);
}

// --- the machine ---

void goto_state(ScriptCtx& ctx, ScpState* st) {  // (inlined: +0x10 = 0, +8 = st, +0xC = its first action)
  // Test hook (not in the original): LSW_SCRIPT_STATE=<from>:<to>[,<from>:<to>...] sends a script entering state
  // <from> to <to> instead.
  static const std::vector<std::pair<std::string, std::string>> redirects = [] {
    std::vector<std::pair<std::string, std::string>> v;
    const char* e = std::getenv("LSW_SCRIPT_STATE");
    std::string s = e ? e : "";
    for (std::size_t at = 0; at < s.size();) {
      std::size_t end = s.find(',', at);
      if (end == std::string::npos) end = s.size();
      const std::string pair = s.substr(at, end - at);
      const std::size_t colon = pair.find(':');
      if (colon != std::string::npos) v.emplace_back(pair.substr(0, colon), pair.substr(colon + 1));
      at = end + 1;
    }
    return v;
  }();
  if (ctx.script)
    for (const auto& r : redirects)
      if (ieq(st->name.c_str(), r.first.c_str())) {
        if (ScpState* to = state_by_name(*ctx.script, r.second)) st = to;
        break;
      }
  ctx.pending = nullptr;
  ctx.state = st;
  ctx.action = -1;
  if (!st->actions.empty()) {
    ctx.action = 0;
    ctx.flags |= 0x80000000u;
  }
}

// 8007EFA0(dt, aisys, list, creature, rec, ctx): the first condition that holds (an "and" chain holds when all of
// it does), null none. A word with no evaluation (PreviousResult) compares the list's last value.
const ScpCond* eval_list(AiSys* s, const std::vector<ScpCond>& list, ScriptCtx* rec, ScriptCtx& ctx) {
  float v = 0.0f;  // DAT_8019BE10
  for (std::size_t i = 0; i < list.size(); ++i) {
    const ScpCond& c = list[i];
    bool ok = false;
    if (c.w) {
      if (c.w->eval) v = c.w->eval(s, ctx, rec, c);
      const float x = c.use_param ? ctx.params[c.param] : c.value;
      static const char* tc = std::getenv("LSW_TRACE_COND");  // (not in the original): <word> evaluations
      if (tc && c.w->name && ieq(tc, c.w->name)) {
        static const char* const kOp[] = {"==", "<", ">", "!="};
        std::fprintf(stderr, "[cond] %s %s(%s: %lld) %g %s %g -> %s\n", ctx.state ? ctx.state->name.c_str() : "-", c.w->name, c.arg.c_str(),
                     static_cast<long long>(c.parsed), v,
                     c.op < 4 ? kOp[c.op] : "?", x, c.goto_name.c_str());
      }
      switch (c.op) {
        case 0: ok = v == x; break;
        case 1: ok = v < x; break;
        case 2: ok = x < v; break;
        case 3: ok = v != x; break;
        default: break;
      }
    }
    if (ok) {
      if (!c.and_next) return &c;
    } else {
      while (i < list.size() && list[i].and_next) ++i;  // (to the chain's last)
      if (list.size() <= i) return nullptr;
    }
  }
  return nullptr;
}

const void* spawn_of(AiSys* s, ScriptCtx* rec) {  // +0xA6 (creature +0x346): its spawn record
  if (!s || !rec || !rec->creature || rec->creature->x346 == 0xFF) return nullptr;
  if (rec->creature->x346 >= s->spawns.size()) return nullptr;
  return &s->spawns[rec->creature->x346];
}

// 8007F130: a reference taken: the script's own (+0x40), then the state's (+0x1C). One holds when its conditions
// do (or it has none) and its script's Base conditions lead to a state other than Base; the context goes there.
bool take_ref(AiSys* s, ScriptCtx* rec, ScriptCtx& ctx) {
  if (!ctx.script || 4 <= ctx.depth) return false;
  auto try_list = [&](std::vector<std::unique_ptr<ScpRef>>& v) -> bool {
    for (auto& rp : v) {
      ScpRef& r = *rp;
      if (!r.conds.empty() && !eval_list(s, r.conds, rec, ctx)) continue;
      if (!r.resolved || !r.resolved->base) continue;  // (the original reads Base's list through a null +0x38)
      const ScpCond* hit = eval_list(s, r.resolved->base->conds, rec, ctx);
      if (!hit || hit->target == r.resolved->base) continue;
      ctx.stack[ctx.depth++] = &r;
      AIScriptSet(s, rec, ctx, nullptr, nullptr, nullptr, false, r.resolved, hit->target);
      return true;
    }
    return false;
  };
  if (try_list(ctx.script->refs)) return true;
  return ctx.state && try_list(ctx.state->refs);
}

// Unported words (STAND-IN): conditions give 0, actions are done at once. None is live (parts 483 / 488 / 532): the
// only ones a disc script uses are in pod, podstart and crashpod, which the original never gives to a creature.
float cond_stub(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  stub_hit(c.w->eval_addr, c.w->name);
  return 0.0f;
}
std::intptr_t parse_stub(AiSys*, const std::string&) { return 0; }

Creature* creature_of(ScriptCtx* rec) { return rec ? rec->creature : nullptr; }

// 80083958: a value argument: a PARAM of the context's script by name ("param<n>": the n-th), else the number.
float arg_value(ScriptCtx* rec, const char* a) {
  if (!a) return 0.0f;  // DAT_8019C574
  if (rec) {
    if (const char* p = istrstr(a, "param")) {
      const unsigned i = unsigned(atoi_(p));
      if (i < 4 && rec->script) return rec->script->param_value[i];
    } else if (rec->script) {
      for (int i = 0; i < 4; ++i)
        if (!rec->script->param_name[i].empty() && std::strcmp(rec->script->param_name[i].c_str(), a) == 0)
          return rec->script->param_value[i];
    }
  }
  return atof_(a);
}

// --- messages (8008EE48 / 8008F968 / 8008FA44) ---

struct Message {
  char name[0x20] = {};  // +0x08
  float value = 0.0f;    // +0x28
  bool used = false;
};
Message g_msgs[0x40];
std::vector<Message*> g_msg_used, g_msg_free;  // +0x10 / +0x08

// 8008FA44(pool, name, 0): the message by name (32 characters, case-insensitive), else a new one (0 when the pool
// is full).
Message* message_get(const char* name) {
  if (!name) return nullptr;
  for (Message* m : g_msg_used) {
    bool eq = true;
    for (int k = 0; k < 0x20; ++k) {
      const char a = char(std::tolower(static_cast<unsigned char>(name[k])));
      const char b = char(std::tolower(static_cast<unsigned char>(m->name[k])));
      if (a != b) {
        eq = false;
        break;
      }
      if (!a) break;
    }
    if (eq) return m;
  }
  if (g_msg_free.empty()) return nullptr;
  Message* m = g_msg_free.front();
  g_msg_free.erase(g_msg_free.begin());
  g_msg_used.push_back(m);
  std::memset(m->name, 0, sizeof m->name);
  std::strncpy(m->name, name, sizeof m->name);  // (nustring_80007BA8(.., 0x20))
  m->value = 0.0f;
  return m;
}

// --- words ---

// PlayerRange (80083D30, part 265): the distance (8000CCA4) from player 1 (aisys +0x1380) to the record's creature
// (+0x6C); FLT_MAX (DAT_8019C5A4) with no record, creature, aisys or player 1.
// NumBaddies (801370AC; parse 801370A4 = 0): the creatures in use with +0x208 bit 1 (the baddies; dead ones too)
// plus the live parts (+0x128 < 0) with stop 800D5488 (a crate) whose creature (+0xD4) has +0x208 bit 1.
float c_num_baddies(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) {
  int n = CreatureCountFlag208(1u);
  for (int i = 0, k = PartsCount(); i < k; ++i)
    if (const Part* p = PartAt(i); p && (p->state & 0x80000000u) && p->stop == PartCrateStop && p->owner &&
                                   (p->owner->f208 & 1u))
      ++n;
  return float(n);
}

// GotBlaster (80135754): the creature's character entry (+0x64) has flag 0x80 (+4; a blaster user): 1.0
// (DAT_801AE8C4), else 0.0 (C8); no creature or entry: 0.
float c_got_blaster(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  return c && c->chr && (c->chr->flags() & 0x80u) ? 1.0f : 0.0f;
}

float c_player_range(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  if (!c || !s || !s->p1) return 3.4028235e38f;
  const float dx = s->p1->pos[0] - c->pos[0], dy = s->p1->pos[1] - c->pos[1], dz = s->p1->pos[2] - c->pos[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// NearestPlayerRange (80083D90, part 265): the smaller squared distance (8000CD08) from player 1 / player 2 (+0x1380 /
// +0x1384) to the record's creature, square-rooted (8000ECA4) unless it is still FLT_MAX (DAT_8019C5A8: no player).
float c_nearest_player_range(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  float d = 3.4028235e38f;
  if (!c || !s) return d;
  auto sq = [&](const Creature* p) {
    const float dx = p->pos[0] - c->pos[0], dy = p->pos[1] - c->pos[1], dz = p->pos[2] - c->pos[2];
    return dx * dx + dy * dy + dz * dz;
  };
  if (s->p1) d = sq(s->p1);
  if (s->p2) { const float e = sq(s->p2); if (e < d) d = e; }
  if (d != 3.4028235e38f) d = std::sqrt(d);
  return d;
}

// IAm (80135C44 / parse 80135C04 = p_creature, part 271): 1 (DAT_801AE930) when the record's creature is the one the
// argument named at link (8012D23C(aisys, arg, 0): a live creature by spawn record / character name / "player"..),
// or its character entry's (+0x64) name (+0x0C) is the argument (nustring_80007DA4, case ignored); else 0
// (DAT_801AE934; also with no record or creature).
float c_i_am(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const Creature* me = creature_of(rec);
  if (!me) return 0.0f;
  if (reinterpret_cast<std::intptr_t>(me) == c.parsed) return 1.0f;
  return me->chr && me->chr->file && ieq(me->chr->file, c.arg.c_str()) ? 1.0f : 0.0f;
}

// CategoryIs (80135D2C / parse 80135CBC, part 270): the argument is a category name (801D63C4, case ignored: Jedi,
// JediBaddie, Blaster, ZipUp, HighJump, Teleport, Astromech, Protocol), kept as its index (-1 unknown, or no aisys /
// argument). The value: 1 (DAT_801AE938) when the record's creature (+0x50) is of it (800CC284), else 0 (DAT_801AE93C).
std::intptr_t p_category(AiSys* s, const std::string& a) {
  if (!s || a.empty()) return -1;
  for (int i = 0; i < 8; ++i)
    if (ieq(CategoryName(i), a.c_str())) return i;
  return -1;
}
float c_category_is(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const Creature* me = creature_of(rec);
  return c.parsed != -1 && me && CreatureCategory(*me, int(c.parsed)) ? 1.0f : 0.0f;
}
// PlayerCategoryIs (80135D88 / the same parse 80135CBC): CategoryIs for player 1 (DAT_80409004 = aisys +0x1380)
// instead of the record's creature: 1.0 (DAT_801AE940) when it is of the category (800CC284), else 0.0 (DAT_801AE944).
float c_player_category_is(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const Creature* p = s ? s->p1 : nullptr;
  const bool on = c.parsed != -1 && p && CreatureCategory(*p, int(c.parsed));
  if (std::getenv("LSW_TRACE_PLAYER_CATEGORY")) {
    static int last[9] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
    const int k = c.parsed >= 0 && c.parsed < 8 ? int(c.parsed) : 8;
    if (last[k] != int(on)) {
      last[k] = int(on);
      std::fprintf(stderr, "[player category] %d (%s): %d\n", int(c.parsed),
                   c.parsed >= 0 && c.parsed < 8 ? CategoryName(int(c.parsed)) : "?", int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}

// BeenToLevel (80137318 / parse 80137270, part 269): the argument is a level name, found (nustring_80007DA4, case
// ignored) among the current world's area levels (world +0x1AC: the list +0, count +0x3A) by their level table name
// (801D68EC + level x 0xA8): its position there, else -1 (also with no aisys, argument, area). The value: that
// position's level state record (803EB190 + pos x 0x1D8, as entry +0x45 indexes it) +0x1D0 bit 31 (visited,
// 800CB8F0) as 1 / 0; 0 (DAT_801AEAC8) for -1.
std::intptr_t p_been_to_level(AiSys* s, const std::string& a) {
  const LevelWorld* w = CurrentWorld();
  if (!s || a.empty() || !w || !w->area_rec || w->area < 0) return -1;
  const std::int16_t* lv = AreaLevels(w->area);
  for (int i = 0; lv && lv[i] != -1; ++i)
    if (lv[i] >= 0 && lv[i] < kLevelCount && ieq(a.c_str(), Level(lv[i]).name)) return i;
  return -1;
}
float c_been_to_level(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  return c.parsed != -1 && LevelStateVisited(int(c.parsed)) ? 1.0f : 0.0f;
}

// RigidAnimFrame (801374D8 / parse 80137488): the argument names a special of the world's scene (world +0x1C0;
// 80012D00 with the warning); when it exists (800130F4) its animation record (8001384C, instance +0xC4), else 0. The
// value: that record's time (+0x4C, the frame); 1.0 (DAT_801AEAD8) without one.
std::intptr_t p_rigid_anim_frame(AiSys*, const std::string& a) {
  LevelWorld* w = CurrentWorld();
  if (!w || !w->scene) return 0;
  NuSpecial sp;
  NuSpecialFind(w->scene.get(), &sp, a.c_str(), 1);
  const NuInstAnim* r = NuSpecialExists(&sp) ? NuSpecialAnim(sp) : nullptr;
  if (std::getenv("LSW_TRACE_RIGID"))  // (not in the original)
    std::printf("[rigid] %s: %s%s\n", a.c_str(), NuSpecialExists(&sp) ? "found" : "none", r ? ", animated" : "");
  return reinterpret_cast<std::intptr_t>(r);
}
float c_rigid_anim_frame(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const NuInstAnim* r = reinterpret_cast<const NuInstAnim*>(c.parsed);
  if (r && std::getenv("LSW_TRACE_RIGID") && (r->flags & 0x80000000u))  // (not in the original)
    std::printf("[rigid] frame %.2f\n", r->time);
  return r ? r->time : 1.0f;
}

// AnimationFinished (80137428 / parse 80137488 = RigidAnimFrame's 801373D8: the world scene's special by name ->
// its instance animation record, 8001384C): 1.0 (DAT_801AEAD0) when the record is not playing (+0x50 bit 31 clear),
// the scene's animation it plays (world +0x1C0, +0x50[+0x5C]) exists and its end frame (the animation's first
// float) is at or below the record's time (+0x4C); else 0.0 (DAT_801AEAD4).
float c_animation_finished(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const NuInstAnim* r = reinterpret_cast<const NuInstAnim*>(c.parsed);
  bool on = false;
  if (r && !(r->flags & 0x80000000u)) {
    LevelWorld* w = CurrentWorld();
    const NuGScn* sc = w ? w->scene.get() : nullptr;
    const std::uint8_t* a =
        sc && std::size_t(r->anim) < sc->anims.size() ? sc->anims[std::size_t(r->anim)] : nullptr;
    if (a) {
      const std::uint32_t u = (std::uint32_t(a[0]) << 24) | (std::uint32_t(a[1]) << 16) | (std::uint32_t(a[2]) << 8) | a[3];
      float end;
      std::memcpy(&end, &u, 4);
      on = end <= r->time;
    }
  }
  if (std::getenv("LSW_TRACE_ANIM_FINISHED")) {  // (not in the original)
    static std::map<const void*, int> last;
    auto it = last.find(r);
    if (it == last.end() || it->second != int(on)) {
      last[r] = int(on);
      std::fprintf(stderr, "[animation finished] record %p (time %.2f, %s): %d\n", static_cast<const void*>(r),
                   r ? r->time : 0.0f, r && (r->flags & 0x80000000u) ? "playing" : "stopped", int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}

// OnObject / PlayerOnObject / EitherPlayerOnObject (801368F4 / 80136710 / 801367D8; parses 80136898 / 801366B4 /
// 8013677C, all the same): the argument names a special of the world's scene (world +0x1C0; 80012D00 with the
// warning); with terrain (DAT_8040AE4C) its terrain platform (800135B0 -> 8005A5F8), else -1. A creature is on it
// when the platform isn't -1, the creature is grounded now or was last frame (+0x284 & 0xFFFF00: +0x285 / +0x286),
// stands on that platform (+0x282) and the platform's current matrix (+0x40) has its Y (+0x34) at or below the
// creature's (+0x70). OnObject tests the record's creature, PlayerOnObject player 1 (DAT_80409004),
// EitherPlayerOnObject either player (also DAT_80409008): 1.0, else 0.0 (DAT_801AE9D8.. EC).
std::intptr_t p_on_object(AiSys*, const std::string& a) {
  LevelWorld* w = CurrentWorld();
  if (!TerrainActive() || !w || !w->scene) return -1;
  NuSpecial sp;
  if (!NuSpecialFind(w->scene.get(), &sp, a.c_str(), 1)) return -1;
  return TerrainPlatformOfId(NuSpecialPlatform(sp));
}
bool on_object(const Creature* c, const ScpCond& k) {
  if (!c || k.parsed == -1 || !(c->grounded | c->prev_grounded) || c->platform != k.parsed) return false;
  float old_m[16], new_m[16];
  if (!TerrainPlatformMatrices(int(k.parsed), old_m, new_m)) return false;
  return new_m[13] <= c->pos[1];
}
float c_on_object(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& k) {
  return on_object(creature_of(rec), k) ? 1.0f : 0.0f;
}
// LSW_ON_OBJECT_TEST=<y>: player 1 is put once <y> above the first tested platform's matrix position (not in the
// original: a test hook).
void on_object_test(AiSys* s, const ScpCond& k) {
  static const char* t = std::getenv("LSW_ON_OBJECT_TEST");
  static bool done = false;
  if (!t || done || !s || !s->p1 || k.parsed == -1) return;
  float old_m[16], new_m[16];
  if (!TerrainPlatformMatrices(int(k.parsed), old_m, new_m)) return;
  done = true;
  s->p1->pos[0] = new_m[12], s->p1->pos[1] = new_m[13] + float(std::atof(t)), s->p1->pos[2] = new_m[14];
  std::fprintf(stderr, "[onobject] player 1 put at %.1f %.1f %.1f (platform %d)\n", s->p1->pos[0], s->p1->pos[1],
               s->p1->pos[2], int(k.parsed));
}
float c_player_on_object(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& k) {
  on_object_test(s, k);
  return s && on_object(s->p1, k) ? 1.0f : 0.0f;
}
float c_either_player_on_object(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& k) {
  on_object_test(s, k);
  return s && (on_object(s->p1, k) || on_object(s->p2, k)) ? 1.0f : 0.0f;
}

// BeenAlerted (80136678, part 264): 1 (DAT_801AE9D0) while the record's creature has a player who hit something near
// it (+0xEFC, aiaware.cpp: kept for +0xF00 s), else 0 (DAT_801AE9D4; also with no record or creature).
float c_been_alerted(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  return (c && c->xefc) ? 1.0f : 0.0f;
}

// BeenHit (80136BFC, part 162): 1 (DAT_801AEA30) while the record's creature is in its after-hit time (+0x1044 > 0,
// 0.4 s from 800D407C) or was hit this frame (+0xF24 bit 31), else 0 (also with no creature).
float c_been_hit(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  return (c && (0.0f < c->x1044 || (c->f24 & 0x80000000u))) ? 1.0f : 0.0f;
}

// PlayerDeflectingPart (801362E8, part 161): 1 while player 1 (aisys +0x1380) holds a part by the Force (+0x64C,
// 800F4E8C), else 0. Dooku_C's party / free-play scripts send the AI partner to its DeflectPlayersPart state.
float c_player_deflecting_part(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond&) {
  return (s && s->p1 && s->p1->ai.x64c) ? 1.0f : 0.0f;  // DAT_801AE990 / 994
}

// UsingForceFreeze (80137AF8, part 160): the record's creature's 80103494: 2 in ForceFreeze's hold (state 0x22),
// 1 with a victim (+0x650), else 0 (and 0 with no creature, DAT_801AEB5C).
float c_using_force_freeze(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  if (!c) return 0.0f;
  return c->ai.state == 0x22 ? 2.0f : c->ai.x650 ? 1.0f : 0.0f;
}

// Timer (80083A6C): the context's +0x24.
float c_timer(AiSys*, ScriptCtx& ctx, ScriptCtx*, const ScpCond&) { return ctx.timer; }
// InMiniCut (80137DD4): DAT_8040AFA8, the camera cut, as a float.
float c_in_minicut(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) { return float(GameCameraCut()); }
// Random (80083A74): 8000C038.
float c_random(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) { return rand01(); }
// CheatProgress (80137D20): 0 (DAT_801AEB88). Test hook (not in the original): LSW_CHEAT_PROGRESS=N gives 1 the first N
// times, so the bosses' scripts take N "if CheatProgress == 1" exits (N stages on).
// OnGround (80136634): 1.0 (DAT_801AE9C8) when the record's creature's word +0x284 & 0xFFFF00 is set, i.e. +0x285 (on /
// near the ground this frame) or +0x286 (last frame's) is non-zero; else 0.0 (DAT_801AE9CC).
float c_on_ground(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const bool on = c && (c->grounded != 0 || c->prev_grounded != 0);
  if (std::getenv("LSW_TRACE_ON_GROUND") && c) {
    static signed char last[256];
    static bool init = [] { for (signed char& v : last) v = -1; return true; }();
    (void)init;
    if (c->index >= 0 && c->index < 256 && last[c->index] != int(on)) {
      last[c->index] = static_cast<signed char>(on);
      std::fprintf(stderr, "[on ground] creature %d: %d\n", c->index, int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// PlayerOnGround (80136604): the same test on player 1 (DAT_80409004, aisys +0x1380): 1.0 (DAT_801AE9C0) when its
// +0x285 or +0x286 is set, else 0.0 (DAT_801AE9C4), also with no player.
float c_player_on_ground(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond&) {
  const Creature* p = s ? s->p1 : nullptr;
  const bool on = p && (p->grounded != 0 || p->prev_grounded != 0);
  if (trace()) {
    static int last = -1;
    if (last != int(on))
      last = int(on), std::fprintf(stderr, "[script] PlayerOnGround: %d\n", int(on));
  }
  return on ? 1.0f : 0.0f;
}
// StuckTime (80136D58): the record's creature's +0x1E8 (the time pushing at a wall, 800A76AC), 0.0 (DAT_801AEA54) without
// a record or +0x50 (the original doesn't test the creature word itself).
float c_stuck_time(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const float t = c ? c->x1e8 : 0.0f;
  if (std::getenv("LSW_TRACE_STUCK_TIME") && c && t > 0.0f) {
    static float shown[256] = {};
    if (c->index >= 0 && c->index < 256 && t > shown[c->index] + 0.5f) {
      shown[c->index] = t;
      std::fprintf(stderr, "[stuck time] creature %d: %.2f\n", c->index, t);
    }
  }
  return t;
}
// CutSceneStarted (80137518 / parse 801374F4): the argument is a minicut by name (8011E9F8); 1.0 (DAT_801AEADC) when
// 803EACC4[i] is set (the minicut has started in this area), else 0.0 (DAT_801AEAE0). An unknown name (-1) makes the
// original read 803EACC3, the byte before the table; the port gives 0.
std::intptr_t p_cutscene_started(AiSys*, const std::string& a) { return MinicutFind(a.c_str()); }
float c_cutscene_started(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const bool on = c.parsed >= 0 && MinicutPlayed(int(c.parsed));
  if (std::getenv("LSW_TRACE_CUTSCENE_STARTED")) {
    static int last[0x60 + 1];
    static bool init = [] { for (int& v : last) v = -1; return true; }();
    (void)init;
    const int k = c.parsed >= 0 && c.parsed < 0x60 ? int(c.parsed) : 0x60;
    if (last[k] != int(on)) {
      last[k] = int(on);
      std::fprintf(stderr, "[cutscene started] minicut %d: %d\n", int(c.parsed), int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// CutScenePlaying (801375D0 / parse 801375AC = 8011E9F8: the argument as a minicut by name, -1 unknown or none): 1.0
// (DAT_801AEAEC) when a minicut was started (DAT_8040B25C) or is asked for (DAT_80409940) and the argument is none
// (-1) or that one; else 0.0 (DAT_801AEAF0).
float c_cutscene_playing(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int cur = MinicutCurrent(), req = MinicutRequested();
  const int want = int(c.parsed);
  const bool on = (cur != -1 || req != -1) && (want == -1 || want == cur || want == req);
  if (std::getenv("LSW_TRACE_CUTSCENE_PLAYING")) {  // (not in the original)
    static std::map<int, int> last;
    auto it = last.find(want);
    if (it == last.end() || it->second != int(on)) {
      last[want] = int(on);
      std::fprintf(stderr, "[cutscene playing] minicut %d (current %d, asked %d): %d\n", want, cur, req, int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// CutSceneFinished (80137580 / parse 80137544): the parse looks the argument up as a minicut (8011E9F8) and keeps that
// minicut's instance in the current world (8011EBF4; 0 for an unknown name or none loaded). 1.0 (DAT_801AEAE4) when
// the instance's +0x88 has 0x80000 (finished: 8003F2B0), else 0.0 (DAT_801AEAE8). (The original keeps the pointer
// without a check; the port gives 0 for one no longer on the instance list.)
std::intptr_t p_cutscene_finished(AiSys*, const std::string& a) {
  const int m = MinicutFind(a.c_str());
  return m == -1 ? 0 : reinterpret_cast<std::intptr_t>(MinicutInstance(m));
}
float c_cutscene_finished(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const auto* in = reinterpret_cast<const NuGCutInstance*>(c.parsed);
  const bool on = in && NuGCutInstanceLive(in) && NuGCutFinished(*in);
  if (std::getenv("LSW_TRACE_CUTSCENE_FINISHED")) {  // (not in the original)
    static std::map<const void*, int> last;
    auto it = last.find(in);
    if (it == last.end() || it->second != int(on)) {
      last[in] = int(on);
      std::fprintf(stderr, "[cutscene finished] %s: %d\n", in ? in->name.c_str() : "(none)", int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
float c_cheat_progress(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) {
  static int left = [] { const char* v = std::getenv("LSW_CHEAT_PROGRESS"); return v ? std::atoi(v) : 0; }();
  if (left <= 0) return 0.0f;
  --left;
  return 1.0f;
}

// 8008F7A0 (80083C6C / 80084128): an area by name -> index + 1 (0 none).
std::intptr_t p_area(AiSys* s, const std::string& a) {
  if (!s || a.empty()) return 0;
  for (std::size_t i = 0; i < s->areas.size(); ++i)
    if (ieq(a.c_str(), s->areas[i].name.c_str())) return std::intptr_t(i + 1);
  return 0;
}
const AiArea* area_arg(AiSys* s, ScriptCtx* rec, const ScpCond& c) {  // the argument's, else the record's +0xF8
  if (!s) return nullptr;
  int k = int(c.parsed) - 1;
  if (k < 0 && rec && rec->creature) k = rec->creature->x398;
  return 0 <= k && k < int(s->areas.size()) ? &s->areas[std::size_t(k)] : nullptr;
}
bool in_area(const AiArea& a, const Creature& c) {
  const int i = c.index;  // (+0x291: bit i of the 64-bit mask, +0x30 high / +0x34 low)
  return i < 32 ? (a.mask[1] >> i) & 1 : (a.mask[0] >> (i - 32)) & 1;
}
// InTriggerArea (80083CA0): the creature in the area.
float c_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  Creature* me = creature_of(rec);
  if (!me) return 0.0f;
  const AiArea* a = area_arg(s, rec, c);
  return a && in_area(*a, *me) ? 1.0f : 0.0f;
}
// GotTriggerArea (800840FC): the record has an area (+0xF8).
float c_got_area(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && 0 <= rec->creature->x398 ? 1.0f : 0.0f;
}
// GotLocator (80083B90): the record has a locator (+0xFC = creature +0x39C).
float c_got_locator(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && 0 <= rec->creature->x39c ? 1.0f : 0.0f;
}
// IAmAPartyCharacter (80135DDC): the record's creature is a player (+0x284 byte != -1): a player character in the
// party, not a spawned customer.
float c_party_char(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && std::int8_t(rec->creature->player) != -1 ? 1.0f : 0.0f;
}
// PlayerInTriggerArea (8008415C): aisys +0x1380 (DAT_80409004) in the area.
float c_player_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  if (!s || !s->p1) return 0.0f;
  const AiArea* a = area_arg(s, rec, c);
  return a && in_area(*a, *s->p1) ? 1.0f : 0.0f;
}
// Player2InTriggerArea (80084200; parse 80084128, as PlayerInTriggerArea): aisys +0x1384 (player 2) in the argument's
// area, else the record's (+0xF8): 1.0 (DAT_8019C5D8), else 0.0 (DAT_8019C5DC). The bit is 8015AA00(0, 1, its +0x291)
// against the area's +0x34 word.
float c_player2_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const AiArea* a = s && s->p2 ? area_arg(s, rec, c) : nullptr;
  const float r = a && in_area(*a, *s->p2) ? 1.0f : 0.0f;
  static const bool trace = std::getenv("LSW_TRACE_PLAYER2_IN_AREA") != nullptr;  // (not in the original)
  static float last = -1.0f;
  static const AiArea* last_a = nullptr;
  if (trace && (r != last || a != last_a)) std::fprintf(stderr, "[player2 in area] %s%s: %.0f\n", a ? a->name.c_str() : "(none)", s && s->p2 ? "" : " (no player 2)", r);
  last = r, last_a = a;
  return r;
}
// BaddyInTriggerArea (800843B0; parse 8008437C = 8008F7A0, the area by name): the area's +0x2A bit 4 (80129F6C: a
// creature with +0x208 bit 1, a baddie, inside) -> 1.0 (DAT_8019C5E8), else 0.0; the record's area (+0xF8) without
// an argument.
float c_baddy_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const AiArea* a = area_arg(s, rec, c);
  const float r = a && (a->x2a & 4) ? 1.0f : 0.0f;
  static const bool trace = std::getenv("LSW_TRACE_BADDY_IN_AREA") != nullptr;  // (not in the original)
  static float last = -1.0f;
  if (trace && r != last) std::fprintf(stderr, "[baddy in area] %s: %.0f\n", a ? a->name.c_str() : "(none)", r);
  last = r;
  return r;
}
// OpponentOnSamePath (800845B0; no parse): 1.0 (DAT_8019C610) when the record has a path (+0x10C = creature +0x3AC)
// and an opponent (+0x64 = creature +0x304) on the same one, else 0.0 (DAT_8019C614). (The record's path is a
// pointer; here an index, -1 none.)
float c_opponent_on_same_path(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* me = creature_of(rec);
  const Creature* o = me ? me->x304 : nullptr;
  const float r = o && 0 <= me->x3ac && me->x3ac == o->x3ac ? 1.0f : 0.0f;
  static const bool trace = std::getenv("LSW_TRACE_SAME_PATH") != nullptr;  // (not in the original)
  static float last = -1.0f;
  static const Creature* last_o = nullptr;
  if (trace && (r != last || o != last_o))
    std::fprintf(stderr, "[same path] creature %d (type 0x%X), path %d; opponent %d, path %d: %.0f\n",
                 me ? me->index : -1, me ? me->type : -1, me ? me->x3ac : -1, o ? o->index : -1, o ? o->x3ac : -1, r);
  last = r, last_o = o;
  return r;
}
// GoodyInTriggerArea (80084430; parse 800843FC = 8008F7A0): the area's +0x2A bit 2 (80129F6C: a creature with
// neither +0x208 bit 1 nor 4 inside) -> 1.0 (DAT_8019C5F0), else 0.0; the record's area (+0xF8) without an argument.
float c_goody_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const AiArea* a = area_arg(s, rec, c);
  return a && (a->x2a & 2) ? 1.0f : 0.0f;
}
// OpponentInTriggerArea (800844B0; parse 8008447C = 8008F7A0): with a creature (record +0x50) and an opponent (+0x64 =
// creature +0x304), the opponent in the area (its +0x291 bit, 8015AA00, against the area's +0x34 word) -> 1.0
// (DAT_8019C5F8), else 0.0 (DAT_8019C5FC); the record's area (+0xF8) without an argument.
std::string hex_type(int t) {  // (trace only)
  char b[16];
  std::snprintf(b, sizeof b, "0x%X", t);
  return b;
}
float c_opponent_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const Creature* me = creature_of(rec);
  const Creature* o = me ? me->x304 : nullptr;
  const AiArea* a = o ? area_arg(s, rec, c) : nullptr;
  const float r = a && in_area(*a, *o) ? 1.0f : 0.0f;
  static const bool trace = std::getenv("LSW_TRACE_OPPONENT_IN_AREA") != nullptr;  // (not in the original)
  static float last = -1.0f;
  static const Creature* last_o = nullptr;
  if (trace && (r != last || o != last_o))
    std::fprintf(stderr, "[opponent in area] type 0x%X: opponent %s%s, area %s: %.0f\n", me ? me->type : -1,
                 o ? "type " : "(none)", o ? hex_type(o->type).c_str() : "", a ? a->name.c_str() : "(none)", r);
  last = r, last_o = o;
  return r;
}
// EitherPlayerInTriggerArea (800842A4): +0x1380 or +0x1384.
float c_either_in_area(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  if (!s) return 0.0f;
  const AiArea* a = area_arg(s, rec, c);
  if (!a) return 0.0f;
  return (s->p1 && in_area(*a, *s->p1)) || (s->p2 && in_area(*a, *s->p2)) ? 1.0f : 0.0f;
}
// NearestPlayerToLocator (80084A74; parse 800849D4: an argument -> the locator by name, 8008F720): the distance from
// the nearer of aisys +0x1380 / +0x1384 (their +0x6C) to the argument's locator, else the record's (+0xFC = creature
// +0x39C); FLT_MAX (DAT_8019C658) with neither (or no players).
int locator_by_name(AiSys* s, const char* name);
std::intptr_t p_locator(AiSys* s, const std::string& a) {
  if (!s || a.empty()) return 0;
  return std::intptr_t(locator_by_name(s, a.c_str()) + 1);
}
float c_nearest_player_to_locator(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  float d2 = 3.4028234663852886e38f;
  if (!s || !rec) return d2;
  int k = int(c.parsed) - 1;
  if (k < 0 && rec->creature) k = rec->creature->x39c;
  if (0 <= k && k < int(s->locators.size())) {
    const float* l = s->locators[std::size_t(k)].pos;
    for (const Creature* p : {s->p1, s->p2}) {
      if (!p) continue;
      const float dx = p->pos[0] - l[0], dy = p->pos[1] - l[1], dz = p->pos[2] - l[2];
      const float e = dx * dx + dy * dy + dz * dz;  // 8000CD08
      if (p == s->p1 || e < d2) d2 = e;
    }
  }
  return d2 != 3.4028234663852886e38f ? std::sqrt(d2) : d2;  // 8000ECA4
}
// LocatorRange (80083AC8) / LocatorRangeXZ (80083B2C); parse 80083A94 = 8008F720, the locator by name: the distance
// (8000CCA4 / 8000CD68 in x and z) from the record's floor centre (+0x100 = creature +0x3A0) to the argument's
// locator (+0x10), else the record's own (+0xFC = creature +0x39C); FLT_MAX (DAT_8019C578 / 57C) with no creature
// (record +0x50) or locator.
float locator_range(ScriptCtx* rec, AiSys* s, const ScpCond& c, bool xz) {
  const float none = 3.4028234663852886e38f;
  if (!rec || !rec->creature || !s) return none;
  const Creature& cr = *rec->creature;
  int k = int(c.parsed) - 1;
  if (k < 0) k = cr.x39c;
  if (k < 0 || int(s->locators.size()) <= k) return none;
  const float* l = s->locators[std::size_t(k)].pos;
  const float dx = cr.x3a0[0] - l[0], dy = xz ? 0.0f : cr.x3a0[1] - l[1], dz = cr.x3a0[2] - l[2];
  const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
  static const bool trace = std::getenv("LSW_TRACE_LOCATOR_RANGE") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && (n++ % 50) == 0)  // (every 50th)
    std::fprintf(stderr, "[locator range%s] type 0x%X to locator %d (%s): %.2f\n", xz ? " xz" : "", cr.type, k,
                 c.arg.c_str(), d);
  return d;
}
float c_locator_range(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) { return locator_range(rec, s, c, false); }
float c_locator_range_xz(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) { return locator_range(rec, s, c, true); }
// The origin conditions (no parse): distances (8000CCA4) to the record's spawn record's position (+0xA6 = creature
// +0x346, 0xFF none: aisys +0x14 + n x 0xA8, +0x30).
// OriginRange (8008474C): from the record's floor centre (+0x100 = creature +0x3A0); 0.0 (DAT_8019C63C) with no
// creature (+0x50), spawn record or AI system.
// OpponentToOrigin (800847B8): from the opponent (+0x64 = creature +0x304, its +0x6C); FLT_MAX (DAT_8019C640) without.
// PlayerToOrigin (80084824): from aisys +0x1380 (player 1, +0x6C); FLT_MAX (DAT_8019C644) without.
const float* origin_of(AiSys* s, const Creature* c) {
  if (!s || !c || c->x346 == 0xFF || s->spawns.size() <= c->x346) return nullptr;
  return s->spawns[c->x346].pos;
}
float dist_to(const float* a, const float* b) {
  const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);  // 8000CCA4
}
void trace_origin(const char* what, const Creature* c, float d) {  // (not in the original)
  static const bool trace = std::getenv("LSW_TRACE_ORIGIN_RANGE") != nullptr;
  static int n = 0;
  if (trace && (n++ % 20) == 0)
    std::fprintf(stderr, "[%s] creature %d (type 0x%X), spawn %d: %.2f\n", what, c ? c->index : -1,
                 c ? c->type : -1, c ? int(c->x346) : -1, d);
}
float c_origin_range(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const float* o = origin_of(s, c);
  const float d = o ? dist_to(c->x3a0, o) : 0.0f;  // DAT_8019C63C
  trace_origin("origin range", c, d);
  return d;
}
float c_opponent_to_origin(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const float* o = c && c->x304 ? origin_of(s, c) : nullptr;
  const float d = o ? dist_to(c->x304->pos, o) : 3.4028234663852886e38f;  // DAT_8019C640
  trace_origin("opponent to origin", c, d);
  return d;
}
float c_player_to_origin(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const float* o = s && s->p1 ? origin_of(s, c) : nullptr;
  const float d = o ? dist_to(s->p1->pos, o) : 3.4028234663852886e38f;  // DAT_8019C644
  trace_origin("player to origin", c, d);
  return d;
}
// OpponentToLocator (800848C4) / OpponentToLocatorXZ (80084928) / OpponentToLocatorY (8008498C); parse 80084890 =
// 8008F720, the locator by name: from the opponent (+0x64 = creature +0x304, its +0x6C) to the argument's locator
// (+0x10), else the record's own (+0xFC = creature +0x39C): 3-D distance (8000CCA4), x / z distance (8000CD68), or
// the opponent's y less the locator's (signed). FLT_MAX (DAT_8019C648 / 64C / 650) with no opponent or locator.
float opponent_to_locator(AiSys* s, ScriptCtx* rec, const ScpCond& c, int how) {
  const float none = 3.4028234663852886e38f;
  const Creature* me = creature_of(rec);
  const Creature* o = me ? me->x304 : nullptr;
  if (!o || !s) return none;
  int k = int(c.parsed) - 1;
  if (k < 0) k = me->x39c;
  if (k < 0 || int(s->locators.size()) <= k) return none;
  const float* l = s->locators[std::size_t(k)].pos;
  const float dx = o->pos[0] - l[0], dy = o->pos[1] - l[1], dz = o->pos[2] - l[2];
  const float d = how == 2 ? dy : std::sqrt(dx * dx + (how == 1 ? 0.0f : dy * dy) + dz * dz);
  static const bool trace = std::getenv("LSW_TRACE_OPPONENT_TO_LOCATOR") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && (n++ % 20) == 0)
    std::fprintf(stderr, "[opponent to locator%s] creature %d (type 0x%X), opponent %d, locator %d (%s): %.2f\n",
                 how == 1 ? " xz" : how == 2 ? " y" : "", me->index, me->type, o->index, k, c.arg.c_str(), d);
  return d;
}
float c_opponent_to_locator(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  return opponent_to_locator(s, rec, c, 0);
}
float c_opponent_to_locator_xz(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  return opponent_to_locator(s, rec, c, 1);
}
float c_opponent_to_locator_y(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  return opponent_to_locator(s, rec, c, 2);
}
// CurrentLocatorIs (80083C38; parse 80083C04 = 8008F720, the locator by name): 1.0 (DAT_8019C594) when the record's
// locator (+0xFC = creature +0x39C) is the argument's, else 0.0 (DAT_8019C598); no argument or record: 0.
float c_current_locator_is(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const int k = int(c.parsed) - 1;
  const bool r = 0 <= k && rec && rec->creature && rec->creature->x39c == k;
  static const bool trace = std::getenv("LSW_TRACE_CURRENT_LOCATOR") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && n++ < 30)
    std::fprintf(stderr, "[current locator] %s (%d) vs %d: %d\n", c.arg.c_str(), k, rec && rec->creature ? rec->creature->x39c : -2, int(r));
  return r ? 1.0f : 0.0f;
}
// PlayerToLocator (80084A08; parse 800849D4, as NearestPlayerToLocator): the distance from aisys +0x1380 (DAT_80409004,
// its +0x6C) to the argument's locator, else the record's (+0xFC); FLT_MAX (DAT_8019C654) with no player, record or
// locator.
float c_player_to_locator(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const float none = 3.4028234663852886e38f;
  if (!rec || !s || !s->p1) return none;
  int k = int(c.parsed) - 1;
  if (k < 0 && rec->creature) k = rec->creature->x39c;
  if (k < 0 || int(s->locators.size()) <= k) return none;
  const float* l = s->locators[std::size_t(k)].pos;
  const float dx = s->p1->pos[0] - l[0], dy = s->p1->pos[1] - l[1], dz = s->p1->pos[2] - l[2];
  const float d = std::sqrt(dx * dx + dy * dy + dz * dz);  // 8000CCA4
  static const bool trace = std::getenv("LSW_TRACE_PLAYER_TO_LOCATOR") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && n++ < 20) std::fprintf(stderr, "[player to locator] locator %d (%s): %.2f\n", k, c.arg.c_str(), d);
  return d;
}
// Message (801373BC; parse 80137370 makes the message): its value.
std::intptr_t p_message(AiSys* s, const std::string& a) {
  if (!s || a.empty()) return 0;
  return reinterpret_cast<std::intptr_t>(message_get(a.c_str()));
}
float c_message(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const Message* m = reinterpret_cast<const Message*>(c.parsed);
  return m ? m->value : 0.0f;
}
// DoorLocked / DoorOpened (801357CC / 8013581C; parse 801357A8 / 801357F8 = 80108E6C, the obstacle by name): its
// +0x18 has 8 (locked) / 0x1000 (open): 1.0, else 0.0 (DAT_801AE8CC.. D8); no obstacle: 0.
float obstacle_flag(const ScpCond& c, std::uint32_t bit) {
  const int i = int(c.parsed) - 1;
  const std::vector<Obstacle>& list = Obstacles();
  return 0 <= i && std::size_t(i) < list.size() && (list[std::size_t(i)].flags & bit) ? 1.0f : 0.0f;
}
// PlayerOnDoorTrigger (80136DA8) / EitherPlayerOnDoorTrigger (80136E04); parse 80136D84 = 80109128(world, name),
// the door-trigger record by its door's name (kept as index + 1): 1.0 when one of its triggers was opened this
// frame (obstacle +0xA0, 801070BC) by DAT_80409004 (aisys +0x1380), or (either) by DAT_80409008 when there is one;
// else 0.0 (DAT_801AEA58 / 5C, 60 / 64). No record: 0.
std::intptr_t p_door_trigger(AiSys*, const std::string& a) { return DoorTriggerFind(a.c_str()) + 1; }
float c_player_on_door_trigger(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  return c.parsed && DoorTriggerOpenedBy(int(c.parsed) - 1, s ? s->p1 : nullptr, nullptr) ? 1.0f : 0.0f;
}
float c_either_player_on_door_trigger(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  return c.parsed && DoorTriggerOpenedBy(int(c.parsed) - 1, s ? s->p1 : nullptr, s ? s->p2 : nullptr) ? 1.0f : 0.0f;
}
float c_door_locked(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) { return obstacle_flag(c, 8u); }
float c_door_opened(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) { return obstacle_flag(c, 0x1000u); }
// DoorOpenedByPlayer (80135848; parse 801357F8 = 80108E6C, the obstacle by name): +0x18 has 0x1000 (open) and +0xA0
// (who opened it this frame, 801070BC) is DAT_80409004 (player 1): 1.0, else 0.0 (DAT_801AE8DC / E0). No obstacle: 0.
float c_door_opened_by_player(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int i = int(c.parsed) - 1;
  const std::vector<Obstacle>& list = Obstacles();
  float v = 0.0f;
  if (0 <= i && std::size_t(i) < list.size()) {
    const Obstacle& o = list[std::size_t(i)];
    if ((o.flags & 0x1000u) && o.opener == (s ? s->p1 : nullptr)) v = 1.0f;
  }
  static const bool trace = std::getenv("LSW_TRACE_DOOR_OPENED_BY_PLAYER") != nullptr;
  if (trace) {
    static float last = -1.0f;
    if (v != last) std::printf("[door_opened_by_player] '%s' -> %.1f\n", c.arg.c_str(), v);
    last = v;
  }
  return v;
}
// DoorOpen (801358A8; parse 80135884 = 80108E6C): +0x18 has 0x80 (opening, 80106A30): 1.0, else 0.0 (DAT_801AE8E4 /
// E8); no obstacle: 0.
float c_door_open(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) { return obstacle_flag(c, 0x80u); }
// GadgetActive (80135A08; parse 801359E4 = 80108E6C, the obstacle by name): a gadget (+0x22 2) started (+0x23, set by
// GadgetStart 80107A6C): 1.0, else 0.0 (DAT_801AE908 / 0C); no obstacle: 0.
float c_gadget_active(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int i = int(c.parsed) - 1;
  const std::vector<Obstacle>& list = Obstacles();
  if (i < 0 || std::size_t(i) >= list.size()) return 0.0f;
  // LSW_GADGET_TEST=<n> (not in the original: a test hook): after n evaluations the tested gadget is started once
  // (GadgetStart 80107A6C(o, 0)).
  static const char* t = std::getenv("LSW_GADGET_TEST");
  static int n = 0;
  if (t && n++ == std::atoi(t) && list[std::size_t(i)].type == 2)
    if (const LevelWorld* w = CurrentWorld()) {
      std::fprintf(stderr, "[gadget] test: starting obstacle %d\n", i);
      GadgetStart(*w, Obstacles()[std::size_t(i)], 0);
    }
  const Obstacle& o = list[std::size_t(i)];
  return (o.type == 2 && o.b23) ? 1.0f : 0.0f;
}
// ObstacleFinished (801358F8; parse 801358D4 = 80108E6C): a gadget (+0x22 2) with +0x23 set, or another obstacle
// with +0x1F (its progress count) set or +0x18 0x1000: 1.0, else 0.0 (DAT_801AE8EC / F0); no obstacle: 0.
float c_obstacle_finished(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int i = int(c.parsed) - 1;
  const std::vector<Obstacle>& list = Obstacles();
  if (i < 0 || std::size_t(i) >= list.size()) return 0.0f;
  const Obstacle& o = list[std::size_t(i)];
  if (o.type == 2) return o.b23 ? 1.0f : 0.0f;
  return (o.b1F || (o.flags & 0x1000u)) ? 1.0f : 0.0f;
}
// ForceComplete (801363C0; parse 80136398 = 8012724C(world, name, 0), the force record): its +0x20 bit 1 (done):
// 1.0, else 0.0 (DAT_801AE9A0 / A4); no record: 0. (Kept as index + 1.)
std::intptr_t p_force(AiSys*, const std::string& a) { return ForceFind(a.c_str()) + 1; }
float c_force_complete(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int i = int(c.parsed) - 1;
  const std::vector<ForceObj>& v = ForceObjects();
  return 0 <= i && std::size_t(i) < v.size() && (v[std::size_t(i)].flags & 1) ? 1.0f : 0.0f;
}
// ForceBeingUsed (8013636C; parse 80136344 = 8012724C(world, name, 0), the force record, as p_force): its +0x20 flag
// 0x1000 (being used): 1.0, else 0.0 (DAT_801AE998 / 9C); no record: 0.
void using_force_test(AiSys* s, const ScpCond& c);
float c_force_being_used(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  using_force_test(s, c);  // (test hook, not in the original: LSW_USING_FORCE_TEST)
  const int i = int(c.parsed) - 1;
  const std::vector<ForceObj>& v = ForceObjects();
  const bool on = 0 <= i && std::size_t(i) < v.size() && (v[std::size_t(i)].flags & 0x1000u);
  if (std::getenv("LSW_TRACE_FORCE_BEING_USED")) {
    static std::map<int, bool> last;
    auto it = last.find(i);
    if (it == last.end() || it->second != on) {
      std::printf("[force being used] record %d (%s): %d\n", i, c.arg.c_str(), on ? 1 : 0);
      last[i] = on;
    }
  }
  return on ? 1.0f : 0.0f;
}
// PlayerUsingForce / EitherPlayerUsingForce (80136240 / 8012D420; parses 80136218 / 8013631C = 8012724C(world, name,
// 0), the force record, kept as index + 1; none: 0): player 1's (or either player's) Force target (AI +0x620) has
// +0x20 flag 0x1000 (being used) and, with a record named, is that record or one of its group's members (+0x6C).
// No record named: any use. 1.0, else 0.0 (DAT_801AE988 / 8C, DAT_801AD03C / 40).
bool player_using_force(const Creature* p, const ScpCond& c) {
  if (!p) return false;
  const int t = p->ai.force_target;
  const std::vector<ForceObj>& v = ForceObjects();
  if (t < 0 || std::size_t(t) >= v.size() || !(v[std::size_t(t)].flags & 0x1000u)) return false;
  const int r = int(c.parsed) - 1;
  return r < 0 || ForceRecordIn(r, t);
}
// UsingForce (80135AB8; parse 80135A90, the same): the record's creature (DAT_801AE918 / 1C).
float c_using_force(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  return player_using_force(creature_of(rec), c) ? 1.0f : 0.0f;
}
// LSW_USING_FORCE_TEST=<dx> (not in the original: a test hook): player 1 is put once <dx> along x from the first
// named record's position (+0x78), for a Force press (LSW_PAD_TEST X) to reach it.
void using_force_test(AiSys* s, const ScpCond& c) {
  static const char* t = std::getenv("LSW_USING_FORCE_TEST");
  static bool done = false;
  const int r = int(c.parsed) - 1;
  const std::vector<ForceObj>& v = ForceObjects();
  if (!t || done || !s || !s->p1 || r < 0 || std::size_t(r) >= v.size()) return;
  done = true;
  const ForceObj& o = v[std::size_t(r)];
  s->p1->pos[0] = o.cur[0] + float(std::atof(t)), s->p1->pos[1] = o.cur[1], s->p1->pos[2] = o.cur[2];
  std::fprintf(stderr, "[usingforce] player 1 put at %.1f %.1f %.1f (record %d)\n", s->p1->pos[0], s->p1->pos[1],
               s->p1->pos[2], r);
}
float c_player_using_force(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  using_force_test(s, c);
  return s && player_using_force(s->p1, c) ? 1.0f : 0.0f;
}
float c_either_player_using_force(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  using_force_test(s, c);
  return s && (player_using_force(s->p1, c) || player_using_force(s->p2, c)) ? 1.0f : 0.0f;
}
// EitherPlayerIs (80136084; parse 80136044 = 8012D23C(aisys, name, 0) with both set): the creature is DAT_80409004 or
// DAT_80409008 (aisys +0x1380 / +0x1384): 1.0, else 0.0 (DAT_801AE968 / 6C). As in the original, a name not found (0)
// equals an absent second player (0): 1.0.
Creature* creature_by_name(AiSys* s, const char* name, bool ai_only);
std::intptr_t p_creature(AiSys* s, const std::string& a) {
  return (!a.empty() && s) ? reinterpret_cast<std::intptr_t>(creature_by_name(s, a.c_str(), false)) : 0;
}
// IAmA (80135E8C / parse 80135E18): the argument is a character file name (the table 801D2DD0's +0x0C, 0x85 types, case
// ignored), kept as its type (-1 unknown, or no aisys / argument). The value: 1.0 (DAT_801AE950) when the record's
// creature's type (+0x1074) is that one, else 0.0 (DAT_801AE954).
std::intptr_t p_character_type(AiSys* s, const std::string& a) {
  if (!s || a.empty()) return -1;
  for (int t = 0; t < 0x85; ++t)
    if (const char* f = Char(t).file; f && ieq(f, a.c_str())) return t;
  return -1;
}
float c_i_am_a(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& k) {
  const Creature* c = creature_of(rec);
  const bool on = c && c->type == int(k.parsed);
  if (std::getenv("LSW_TRACE_I_AM_A") && c) {
    static std::vector<std::pair<const Creature*, std::intptr_t>> seen;
    if (std::find(seen.begin(), seen.end(), std::make_pair(c, k.parsed)) == seen.end()) {
      seen.push_back({c, k.parsed});
      std::fprintf(stderr, "[i am a] creature %d (type 0x%X) vs \"%s\" (0x%X): %d\n", c->index, c->type, k.arg.c_str(),
                   unsigned(k.parsed), int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// CanFightLikeAJedi (80135ED0): 1.0 (DAT_801AE958) when the record's creature passes 8012CCCC: a Jedi (category 0,
// 800CC284) or type 0x4A / 0x71 (Grievous; the SetDefensive test in aiaware.cpp is the same); else 0.0 (DAT_801AE95C).
// (The original passes *(rec + 0x50) to 8012CCCC: the creature, whose +0 points to itself.)
float c_can_fight_like_a_jedi(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const bool on = c && (CreatureCategory(*c, 0) || c->type == 0x4A || c->type == 0x71);
  if (std::getenv("LSW_TRACE_FIGHT_LIKE_JEDI") && c) {
    static std::vector<const Creature*> seen;
    if (std::find(seen.begin(), seen.end(), c) == seen.end()) {
      seen.push_back(c);
      std::fprintf(stderr, "[fight like a jedi] creature %d (type 0x%X): %d\n", c->index, c->type, int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// IsAlive (8013642C / parse 801363EC = 8012D23C(aisys, name, 0), as p_creature): 1.0 (DAT_801AE9A8) when the named
// creature is placed (+0x20C 0x80000) and not dead (+0x28F 0); a creature in a spawn group (+0x390) counts when any
// member (group +0x0C, count +0x07) is live and placed (+0x20C 0x80080000) and not dead. Else 0.0 (DAT_801AE9AC).
// AIOverrideControl (80136514 / parse 801364D4 = p_creature): 1.0 (DAT_801AE9B0) when the named creature, or with no
// name the record's, has +0x20C 0x800000 (SetAIOverrideControl, part 350), else 0.0 (DAT_801AE9B4).
float c_ai_override(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const Creature* t = reinterpret_cast<const Creature*>(c.parsed);
  if (!t) t = creature_of(rec);
  const bool on = t && (t->f20c & 0x800000u);
  if (std::getenv("LSW_TRACE_AI_OVERRIDE") && t) {  // (not in the original)
    static std::map<const void*, int> last;
    auto it = last.find(t);
    if (it == last.end() || it->second != int(on)) {
      last[t] = int(on);
      std::fprintf(stderr, "[ai override control?] creature %d: %d\n", t->index, int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
// HitPoints (80136CEC / parse 80136CAC = p_creature: a creature by name, 8012D23C): the named creature's hit points
// (+0x1085, signed byte), or with no name the record's creature's; 0.0 (DAT_801AEA50) with neither.
float c_hit_points(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& c) {
  const Creature* t = reinterpret_cast<const Creature*>(c.parsed);
  if (!t) t = creature_of(rec);
  const float v = t ? float(t->x1085) : 0.0f;
  if (std::getenv("LSW_TRACE_HIT_POINTS") && t) {  // (not in the original)
    static std::map<const void*, int> last;
    auto it = last.find(t);
    if (it == last.end() || it->second != int(t->x1085)) {
      last[t] = int(t->x1085);
      std::fprintf(stderr, "[hit points] creature %d: %d\n", t->index, int(t->x1085));
    }
  }
  return v;
}
float c_is_alive(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const Creature* t = reinterpret_cast<const Creature*>(c.parsed);
  bool on = false;
  if (t) {
    if (const AiGroup* g = t->group) {
      for (int i = 0; i < g->count && i < 16 && !on; ++i) {
        const Creature* m = g->members[i];
        on = m && (m->f20c & 0x80080000u) == 0x80080000u && m->dead == 0;
      }
    } else {
      on = (t->f20c & 0x80000u) && t->dead == 0;
    }
  }
  if (std::getenv("LSW_TRACE_IS_ALIVE") && t) {
    static std::vector<std::pair<const Creature*, int>> seen;
    auto it = std::find_if(seen.begin(), seen.end(), [&](const auto& e) { return e.first == t; });
    if (it == seen.end() || it->second != int(on)) {
      if (it == seen.end()) seen.push_back({t, int(on)});
      else it->second = int(on);
      std::fprintf(stderr, "[is alive] creature %d%s: %d\n", t->index, t->group ? " (group)" : "", int(on));
    }
  }
  return on ? 1.0f : 0.0f;
}
float c_either_player_is(AiSys* s, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const Creature* t = reinterpret_cast<const Creature*>(c.parsed);
  const Creature* p1 = s ? s->p1 : nullptr;
  const Creature* p2 = s ? s->p2 : nullptr;
  return (t == p1 || t == p2) ? 1.0f : 0.0f;
}
// CurrentHintId (80137984): the hint panel's text id (800D99AC), -1 for none.
float c_current_hint(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) { return float(HintCurrent()); }
// HintAvailable / HintComplete (801379F8 / 80137A3C; parse 801379C8 = atoi of the argument, none 0): the hint could
// show now (800D8664) / was seen (800D98F0): 1, else 0 (DAT_801AEB38.. 44); id 0 is never tested.
std::intptr_t p_hint_id(AiSys*, const std::string& a) { return a.empty() ? 0 : atoi_(a.c_str()); }
float c_hint_available(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  return c.parsed != 0 && HintCanShow(int(c.parsed)) ? 1.0f : 0.0f;
}
float c_hint_complete(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  return c.parsed != 0 && HintSeen(int(c.parsed)) ? 1.0f : 0.0f;
}
// MaulShouldRunAway (8012D7E0; part 459), on the record's creature (Maul_B): its centre's (+0x90) bearing from the point (5.5, 3.65)
// (DAT_801AD064 / 801AD06C; 8000ABDC of x / z) against each player's (801D5338 [0 / 1]; live: +0x20C bit 31) within 5
// of that point (squared distance below 25, DAT_801AD070): the wrapped signed difference player - creature (8000B024)
// at most 0xE37 (about 20 degrees; any negative difference passes too) -> 1.0 (DAT_801AD074), else 0.0 (DAT_801AD078).
float c_maul_run_away(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  if (!c) return 0.0f;
  constexpr float kX = 5.5f, kZ = 3.65f;
  const std::uint32_t self = NuAtan2D(c->mid[0] - kX, c->mid[2] - kZ);
  for (int i = 0; i < 2; ++i) {
    const Creature* p = g_players[i];
    if (!p || !(p->f20c & 0x80000000u)) continue;
    const float dx = p->mid[0] - kX, dz = p->mid[2] - kZ;
    if (!(dx * dx + dz * dz < 25.0f)) continue;
    std::uint32_t d = (NuAtan2D(dx, dz) - self) & 0xFFFFu;  // 8000B024
    const int diff = d < 0x8000u ? int(d) : int(d) - 0x10000;
    if (diff <= 0xE37) {
      if (trace()) std::fprintf(stderr, "[script] MaulShouldRunAway: player %d at %.2f, angle difference %d\n", i, std::sqrt(dx * dx + dz * dz), diff);
      return 1.0f;
    }
  }
  return 0.0f;
}
// Freeplay (80137A80): DAT_804091F8 (free play).
float c_freeplay(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) { return GameFreePlay() ? 1.0f : 0.0f; }
// LocatedCollectable (8012D56C): with no creature 0.0. A stud already chosen (+0x660; +0x664 set: dropped):
// - given up (+0x3B bit 1): dropped, then the scan below;
// - with the path ref's link found (+0x678 0x8000): 1.0;
// - else 8008B4D8(aisys, the stud, ref +0x66C, 0, 1) (one node a call): found -> the stud's +0x3B |= 2, +0x3D = the
//   link's first node (byte +0 of the link at +0x670), 1.0; back at the start node (+0x668 == the flags' half +0x678):
//   +0x3B |= 1, +0x660 = 0 (dropped, then the scan); else 0.0.
// The scan: over the type-0 list (world +0x71C / +0x734, from the last), those active (+0x39) and not given up whose
// |dx|, |dz|, |dy| (8000ED40) and squared distance from the centre (+0x90) are all below the best SQUARED distance so
// far (from FLT_MAX, DAT_801AD044; the original compares the plain differences with it too): +0x660 = it, +0x664 = 0;
// one with its link already found: +0x670 = 0, the flags' half = its +0x3D; else the ref = the creature's (+0x3AC..)
// when on a link (0x8000) of the current path, flag 0x8000 cleared, or zeroed (80155D54). +0x668 = byte +0x679.
// The scan ends with 0.0 (DAT_801AD04C) whatever it found.
float c_located_collectable(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  Creature* c = creature_of(rec);
  if (!c) return 0.0f;
  int n = 0;
  Pickup* list = PickupTypeList(0, &n);
  if (0 <= c->x660) {
    if (c->x664 != 0 || !list || n <= c->x660) {
      c->x660 = -1;
    } else {
      Pickup& p = list[c->x660];
      if (!(p.x3b & 1)) {
        if (c->x678 & 0x8000u) return 1.0f;  // DAT_801AD048
        AiPathRef ref;
        ref.path = c->x66c, ref.link = c->x670, ref.x28 = c->x674, ref.x30 = c->x67c, ref.x34 = c->x680;
        if (s) AILocatorTrack(*s, p.pos, ref, c->x678, 1);  // 8008B4D8(.., 0, 1)
        c->x66c = ref.path, c->x670 = ref.link, c->x674 = ref.x28, c->x67c = ref.x30, c->x680 = ref.x34;
        if (c->x678 & 0x8000u) {
          p.x3b |= 2;
          std::uint8_t a = 0;
          if (s && 0 <= c->x66c && std::size_t(c->x66c) < s->paths.size()) {
            const AiPath& path = s->paths[std::size_t(c->x66c)];
            if (0 <= c->x670 && std::size_t(c->x670) < path.links.size()) a = path.links[std::size_t(c->x670)].a;
          }
          p.x3d = a;
          if (trace()) std::fprintf(stderr, "[script] %d LocatedCollectable: stud %d on link %d (node %d)\n", c->index,
                                    c->x660, c->x670, int(a));
          return 1.0f;
        }
        if (unsigned(c->x668) != (c->x678 >> 16)) return 0.0f;
        p.x3b |= 1;
        if (trace()) std::fprintf(stderr, "[script] %d LocatedCollectable: stud %d given up\n", c->index, c->x660);
        c->x660 = -1;
      }
    }
  }
  if (!list) return 0.0f;
  float best = 3.4028235e38f;  // DAT_801AD044
  for (int i = n - 1; 0 <= i; --i) {
    Pickup& p = list[i];
    if (!p.active || (p.x3b & 1)) continue;
    const float dx = c->mid[0] - p.pos[0];
    if (!(std::fabs(dx) < best)) continue;
    const float dz = c->mid[2] - p.pos[2];
    if (!(std::fabs(dz) < best)) continue;
    const float dy = c->mid[1] - p.pos[1];
    if (!(std::fabs(dy) < best)) continue;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!(d2 < best)) continue;
    c->x660 = i;
    best = d2;
    c->x664 = 0;
    if (p.x3b & 2) {
      c->x670 = -1;  // (0)
      c->x678 = (c->x678 & 0xFFFFu) | (std::uint32_t(p.x3d) << 16);
    } else if ((c->x3b8 & 0x8000u) && s && c->x3ac == s->cur_path) {
      c->x66c = c->x3ac, c->x670 = c->x3b0, c->x674 = std::uint32_t(c->x3b4) << 24;
      c->x678 = c->x3b8 & 0xFFFF7FFFu, c->x67c = c->x3bc, c->x680 = c->x3c0;
    } else {
      c->x66c = -1, c->x670 = -1, c->x674 = 0, c->x678 = 0, c->x67c = 0.0f, c->x680 = 0.0f;  // 80155D54
    }
    c->x668 = std::uint8_t(c->x678 >> 16);
  }
  if (trace() && 0 <= c->x660)
    std::fprintf(stderr, "[script] %d LocatedCollectable: nearest stud %d at %.2f\n", c->index, c->x660, std::sqrt(best));
  return 0.0f;  // DAT_801AD04C
}

// CollectedCount (801369E0): the creature's studs (AI record +0x140) as an unsigned number (0x4330 trick,
// DAT_801AE9F8); no creature: 0.0 (DAT_801AEA00).
float c_collected_count(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  if (!c) return 0.0f;
  return float(double(std::uint32_t(c->ai.x140)));
}
// OpponentIsAThreat (80084578): an opponent, taken as a target (+0x1A0 0x100000; not one AI +0x650 forced).
float c_opponent_threat(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  return c && c->x304 && (c->x440 & 0x100000u) ? 1.0f : 0.0f;  // DAT_8019C608 / DAT_8019C60C
}
// GotOpponent (8008454C): record +0x64 set (aiaware.cpp).
float c_got_opponent(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && rec->creature->x304 ? 1.0f : 0.0f;  // DAT_8019C600 / DAT_8019C604
}
// OpponentRange (80084600): the opponent's distance (record +0x68 = creature +0x308) while there is one (+0x64),
// else 3.4028235e38 (DAT_8019C618). NearestOpponentRange (80084628): the same for the nearest of the other side
// known last round (+0x54 / +0x58 = creature +0x2F4 / +0x2F8; DAT_8019C61C).
float c_opponent_range(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && rec->creature->x304 ? rec->creature->x308 : 3.4028235e38f;
}
float c_nearest_opponent_range(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  return rec && rec->creature && rec->creature->x2f4 ? rec->creature->x2f8 : 3.4028235e38f;
}
// ObstacleChainPhase (8013596C; parse 80135948 = 80108E6C: the obstacle by name, kept here as index + 1): its
// chain's step (world +0x250[+0x71], 80108DA8) + 1.0 (DAT_801AE900); no obstacle or no chain: -1.0 (DAT_801AE904).
std::intptr_t p_obstacle(AiSys*, const std::string& a) { return ObstacleIndex(a.c_str()) + 1; }
float c_chain_phase(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const int i = int(c.parsed) - 1;
  const std::vector<Obstacle>& list = Obstacles();
  if (i < 0 || std::size_t(i) >= list.size() || std::int8_t(list[std::size_t(i)].chain[0]) == -1) return -1.0f;
  return float(ObstacleChainState().step[list[std::size_t(i)].chain[0] & 0x3F]) + 1.0f;
}

// Idle (8007F8A8): "mintime=" / "maxtime=" / a time (the first argument); none: 0.01 s. Done when it runs out.
int a_idle(float dt, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) {
    if (0.0f < ctx.x40) {
      ctx.x40 -= dt;
      if (ctx.x40 <= 0.0f) {
        ctx.x40 = 0.0f;
        return 1;
      }
    }
    return 0;
  }
  float lo = 0.0f, hi = 0.0f;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "mintime")) lo = arg_value(&ctx, p + 8);
    else if (const char* q = istrstr(a.c_str(), "maxtime")) hi = arg_value(&ctx, q + 8);
    else ctx.x40 = arg_value(&ctx, args[0].c_str());
  }
  (void)rec;
  if (ctx.x40 == 0.0f) {
    if (lo == 0.0f || hi == 0.0f) ctx.x40 = 0.01f;  // DAT_8019BE2C
    else ctx.x40 = rand01() * (hi - lo) + lo;
  }
  return 0;
}
// SetState (80084C88): +0x10 = the state named in the context's script (none: 0). Never done: the tick switches.
int a_set_state(float, AiSys*, ScriptCtx& ctx, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (first && !args.empty() && ctx.script) ctx.pending = state_by_name(*ctx.script, args[0]);
  return 0;
}
// ResetTimer (80084D24): +0x24 = 0 on the first frame.
int a_reset_timer(float, AiSys*, ScriptCtx& ctx, ScriptCtx*, const std::vector<std::string>&, bool first) {
  if (first) ctx.timer = 0.0f;
  return 1;
}
// SetMessage (8013287C): "name=" and "value=" / "increment=" / "decrement=" (80083958 values).
int a_set_message(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  const char* name = nullptr;
  int how = 0;
  float v = 0.0f;  // DAT_801AD564
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "name")) {
      name = p + 5;
    } else if (const char* q = istrstr(a.c_str(), "value")) {
      v = arg_value(rec, q + 6);
    } else if (const char* r = istrstr(a.c_str(), "increment")) {
      v = arg_value(rec, r + 10);
      how = 1;
    } else if (const char* d = istrstr(a.c_str(), "decrement")) {
      v = arg_value(rec, d + 10);
      how = -1;
    }
  }
  if (Message* m = name ? message_get(name) : nullptr) {
    if (how == 0) m->value = v;
    else if (how == 1) m->value += v;
    else m->value -= v;
    if (trace()) std::fprintf(stderr, "[script] message %s = %g\n", m->name, m->value);
  }
  return 1;
}
// SetRunSpeed (801326F0), first run, on the context's creature: the AI run speed +0xF10 (read by 800A696C; 0 =
// the character's info +0x18). A plain argument is the speed (80083958; none: 0 = back to info). "multiply=<v>"
// multiplies the current speed (info +0x18 when unset) by v (default 1, DAT_801AD528), capped at "max=<v>" (default
// FLT_MAX, DAT_801AD52C; "max=default": info +0x18). Arguments by 80007CA8 (case-insensitive, anywhere in the word;
// "max=default" by 80007DA4, whole word), in order.
int a_set_run_speed(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  const float info_run = bef32(c->chr->info()->raw + 0x18);
  bool mul = false;
  float m = 1.0f, cap = 3.4028234663852886e+38f, v = 0.0f;  // DAT_801AD528 / 52C / 530
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "multiply=")) {
      mul = true;
      m = arg_value(rec, p + 9);
    } else if (ieq(a.c_str(), "max=default")) {
      cap = info_run;
    } else if (const char* q = istrstr(a.c_str(), "max=")) {
      cap = arg_value(rec, q + 4);
    } else {
      v = arg_value(rec, a.c_str());
    }
  }
  if (mul) {
    if (c->xf10 == 0.0f) c->xf10 = info_run;
    c->xf10 *= m;
    if (cap < c->xf10) c->xf10 = cap;
  } else {
    c->xf10 = v;
  }
  if (trace()) std::fprintf(stderr, "[script] SetRunSpeed creature %d: +0xF10 %g\n", c->index, c->xf10);
  return 1;
}
// SetWalkSpeed (80139D84), first run, on the context's creature: the AI walk cap +0xF14 = 0 (DAT_801AEBD0: the
// character's info +0x14), then, unless the first argument is "default" (80007DA4), its value (80083958).
int a_set_walk_speed(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->xf14 = 0.0f;
  if (!args.empty() && !ieq(args[0].c_str(), "default")) c->xf14 = arg_value(rec, args[0].c_str());
  if (trace()) std::fprintf(stderr, "[script] SetWalkSpeed creature %d: +0xF14 %g\n", c->index, c->xf14);
  return 1;
}
// CycleCharacter (801336A0; part 454), on the context's creature when it is a player (+0x284 not -1) in free play
// (DAT_804091F8); else 1. First run: the record's categories +0xB2 / +0xB3 = 8 (none), then by argument, in order
// (80007CA8: case-insensitive, anywhere in the word): "time" -> +0xB8 = the value after 5 characters ("time="),
// "Catagory" -> the category named after "Catagory=" (80007DA4 against 801D63C4: Jedi, JediBaddie, Blaster, ZipUp,
// HighJump, Teleport, Astromech, Protocol) into +0xB2, or +0xB3 when +0xB2 is set, "min_speed=" -> +0xBC (80083958
// values). Then, in AI state 0xC, 0. With a category: the creature is slower than wanted (+0xBC set and the
// character's info run speed +0x18 below it) or of neither category (800CC284) -> the context's +0x40 counts up by
// DAT_80408E9C, and past +0xB8 goes back to 0 and the pad's pressed buttons (+0x61C +0x08) get 0x100 (the character
// switch): 0; else 1. Without one: the same count when too slow, and 1.
int a_cycle_character(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  static int gshown = 0;  // (not in the original)
  if (trace() && first && gshown++ < 3) std::fprintf(stderr, "[script] CycleCharacter gate: creature %p free play %d player %d\n", static_cast<void*>(c), int(GameFreePlay()), c ? c->player : -9);
  static const bool cycle_test = std::getenv("LSW_CYCLE_TEST") != nullptr;  // (test only: free play's gate passed)
  if (!c || !(GameFreePlay() || cycle_test) || c->player == -1) return 1;
  if (first) {
    rec->xb2 = rec->xb3 = 8;
    for (const std::string& a : args) {
      if (const char* t = istrstr(a.c_str(), "time")) {
        rec->xb8 = arg_value(rec, t + 5);
      } else if (const char* k = istrstr(a.c_str(), "Catagory")) {
        for (int i = 0; i < 8; ++i)
          if (ieq(CategoryName(i), k + 9)) {
            if (rec->xb2 < 8) rec->xb3 = std::uint8_t(i);
            else rec->xb2 = std::uint8_t(i);
            break;
          }
      } else if (const char* m = istrstr(a.c_str(), "min_speed=")) {
        rec->xbc = arg_value(rec, m + 10);
      }
    }
  }
  if (first && cycle_test && '0' <= std::getenv("LSW_CYCLE_TEST")[0] && std::getenv("LSW_CYCLE_TEST")[0] <= '7')
    rec->xb2 = std::uint8_t(std::getenv("LSW_CYCLE_TEST")[0] - '0');  // (test only: the wanted category)
  if (c->ai.state == 0xC) return 0;
  const float run = bef32(c->chr->info()->raw + 0x18);
  static int fshown = 0;  // (not in the original)
  if (first && trace() && fshown++ < 6)
    std::fprintf(stderr, "[script] CycleCharacter creature %d type 0x%X: categories %d (%d) / %d (%d), time %g, min speed %g (run %g)\n",
                 c->index, c->type, rec->xb2, int(rec->xb2 < 8 && CreatureCategory(*c, rec->xb2)), rec->xb3,
                 int(rec->xb3 < 8 && CreatureCategory(*c, rec->xb3)), rec->xb8, rec->xbc, run);
  const bool slow = rec->xbc != 0.0f && run < rec->xbc;  // DAT_801AD668
  auto tick = [&] {
    ctx.x40 += g_frame_dt;  // DAT_80408E9C
    if (ctx.x40 <= rec->xb8) return;
    ctx.x40 = 0.0f;
    if (c->ai.pad) c->ai.pad->pressed |= 0x100u;
    if (trace()) std::fprintf(stderr, "[script] CycleCharacter creature %d: switch (categories %d / %d, min speed %g)\n",
                              c->index, rec->xb2, rec->xb3, rec->xbc);
  };
  if (rec->xb2 < 8) {
    if (slow || (!CreatureCategory(*c, rec->xb2) && (7 < rec->xb3 || !CreatureCategory(*c, rec->xb3)))) {
      tick();
      return 0;
    }
    return 1;
  }
  if (slow) tick();
  return 1;
}
// PressActionButton (80139594; part 484), every run, on the context's creature: its pad's pressed buttons get 0x40
// (action) and +0xF24 |= 0x8400000. 1.
int a_press_action_button(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (c->ai.pad) c->ai.pad->pressed |= 0x40u;
  c->f24 |= 0x8400000u;
  if (trace()) std::fprintf(stderr, "[script] PressActionButton creature %d\n", c->index);
  return 1;
}
// PressTagButton (80139550; part 484), every run: the pad's pressed buttons get 0x10 (tag; Jango's rocket 800FA720). 1.
int a_press_tag_button(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (c->ai.pad) c->ai.pad->pressed |= 0x10u;
  if (trace()) std::fprintf(stderr, "[script] PressTagButton creature %d\n", c->index);
  return 1;
}
// SetGravityHeight (8013A2C4; part 484), first run, on the context's creature: +0xF28 &= ~0x20000000, the hover
// height +0x1058 = FLT_MAX (DAT_801AEBD8: none, 800E6638 keeps its own), then each argument's value (80083958, so
// "default" is 0: no hover). 1.
int a_set_gravity_height(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f28 &= ~0x20000000u;
  c->x1058 = 3.4028235e38f;
  for (const std::string& a : args) c->x1058 = arg_value(rec, a.c_str());
  if (trace()) std::fprintf(stderr, "[script] SetGravityHeight creature %d: %g\n", c->index, c->x1058);
  return 1;
}
// SetHoverPhase (8013A014; part 484), for a type-7 creature (Jango) only (else done): the first run sets the wanted
// phase, record +0xB2 = 1 (0 with an argument "FALSE"). While AI +0x7CB (1 = hovering) is not what is wanted, the pad's
// pressed buttons get 0x20 (jump: 800EF000 starts / ends the hover) and the action waits (0); then 1.
int a_set_hover_phase(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || c->type != 7) return 1;
  if (first) {
    rec->xb2 = 1;
    for (const std::string& a : args)
      if (ieq(a.c_str(), "FALSE")) rec->xb2 = 0;
  }
  const bool hovering = c->ai.x7cb == 1;
  if ((rec->xb2 != 0) == hovering) return 1;
  if (c->ai.pad) c->ai.pad->pressed |= 0x20u;
  if (trace()) std::fprintf(stderr, "[script] SetHoverPhase creature %d: want %d, +0x7CB %d\n", c->index, rec->xb2,
                            c->ai.x7cb);
  return 0;
}
// SetLastSafePathPos (80138818; part 484), first run: the context's creature, or "character=<name>" (8012D23C); its
// safe positions +0x1DC and +0x1C4 = its position. 1.
int a_set_last_safe_path_pos(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args,
                             bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  for (const std::string& a : args)
    if (const char* p = istrstr(a.c_str(), "character=")) c = creature_by_name(s, p + 10, false);
  if (!c) return 1;
  std::memcpy(c->x1dc, c->pos, sizeof c->x1dc);
  std::memcpy(c->x1c4, c->pos, sizeof c->x1c4);
  if (trace()) std::fprintf(stderr, "[script] SetLastSafePathPos creature %d\n", c->index);
  return 1;
}
// SetScriptState (80138618; part 484), first run: the context's creature, or "character=<name>" (8012D23C); "state="
// names a state of its first script (8008386C on +0x2A0). Found: the references dropped (+0x2D8 = 0) and the state
// set (8007ECB8 with that script and state). 1.
int a_set_script_state(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  const char* name = nullptr;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "character=")) c = creature_by_name(s, p + 10, false);
    else if (const char* q = istrstr(a.c_str(), "state=")) name = q + 6;
  }
  if (!c || !name || !c->script.first) return 1;
  ScpState* st = state_by_name(*c->script.first, name);
  if (!st) return 1;
  c->script.depth = 0;
  AIScriptSet(s, &c->script, c->script, nullptr, nullptr, nullptr, false, c->script.first, st);
  if (trace()) std::fprintf(stderr, "[script] SetScriptState creature %d -> %s\n", c->index, name);
  return 1;
}
// HoverPhase (80136C54; part 484): the record's creature's AI +0x7CB (1 hovering), else 0.0 (DAT_801AEA40).
float c_hover_phase(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  Creature* c = creature_of(rec);
  return c ? float(c->ai.x7cb) : 0.0f;
}
// UsingForceLightning (80135B70; part 485): 1.0 (DAT_801AE920) when the record's creature's AI state (+0x7DF) is 0x27
// (the Force lightning), else 0.0 (DAT_801AE924).
float c_using_force_lightning(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  Creature* c = creature_of(rec);
  return c && c->ai.state == 0x27 ? 1.0f : 0.0f;
}
// TagCharacter (8013BE98; part 485), first run with arguments: the record's creature, or "character=<name>" (8012D23C:
// none found = nobody), and "tag_to=<name>" (none = 0). With a creature: 800EC9B8 swaps its player role with the
// target (or the first fit), then 800ABCC8. 1.
int a_tag_character(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  Creature* c = creature_of(rec);
  Creature* to = nullptr;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "character=")) c = creature_by_name(s, p + 10, false);
    else if (const char* q = istrstr(a.c_str(), "tag_to=")) to = creature_by_name(s, q + 7, false);
  }
  if (!c) return 1;
  Creature* t = CreatureTagSwap(*c, to);  // 800EC9B8
  CreaturesPadPlayers();                  // 800ABCC8
  if (trace()) std::fprintf(stderr, "[script] TagCharacter creature %d (type 0x%X) -> %d (type 0x%X); players: type 0x%X, 0x%X\n", c->index, int(c->type), t ? t->index : -1, t ? int(t->type) : -1,
                             s && s->p1 ? int(s->p1->type) : -1, s && s->p2 ? int(s->p2->type) : -1);
  return 1;
}
// TakeDamage (8013BD64; part 486), first run with arguments: the record's creature, or "character=<name>" (8012D23C:
// none found = nothing done), "hitter=<name>" (none = 0), "damage=<value>" (80083958, truncated; default 1); then
// 800D407C(hitter, creature, damage). 1.
int a_take_damage(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  Creature* c = creature_of(rec);
  Creature* hitter = nullptr;
  int dmg = 1;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "character=")) c = creature_by_name(s, p + 10, false);
    else if (const char* h = istrstr(a.c_str(), "hitter=")) hitter = creature_by_name(s, h + 7, false);
    else if (const char* d = istrstr(a.c_str(), "damage=")) dmg = int(arg_value(rec, d + 7));
  }
  if (!c) return 1;
  const int r = CreatureTakeHit(hitter, *c, dmg);  // 800D407C
  if (trace()) std::fprintf(stderr, "[script] TakeDamage creature %d (type 0x%X) damage %d hitter %d: %d, hit points %d\n",
                            c->index, int(c->type), dmg, hitter ? hitter->index : -1, r, int(c->x1085));
  return 1;
}
// Side (80135FCC, parse 80135F2C; part 488): the argument "baddy" / "baddie" -> -1, "goody" / "goodie" -> 1, else 0
// (80007DA4, case ignored). 1.0 (DAT_801AE964) when the creature (record +0x50) is on that side: -1 +0x208 bit 1,
// 0 bit 4 (neutral), 1 neither of 5; else 0.0 (also with no creature).
std::intptr_t p_side(AiSys*, const std::string& a) {
  if (ieq(a.c_str(), "baddy") || ieq(a.c_str(), "baddie")) return -1;
  if (ieq(a.c_str(), "goody") || ieq(a.c_str(), "goodie")) return 1;
  return 0;
}
float c_side(AiSys*, ScriptCtx&, ScriptCtx* rec, const ScpCond& k) {
  const Creature* c = creature_of(rec);
  if (!c) return 0.0f;
  switch (int(k.parsed)) {
    case 1: return (c->f208 & 5u) ? 0.0f : 1.0f;
    case -1: return (c->f208 & 1u) ? 1.0f : 0.0f;
    case 0: return (c->f208 & 4u) ? 1.0f : 0.0f;
    default: return 0.0f;
  }
}
// OnSameObjectAsPlayer (80136974; part 488): 1.0 (DAT_801AE9F0) when both the creature and the player creature
// (DAT_80409004) have +0x284 & 0xFFFF00 (+0x285 / +0x286: on or near the ground, now or last frame) and stand on the same
// platform (+0x282, not -1); else 0.0.
float c_on_same_object_as_player(AiSys* s, ScriptCtx&, ScriptCtx* rec, const ScpCond&) {
  const Creature* c = creature_of(rec);
  const Creature* p = s ? s->p1 : nullptr;
  if (!c || !p) return 0.0f;
  auto standing = [](const Creature* x) { return x->grounded != 0 || x->prev_grounded != 0; };
  return standing(c) && standing(p) && c->platform != -1 && c->platform == p->platform ? 1.0f : 0.0f;
}
// SetCircleDirection (801393E0; part 488), first run: each argument (80007DA4, case ignored): "Clockwise" sets +0x440
// 0x400000, "AntiClockwise" clears it, "Reverse" flips it, "Random" clears it when 8000C038 <= 0.5 (DAT_801AEBB0), else
// sets it. 1.
int a_set_circle_direction(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "Clockwise")) c->x440 |= 0x400000u;
    else if (ieq(a.c_str(), "AntiClockwise")) c->x440 &= ~0x400000u;
    else if (ieq(a.c_str(), "Reverse")) c->x440 ^= 0x400000u;
    else if (ieq(a.c_str(), "Random")) c->x440 = rand01() <= 0.5f ? (c->x440 & ~0x400000u) : (c->x440 | 0x400000u);
  }
  return 1;
}
// CanShootObstructions (8013B8FC; part 488), every run: +0xF24 |= 1, cleared by an argument "FALSE" (case ignored). 1.
int a_can_shoot_obstructions(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  c->f24 |= 1u;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "FALSE")) c->f24 &= ~1u;
  return 1;
}
// ImmuneToKillTerrain (80138020; part 488), first run: +0xF24 |= 0x200, cleared by an argument "false". 1.
int a_immune_to_kill_terrain(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f24 |= 0x200u;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "false")) c->f24 &= ~0x200u;
  return 1;
}
// DumpCollectables (8013923C; part 488), every run: the creature's studs (AI +0x140) = 0. 1.
int a_dump_collectables(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  if (Creature* c = creature_of(rec)) c->ai.x140 = 0;
  return 1;
}
// ResetDoorTrigger (80137E10; part 488), first run with a creature record: every argument holding "name" takes the next
// one as a door's name: 801091AC(world, name) (the door trigger reset: locked and closed). 1.
int a_reset_door_trigger(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!rec || !rec->creature || !first) return 1;
  for (std::size_t i = 0; i < args.size(); ++i)
    if (istrstr(args[i].c_str(), "name")) {
      ++i;
      if (i < args.size()) {
        DoorTriggerReset(args[i].c_str(), g_frame_dt);  // 801091AC
        if (trace()) std::fprintf(stderr, "[script] ResetDoorTrigger %s\n", args[i].c_str());
      }
    }
  return 1;
}
// PressJumpButton (80139620; part 455), every run, on the context's creature: its pad's pressed buttons (+0x61C
// +0x08) get 0x20 (jump). 1.
int a_press_jump_button(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (c && c->ai.pad) c->ai.pad->pressed |= 0x20u;
  if (c && trace()) std::fprintf(stderr, "[script] PressJumpButton creature %d%s\n", c->index, c->ai.pad ? "" : " (no pad)");
  return 1;
}
// CnxController (80133AD8; part 183), first run, level scripts only (a creature's context: the error "Action_
// CnxController: only level script can call this", then it goes on). Arguments by 80007CA8 (case-insensitive,
// anywhere in the word), first match in this order: "on_frames" (second pass), "from=", "to=", "obj=", "cutscene=",
// "pathname=" (8008F820; none = the current path), "CheckVisible", "bothways", "on_flag" / "off_flag": with
// OBSTACLE_OPEN / OBSTACLE_CLOSED anywhere in the word that side's obstacle value (1 / 0), else the flag named after
// "on_flag=" / "off_flag=" (8013392C) ORed into that side's mask. Then 8012BD1C; on success the flags and masks,
// and each "on_frames=<a> to <b>" ("lastframe" = -1; 80083958 values) with a <= b or b == -1 -> 8012CBA8.
int diner_path_index(const AiSys* s, const char* n) {  // 8008F820 (none: -1 = the current path)
  for (std::size_t i = 0; s && i < s->paths.size(); ++i)
    if (ieq(s->paths[i].name.c_str(), n)) return int(i);
  return -1;
}
int a_cnx_controller(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (rec) std::fprintf(stderr, "[script] Action_CnxController: only level script can call this\n");
  if (!first) return 1;
  const char *from = nullptr, *to = nullptr, *obj = nullptr, *cut = nullptr;
  int path = -1, check_visible = 0, bothways = 0, obst_on = 0, obst_off = 0;
  std::uint32_t on = 0, off = 0;
  for (const std::string& a : args) {
    const char* w = a.c_str();
    const char* p;
    if (istrstr(w, "on_frames")) continue;
    if ((p = istrstr(w, "from="))) from = p + 5;
    else if ((p = istrstr(w, "to="))) to = p + 3;
    else if ((p = istrstr(w, "obj="))) obj = p + 4;
    else if ((p = istrstr(w, "cutscene="))) cut = p + 9;
    else if ((p = istrstr(w, "pathname="))) path = diner_path_index(s, p + 9);
    else if (istrstr(w, "CheckVisible")) check_visible = 1;
    else if (istrstr(w, "bothways")) bothways = 1;
    else {
      const char* f = istrstr(w, "on_flag");
      const bool is_off = !f;
      if (is_off) f = istrstr(w, "off_flag");
      if (!f) continue;
      std::uint32_t& mask = is_off ? off : on;
      if (istrstr(w, "OBSTACLE_OPEN")) (is_off ? obst_off : obst_on) = 1;
      else if (istrstr(w, "OBSTACLE_CLOSED")) (is_off ? obst_off : obst_on) = 0;
      else mask |= PathCnxFlag(f + (is_off ? 9 : 8));
    }
  }
  PathCnxCtrl* c = AIPathCnxControllerCreate(s ? s->cnx.get() : nullptr, s, path, from, to, obj, cut);
  if (trace())
    std::fprintf(stderr, "[script] CnxController from=%s to=%s obj=%s cut=%s path %d: %s\n", from ? from : "-",
                 to ? to : "-", obj ? obj : "-", cut ? cut : "-", path, c ? "made" : "none");
  if (!c) return 1;
  c->on = on;
  c->off = off;
  c->flags = std::uint32_t(obst_off) << 27 | std::uint32_t(obst_on) << 28 | std::uint32_t(check_visible) << 29 |
             std::uint32_t(bothways) << 30 | (c->flags & 0x87FFFFFFu);
  for (const std::string& a : args) {
    const char* p = istrstr(a.c_str(), "on_frames");
    if (!p) continue;
    char buf[64];  // nustring_80007B6C into 64 bytes
    std::snprintf(buf, sizeof buf, "%s", std::strlen(p) >= 10 ? p + 10 : "");
    char* t = const_cast<char*>(istrstr(buf, "to"));
    if (!t) continue;
    *t = 0;
    const int lo = ieq(buf, "lastframe") ? -1 : int(arg_value(rec, buf));
    const int hi = ieq(t + 2, "lastframe") ? -1 : int(arg_value(rec, t + 2));
    if (lo <= hi || hi == -1) PathCnxSetFrames(c, lo, hi);
  }
  return 1;
}
// SetPathCnxFlag (80134A14; part 184), first run, only with a current path (aisys +0xC). Arguments, first match:
// "from" (80007CA8; the name 5 on), "to" (anywhere; the name 3 on), a flag name (8013392C, whole word: ORed into
// the set; JUMP_NOW also clears DONT_JUMP_NOW and back; OBSTACLE also means bothways), "bothways" / "FALSE" (whole
// words). The link from -> to in the current path (8008A6D4): its direction word (dir 1: +8, 0: +4) gets the flags
// (and loses the cleared ones), or with FALSE loses them; with bothways the other word too.
int a_set_path_cnx_flag(float, AiSys* s, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!s || s->paths.empty() || !first) return 1;
  const char *from = nullptr, *to = nullptr;
  std::uint32_t set = 0, clear = 0;
  bool both = false, on = true;
  for (const std::string& a : args) {
    const char* w = a.c_str();
    const char* p;
    if ((p = istrstr(w, "from"))) from = p + 5;
    else if ((p = istrstr(w, "to"))) to = p + 3;
    else if (const std::uint32_t f = PathCnxFlag(w)) {
      set |= f;
      if (f == 0x400) clear |= 0x800;
      else if (f == 0x800) clear |= 0x400;
      else if (f == 0x20000000) both = true;
    } else if (ieq(w, "bothways")) both = true;
    else if (ieq(w, "FALSE")) on = false;
  }
  if (!from || !to) return 1;
  int dir = 0;
  const int li = AIPathFindLink(s, s->cur_path, from, to, &dir);
  if (li < 0 || std::size_t(s->cur_path) >= s->paths.size()) return 1;
  AiLink& l = s->paths[std::size_t(s->cur_path)].links[std::size_t(li)];
  auto apply = [&](std::int32_t& v) {
    std::uint32_t u = std::uint32_t(v);
    if (on) u = (u | set) & ~clear;
    else u &= ~set;
    v = std::int32_t(u);
  };
  apply(dir ? l.f8 : l.f4);
  if (both) apply(dir ? l.f4 : l.f8);
  if (trace())
    std::fprintf(stderr, "[script] SetPathCnxFlag %s -> %s: link %d %s %08X%s (f4 %08X f8 %08X)\n", from, to, li,
                 on ? "set" : "clear", unsigned(set), both ? " bothways" : "", unsigned(l.f4), unsigned(l.f8));
  return 1;
}
// PathConnectionMaxLength (80083190), system action, first run only, with the AI system. Arguments by 80007CA8, first
// match: "from" (the name 5 on), "to" (3 on), "length" (7 on: a value by 80083958's rule, inlined; a missing one 0,
// DAT_8019BFB0). With both names, the current path's link from -> to (8008A6D4): +0x24 = the length; both its flag
// words (+4 / +8) get 0x08000000 when the length is set (!= 0) and the link's +0x1C is above length + 2 x the path's
// node 0 radius (its +0x78 -> +0x10), else lose it. Returns 1.
int a_path_cnx_max_length(float, AiSys* s, ScriptCtx& ctx, ScriptCtx*, const std::vector<std::string>& args,
                          bool first) {
  if (!s || !first) return 1;
  const char *from = nullptr, *to = nullptr;
  float len = 0.0f;  // DAT_8019BFB0
  for (const std::string& a : args) {
    const char* w = a.c_str();
    const char* p;
    if ((p = istrstr(w, "from"))) from = p + 5;
    else if ((p = istrstr(w, "to"))) to = p + 3;
    else if ((p = istrstr(w, "length"))) len = arg_value(&ctx, p + 7);
  }
  if (!from || !to || s->cur_path < 0 || std::size_t(s->cur_path) >= s->paths.size()) return 1;
  int dir = 0;
  const int li = AIPathFindLink(s, s->cur_path, from, to, &dir);
  AiPath& path = s->paths[std::size_t(s->cur_path)];
  if (li < 0 || std::size_t(li) >= path.links.size()) return 1;
  AiLink& l = path.links[std::size_t(li)];
  l.x24 = len;
  const float r = path.nodes.empty() ? 0.0f : path.nodes[0].r;
  const bool too_long = len != 0.0f && !(l.x1c <= (len + r) + r);
  if (too_long) l.f4 = std::int32_t(std::uint32_t(l.f4) | 0x08000000u), l.f8 = std::int32_t(std::uint32_t(l.f8) | 0x08000000u);
  else l.f4 = std::int32_t(std::uint32_t(l.f4) & ~0x08000000u), l.f8 = std::int32_t(std::uint32_t(l.f8) & ~0x08000000u);
  if (std::getenv("LSW_TRACE_PATH_MAX_LENGTH"))  // (not in the original)
    std::fprintf(stderr, "[path max length] %s -> %s: link %d length %.2f (link +0x1C %.2f, node r %.2f) %s (f4 %08X f8 %08X)\n",
                 from, to, li, len, l.x1c, r, too_long ? "set" : "clear", unsigned(l.f4), unsigned(l.f8));
  return 1;
}
// PlaySfx (80134C48; part 194), first run only. Arguments by 80007CA8, first match: "name=" (the sound, 5 on),
// "playcount=" (80083958, as a signed byte; default 1), "repdelay=" (the repeat interval), "startdelay=" (both
// 80083958 values, default 0.0, DAT_801AD8AC), "x=" / "y=" / "z=" (80083958; default 3.4e38, DAT_801AD604..60C),
// "character_pos=" (8012D23C(aisys, name, 0): its +0x90). The position: the character's, else x / y / z when all
// three were given (!= 3.4e38, DAT_801AD8B0), else none. With a name: 800E6394(startdelay, repdelay, name, count,
// pos). Returns 1.
int a_play_sfx(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  const char* name = nullptr;
  int count = 1;
  float start = 0.0f, rep = 0.0f;
  float xyz[3] = {3.4028235e38f, 3.4028235e38f, 3.4028235e38f};
  const float* pos = nullptr;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if ((p = istrstr(t, "name="))) name = p + 5;
    else if ((p = istrstr(t, "playcount="))) count = int(std::int8_t(int(arg_value(rec, p + 10))));
    else if ((p = istrstr(t, "repdelay="))) rep = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "startdelay="))) start = arg_value(rec, p + 11);
    else if ((p = istrstr(t, "x="))) xyz[0] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "y="))) xyz[1] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "z="))) xyz[2] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "character_pos="))) {
      const Creature* c = s ? creature_by_name(s, p + 14, false) : nullptr;
      pos = c ? c->mid : nullptr;  // (the original reads +0x90 of a null result: none here)
    }
  }
  bool copy = false;
  if (!pos && xyz[0] != 3.4028235e38f && xyz[1] != 3.4028235e38f && xyz[2] != 3.4028235e38f) pos = xyz, copy = true;
  if (trace())
    std::fprintf(stderr, "[script] PlaySfx %s: count %d, start %.2f, repeat %.2f%s\n", name ? name : "-", count, start,
                 rep, pos ? " (positioned)" : "");
  if (name) SfxQueueAdd(start, rep, name, count, pos, copy);
  return 1;
}
// MakeExplosion (801334CC), first run only (0 = nothing). Arguments by 80007CA8, first match: "x=" / "y=" / "z="
// (80083958 values; default 3.4e38, DAT_801AD604..60C), "type" (8009587C on the GLOBAL table DAT_80408F74 with the text
// 5 on, i.e. after "type="; default entry 0x1F). The entry index is then used in the LEVEL's table (world +0x1B8, +8
// entries of 0x14: the effect word): 80063E14(&-1, effect, pos, 1), one burst. The position: x / y / z when none is
// 3.4e38 (DAT_801AD610), else the record's creature's +0x90 (mid), else none. Returns 1.
// (An unknown type gives index -1, which the original reads before the table; nothing here. No level table: the
// original crashes; nothing here.)
int a_make_explosion(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  constexpr float kNone = 3.4028235e38f;
  float xyz[3] = {kNone, kNone, kNone};
  int type = 0x1F;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if ((p = istrstr(t, "x="))) xyz[0] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "y="))) xyz[1] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "z="))) xyz[2] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "type"))) type = EffectFind(&DebrisGlobalTable(), p + 5);
  }
  const float* pos = nullptr;
  if (xyz[0] != kNone && xyz[1] != kNone && xyz[2] != kNone) pos = xyz;
  else if (const Creature* c = creature_of(rec)) pos = c->mid;
  const LevelWorld* w = CurrentWorld();
  const EffectTable* lt = w ? LevelEffects(*w) : nullptr;
  int done = 0;
  if (pos && lt) done = EffectAt(lt, type, pos);
  if (std::getenv("LSW_TRACE_MAKE_EXPLOSION"))
    std::fprintf(stderr, "[make explosion] type %d (effect %d) at %s (%.2f %.2f %.2f): %s\n", type,
                 EffectId(lt, type), pos == xyz ? "x/y/z" : pos ? "creature" : "none", pos ? pos[0] : 0.0f,
                 pos ? pos[1] : 0.0f, pos ? pos[2] : 0.0f, done ? "burst" : "nothing");
  return 1;
}
// ObjectController (80133EB0; part 185), first run, level scripts only (a creature's context: CnxController's
// error text, then it goes on). Arguments by 80007CA8, first match: "on_frames" (second pass), "controller=" (the
// driving special), "CheckVisible", "obj_on=" / "obj_off=" (up to 16: the special found in the world scene, 80012D00,
// becomes the next slot, its bit set in that side's mask and cleared in the other; not found: no slot). Then
// 80108BE0; on success the slots, count, masks, CheckVisible, and each "on_frames=<a> to <b>" (80083958 values,
// no "lastframe") with a <= b -> 80108D2C. No level script on the disc uses it.
int a_object_controller(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args,
                        bool first) {
  if (rec) std::fprintf(stderr, "[script] Action_CnxController: only level script can call this\n");
  if (!first) return 1;
  LevelWorld* w = CurrentWorld();
  NuGScn* scene = w && w->scene ? w->scene.get() : nullptr;
  const char* name = nullptr;
  int check_visible = 0, n = 0;
  std::uint32_t on = 0, off = 0;
  NuSpecial objs[16];
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if (istrstr(t, "on_frames")) continue;
    if ((p = istrstr(t, "controller="))) name = p + 11;
    else if (istrstr(t, "CheckVisible")) check_visible = 1;
    else if ((p = istrstr(t, "obj_on="))) {
      if (n < 16 && scene && NuSpecialFind(scene, &objs[n], p + 7, 1)) {
        off &= ~(1u << n), on |= 1u << n;
        ++n;
      }
    } else if ((p = istrstr(t, "obj_off="))) {
      if (n < 16 && scene && NuSpecialFind(scene, &objs[n], p + 8, 1)) {
        on &= ~(1u << n), off |= 1u << n;
        ++n;
      }
    }
  }
  ObjCtrl* c = ObjectControllerCreate(s ? s->objctrl.get() : nullptr, name);
  if (trace()) std::fprintf(stderr, "[script] ObjectController %s: %d objects, %s\n", name ? name : "-", n, c ? "made" : "none");
  if (!c) return 1;
  for (int i = 0; i < n; ++i) c->objs[i] = objs[i];
  c->count = n;
  c->on = std::uint16_t(on);
  c->off = std::uint16_t(off);
  c->flags = std::uint32_t(check_visible) << 31 | (c->flags & 0x7FFFFFFFu);
  for (const std::string& a : args) {
    const char* p = istrstr(a.c_str(), "on_frames");
    if (!p) continue;
    char buf[64];  // nustring_80007B6C into 64 bytes
    std::snprintf(buf, sizeof buf, "%s", std::strlen(p) >= 10 ? p + 10 : "");
    char* t = const_cast<char*>(istrstr(buf, "to"));
    if (!t) continue;
    *t = 0;
    const int lo = int(arg_value(rec, buf)), hi = int(arg_value(rec, t + 2));
    if (lo <= hi) ObjCtrlSetFrames(c, lo, hi);
  }
  return 1;
}
// CreatePod (8014F3EC; part 152), first run: "spline_id=", "type=" (8012CD50: the name's index in the area's character
// list), "spline_start=", "spline_end=", "time_factor=" (80083958 values; 0 / 1 / 1 by default), "pacemaker" and
// "damaged" (whole words, 80007DA4); the pod made by level_cbs.cpp.
int a_create_pod(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  int id = -1, index = 0xFF;
  float start = 0.0f, end = 1.0f, factor = 1.0f;  // DAT_801AFF34 / 801AFF38
  bool pace = false, damaged = false;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    if (const char* p = istrstr(t, "spline_id=")) id = int(std::uint32_t(arg_value(rec, p + 10)));
    else if (const char* q = istrstr(t, "type=")) index = CharScriptIndex(q + 5);
    else if (const char* r = istrstr(t, "spline_start=")) start = arg_value(rec, r + 13);
    else if (const char* e = istrstr(t, "spline_end=")) end = arg_value(rec, e + 11);
    else if (const char* f = istrstr(t, "time_factor=")) factor = arg_value(rec, f + 12);
    else if (ieq(t, "pacemaker")) pace = true;
    else if (ieq(t, "damaged")) damaged = true;
  }
  return PodRaceCreatePod(id, index, start, end, factor, pace, damaged);
}
// SetLapTime (8015022C), first run and only while the race's limit is 0: "maxlaptime=", "laptime=",
// "nattempts_per_increment=", "increment=" (80083958 values; looked for in that order).
// 8014F86C: Sebulba (level_cbs.cpp PodRaceSebulba); 1 (done) without the rec's creature (ctx +0x50).
int a_sebulba(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  return PodRaceSebulba(*c, ctx.x40, first);
}

// UseForce (80134574) and RemoveThrownForceObjects (80139C90): game/force_throw.cpp.
int a_use_force(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  return ForceUseAction(*c, ctx.x40, args, first);
}
int a_remove_thrown(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>&, bool) {
  return ForceThrowRemoveAll();
}

// JudderGameCamera (8013A6E0): on the first run a jolt 800AFFD8(amount, 803E0118, axis, 0): "axis=x" / "axis=y" /
// "axis=z" the axis (0 / 1 / 2; x by default), "time=" the amount (0.1 by default, DAT_801AEBDC).
int a_judder_camera(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  float amount = 0.1f;
  int axis = 0;
  for (const std::string& s : args) {
    const char* a = s.c_str();
    if (istrstr(a, "axis=x")) axis = 0;
    else if (istrstr(a, "axis=y")) axis = 1;
    else if (istrstr(a, "axis=z")) axis = 2;
    else if (const char* t = istrstr(a, "time")) amount = arg_value(rec, t + 5);
  }
  GameCameraShake(amount, axis, nullptr);
  return 1;
}

// CameraShake (8013A7E8): on the first run the timed noise shake 800B02E0: "mul=" the amount (1 by default,
// DAT_801AEBE0), "time=" its time (0, DAT_801AEBE4), "speed=" its speed (1).
int a_camera_shake(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  float speed = 1.0f, time = 0.0f;
  float amount = speed;
  for (const std::string& s : args) {
    const char* a = s.c_str();
    if (const char* m = istrstr(a, "mul=")) amount = arg_value(rec, m + 4);
    else if (const char* t = istrstr(a, "time=")) time = arg_value(rec, t + 5);
    else if (const char* v = istrstr(a, "speed=")) speed = arg_value(rec, v + 6);
  }
  GameCameraShakeTimed(amount, time, speed);
  return 1;
}

int a_set_lap_time(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || !PodRaceLapTimeOpen()) return 1;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    if (const char* p = istrstr(t, "maxlaptime=")) {
      const float v = arg_value(rec, p + 11);
      PodRaceSetLapTimes(&v, nullptr, nullptr, nullptr);
    } else if (const char* q = istrstr(t, "laptime=")) {
      const float v = arg_value(rec, q + 8);
      PodRaceSetLapTimes(nullptr, &v, nullptr, nullptr);
    } else if (const char* r = istrstr(t, "nattempts_per_increment=")) {
      const int v = int(arg_value(rec, r + 0x18));
      PodRaceSetLapTimes(nullptr, nullptr, &v, nullptr);
    } else if (const char* e = istrstr(t, "increment=")) {
      const float v = arg_value(rec, e + 10);
      PodRaceSetLapTimes(nullptr, nullptr, nullptr, &v);
    }
  }
  return 1;
}
// MushroomCollapse (8014EDCC): PodRace_B's cut machine settings, first run only and only once (level_cbs.cpp).
int a_mushroom_collapse(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || PodRaceMushroomArmed()) return 1;
  static const struct { const char* key; int len; } kKeys[6] = {
      {"trigger_crash=", 0xE}, {"trigger_collapse=", 0x11}, {"max_time_available=", 0x13},
      {"time_available=", 0xF}, {"time_increment=", 0xF}, {"nattempts_per_increment=", 0x18}};
  for (const std::string& a : args) {
    const char* t = a.c_str();
    for (int k = 0; k < 6; ++k)
      if (const char* p = istrstr(t, kKeys[k].key)) {
        PodRaceMushroomSet(k, arg_value(rec, p + kKeys[k].len));
        break;
      }
    // (8014EDCC: D0C raised to D08 after every argument, matched or not)
    PodRaceMushroomSet(-1, 0.0f);
  }
  PodRaceMushroomArm();
  return 1;
}
// EnableSock (8013A608, first run): "ix" (the value from 3 on: the sock, -1 without) and "FALSE" (off); the sock on
// (8009CB88) or off (8009CBC4) in world +0x2DC.
int a_enable_sock(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  bool on = true;
  int sock = -1;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    if (const char* p = istrstr(t, "ix")) sock = int(arg_value(rec, p + 3));
    else if (istrstr(t, "FALSE")) on = false;
  }
  SocksEnable(sock, on);
  if (trace()) std::fprintf(stderr, "[script] EnableSock: sock %d %s\n", sock, on ? "on" : "off");
  return 1;
}
// RaceLap (8013761C): the lap DAT_8040B108.
float c_race_lap(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond&) { return float(PodRaceCount()); }
// Activate (80137EAC): a spawn record's creature placed (800A4E68); else made active (+0x20C 0x80000) and to Base.
int a_activate(float, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (c->x346 == 0xFF) {
    c->f20c |= 0x80000u;
    AIScriptGotoState(ctx, "Base");
  } else if (s) {
    CreatureAISpawn(*c, *s);
  }
  if (trace()) std::fprintf(stderr, "[script] %d activated\n", c->index);
  return 1;
}

// The hint words: an "id=" argument (DAT_801AD64C "id", value after 3 characters, 80083958 on the record); none: -1.
int hint_arg(ScriptCtx* rec, const std::vector<std::string>& args) {
  int id = -1;
  for (const std::string& a : args)
    if (const char* p = istrstr(a.c_str(), "id")) id = int(arg_value(rec, p + 3));
  return id;
}
// SetHint (8013AAB0): the hint panel shows this text, not forced (800D875C(id, 0)).
int a_set_hint(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (first) {
    const int id = hint_arg(rec, args);
    if (trace()) std::fprintf(stderr, "[script] SetHint 0x%X\n", unsigned(id));
    HintShow(id, false);
  }
  return 1;
}
// SetHintComplete (8013AB40): the hint marked seen (800D99C8).
int a_set_hint_complete(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (first) {
    const int id = hint_arg(rec, args);
    if (trace()) std::fprintf(stderr, "[script] SetHintComplete 0x%X\n", unsigned(id));
    HintMarkSeen(id);
  }
  return 1;
}
// CancelHint (8013ABCC): the current hint ends (800D9A60; no run test in the original).
int a_cancel_hint(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>&, bool) {
  HintHide();
  return 1;
}

// ---- Part 96: the door words (args in r6, count r7, run r8) ----
Obstacle* door_by_name(const std::string& n) {  // (80108710 / 801087C4 / 80106CD8 walk world +0x238 by name: 80007DA4)
  const int i = ObstacleIndex(n.c_str());
  return i < 0 ? nullptr : &Obstacles()[std::size_t(i)];
}
// EndLoopingAnimation (8013B18C; part 458), first run with arguments: the last argument names the obstacle
// (80108E6C); found -> 80108930(o, 0, 0): its parts' animations stop looping and play on to their end. 1.
int a_end_looping_animation(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  if (Obstacle* o = door_by_name(args.back())) ObstacleEndLooping(o, 0, 0);
  else if (trace()) std::fprintf(stderr, "[script] EndLoopingAnimation: no obstacle %s\n", args.back().c_str());
  return 1;
}
// LockDoor (8013AD6C): 80108710(args[0], 0): the obstacle +0x18 |= 8 (locked).
int a_lock_door(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (first && !args.empty())
    if (Obstacle* o = door_by_name(args[0])) o->flags |= 8u;
  return 1;
}
// UnLockDoor (8013ADA8): 801087C4(args[0], 0): +0x18 &= ~8.
int a_unlock_door(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (first && !args.empty())
    if (Obstacle* o = door_by_name(args[0])) o->flags &= ~8u;
  return 1;
}
// CloseDoor (8013ADE4): 80106CD8(args[0], 0) (an open door's close delay counts down by DAT_80408E9C instead).
int a_close_door(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (first && !args.empty()) ObstacleClose(door_by_name(args[0]), g_frame_dt);
  return 1;
}
// OpenDoor (8013AE20): the last argument that isn't "stayopen" names the door; "stayopen" (exact, case folded) keeps
// it open: 80106A30(0.0 (DAT_801AEBE8), door, no camera, keep).
int a_open_door(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  const std::string* name = nullptr;
  int keep = 0;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "stayopen")) keep = 1;
    else name = &a;
  }
  if (name)
    if (LevelWorld* w = CurrentWorld()) ObstacleOpen(*w, 0.0f, door_by_name(*name), 0, keep);
  return 1;
}
// DoorSetStayOpen (8013AEC8): the last argument that isn't "FALSE" names the door (none: 80108E6C(null) finds
// nothing); +0x18 |= 0x100 (stay_open), or with "FALSE" &= ~0x120.
int a_door_stay_open(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  const std::string* name = nullptr;
  bool on = true;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "FALSE")) on = false;
    else name = &a;
  }
  if (Obstacle* o = name ? door_by_name(*name) : nullptr) {
    if (on) o->flags |= 0x100u;
    else o->flags &= ~0x120u;
  }
  return 1;
}
// ActivateGadget (8013B048), first run only and only with arguments: every argument is looked up as an obstacle
// (80108E6C) and the last result kept (a name not found clears it); that obstacle is started as a gadget
// (GadgetStart 80107A6C(o, 0)).
int a_activate_gadget(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  Obstacle* o = nullptr;
  for (const std::string& a : args) o = door_by_name(a);
  if (std::getenv("LSW_TRACE_ACTIVATE_GADGET"))  // (not in the original)
    std::fprintf(stderr, "[activate gadget] %s (%d arguments)\n", o ? o->name : "(none)", int(args.size()));
  if (o)
    if (const LevelWorld* w = CurrentWorld()) GadgetStart(*w, *o, 0);
  return 1;
}
// SetObstacleChainPhase (8013B0BC), first run only and only with arguments: "phase=<n>" (80083958 on the text after
// it; default -1) and any other argument names the obstacle (80108E6C; the last one wins, a name not found clears
// it). An obstacle in a chain (+0x71 != -1) has its chain set to link n - 1 (80105500: the obstacles of that link
// shown, the others reset and hidden). Phases count from 1 as ObstacleChainPhase reports them.
int a_set_chain_phase(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  int phase = -1;
  Obstacle* o = nullptr;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "phase=")) phase = int(arg_value(rec, p + 6));
    else o = door_by_name(a);
  }
  if (o && std::int8_t(o->chain[0]) != -1)
    if (LevelWorld* w = CurrentWorld()) ObstacleChainSet(*w, std::int8_t(o->chain[0]), phase - 1);
  if (std::getenv("LSW_TRACE_SET_CHAIN_PHASE"))  // (not in the original)
    std::fprintf(stderr, "[set chain phase] obstacle %s chain %d phase %d\n", o ? o->name : "(none)",
                 o ? int(std::int8_t(o->chain[0])) : -1, phase);
  return 1;
}
// SetDoorFinished (8013AF84): the last argument that isn't "FALSE" names the door (80108E6C); +0x18 |= 0x20 (finished:
// the door update leaves it as it is), or with "FALSE" &= ~0x20.
// ---- Part 99: the turret words ----
// TurretAlive (eval 80135BD8, parse 80135BB0 = 8014085C(world +0x578, the name)): 1 when found and not destroyed.
std::intptr_t p_turret(AiSys*, const std::string& a) { return reinterpret_cast<std::intptr_t>(TurretFind(a.c_str())); }
float c_turret_alive(AiSys*, ScriptCtx&, ScriptCtx*, const ScpCond& c) {
  const Turret* t = reinterpret_cast<const Turret*>(c.parsed);
  return (t && !(t->flags & 0x80)) ? 1.0f : 0.0f;  // DAT_801AE928 / 92C
}
// ActivateTurret (80139F30): an argument holding "name" takes the next as the turret's (8014085C); one holding
// "FALSE" makes it inactive. +0x6E bit 1 cleared (active) or set.
int a_activate_turret(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  bool on = true;
  Turret* t = nullptr;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (!istrstr(args[i].c_str(), "name")) {
      if (istrstr(args[i].c_str(), "FALSE")) on = false;
    } else if (++i < args.size()) {
      t = TurretFind(args[i].c_str());
    }
  }
  if (t) t->flags = on ? std::uint16_t(t->flags & 0xFFFE) : std::uint16_t(t->flags | 1);
  return 1;
}

int a_set_door_finished(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  const std::string* name = nullptr;
  bool on = true;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "FALSE")) on = false;
    else name = &a;
  }
  if (Obstacle* o = name ? door_by_name(*name) : nullptr) {
    if (on) o->flags |= 0x20u;
    else o->flags &= ~0x20u;
  }
  return 1;
}

// ---- Part 37: the setter words (flags, view distances, sides, hit points, locators) ----
// Action arguments: (aisys, ctx, the record = creature +0x2A0, argv, argc, first frame). The record's +0x50 is the
// creature (whose +0 points to itself: the words read it as *(rec+0x50) or **(rec+0x50) alike). All run on their
// first frame only and are done at once, unless noted.

bool is_false(const std::string& a) { return ieq(a.c_str(), "FALSE"); }  // (s_FALSE / s_false: case-insensitive)

// "<word> [FALSE]": sets the bit, FALSE (any argument) clears it.
template <typename F>
int flag_word(ScriptCtx* rec, const std::vector<std::string>& args, bool first, F field, std::uint32_t bit) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  std::uint32_t& f = field(*c);
  f |= bit;
  for (const std::string& a : args)
    if (is_false(a)) f &= ~bit;
  return 1;
}

// DontPush (80085294): +0x20C 0x40000000. CanSeeBehind (80085328): 0x100000. FlatTerrain (800850D8): 0x8000000.
// DontUseShadowTerrain (80085200): 0x2000000.
std::uint32_t& f_20c(Creature& c) { return c.f20c; }
std::uint32_t& f_440(Creature& c) { return c.x440; }
std::uint32_t& f_f28(Creature& c) { return c.f28; }
std::uint32_t& f_f24(Creature& c) { return c.f24; }
int a_dont_push(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x40000000u);
}
int a_can_see_behind(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x100000u);
}
int a_flat_terrain(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x8000000u);
}
int a_no_shadow_terrain(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x2000000u);
}
// NoTerrain (80084FB0): +0x20C 0x4000000 (800A76AC: no terrain sweep, position += velocity x dt). NoLosCheck
// (80085044): 0x200000 (sightings need no line of sight, aiaware.cpp). ShadowTerrain (8008516C): 0x10000000 (the
// no-sweep test's floor query, 800A76AC). Same form: first run, set, "false" (80007DA4) clears.
int a_no_terrain(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x4000000u);
}
int a_no_los_check(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x200000u);
}
int a_shadow_terrain(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_20c, 0x10000000u);
}
// IgnoreWallSplines (80084EA8): record +0x1A0 (creature +0x440) 0x1000000. RequiresLOS (800853BC): 0x2000.
int a_ignore_wall_splines(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_440, 0x1000000u);
}
int a_requires_los(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_440, 0x2000u);
}
// AttackOpponent (8012FB7C): fight the opponent (+0x304) close up; never done (0), 1 without a creature. The arguments
// are not read ("range 0.5" in the scripts changes nothing). First frame: +0x358 (the fire range) = 0.2 (DAT_801AD274).
// With an opponent, each frame: AISetDestination(its +0x33C, our +0x3D4, its point +0x3C4 and path state, mode 1:
// close in) and +0xF24 |= 0x8000000 (the weapon drawn). Then, not in free play (DAT_804091F8), a Jedi / JediBaddie
// (800CC284 0 / 1) or an AI (+0x284 -1): with +0x358 <= 0 the pad's +0x58 word |= 0x4000 (flags +0x5A: no move) and
// attack (pressed 0x40); else attack only within +0x358 + its +0x33C + our +0x33C (3-D, squared, 8000CD08). A
// non-Jedi player in free play instead counts the timer (+0x40) down by the frame time and, past 0, resets it to 0.5
// (DAT_801AD27C) and presses 0x100.
int a_attack_opponent(float dt, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) c->x358 = 0.2f;  // DAT_801AD274
  Creature* o = c->x304;
  if (!o) return 0;
  AiPathRef ref;
  ref.path = o->x3ac;
  ref.link = o->x3b0;
  ref.x28 = std::uint32_t(o->x3b4) << 24;  // (as EngageOpponent)
  std::memcpy(&ref.x2c, &o->x3b8, 4);
  ref.x30 = o->x3bc;
  ref.x34 = o->x3c0;
  AISetDestination(o->x33c, c->x3d4, *c, o->x3c4, &ref, 1);
  c->f24 |= 0x8000000u;
  GamePad* pad = c->ai.pad;
  const bool trace = std::getenv("LSW_TRACE_ATTACK_OPPONENT") != nullptr;  // (not in the original)
  if (!GameFreePlay() || CreatureCategory(*c, 0) || CreatureCategory(*c, 1) || c->player == -1) {
    if (c->x358 <= 0.0f) {
      if (pad) pad->flags |= 0x4000u;
    } else {
      const float d2 = (c->pos[0] - o->pos[0]) * (c->pos[0] - o->pos[0]) +
                       (c->pos[1] - o->pos[1]) * (c->pos[1] - o->pos[1]) +
                       (c->pos[2] - o->pos[2]) * (c->pos[2] - o->pos[2]);  // 8000CD08
      const float r = c->x358 + o->x33c + c->x33c;
      if (r * r <= d2) return 0;
    }
    if (pad) pad->pressed |= 0x40u;
    if (trace) std::fprintf(stderr, "[attack opponent] creature %d attacks %d\n", c->index, o->index);
  } else {
    ctx.x40 -= dt;  // DAT_80408E9C
    if (0.0f <= ctx.x40) return 0;
    ctx.x40 = 0.5f;  // DAT_801AD27C
    if (pad) pad->pressed |= 0x100u;
    if (trace) std::fprintf(stderr, "[attack opponent] player %d presses 0x100\n", c->index);
  }
  return 0;
}
// EngageOpponent (8012FD28): fight the opponent (+0x64; none: not done, waits). First frame, by argument:
// firerange= (+0xB8; else goalrange + 0.5, or 9999.9 when static), goalrange= (+0x134, 1.5 DAT_804099E8), minrange=
// (+0x134, flag 2 on +0xB2: never closes in), static (+0x134 = 0: stays put), offscreen (+0xB2 1: fires undrawn),
// no_fire_in_minicut (+0xB2 4), circle (+0xB3 = 1, +0x1A0 0x400000 toggled: the way round), fireinterval= (+0xBC,
// 1.5 DAT_804099EC), instant (the first shot at once); the shot timer (+0x40) = interval x random.
// Each frame: the goal range (0.1 when the opponent is not in its near table) against the 3-D distance:
// closer than range - 0.5 -> AISetDestination mode 2 (back off to the circle round it, walking: +0xB0 = 1); farther
// than range + 0.5 -> mode 1 (close in) unless minrange; between -> mode 3 (round it) with circle. The destination is
// the opponent's nearest path point (+0x124) and path state (+0x10C..), dist = min(range, its +0x9C). Static: faces
// it (+0x19C; type 0x5D only with +0xF28 0x1000). +0xF24 |= 0x8000000 (the weapon drawn, 80128D58).
// Fires (the attack button, +0xEF0 = the opponent) when sensed, drawn (or offscreen), within firerange and the
// opponent alive: the timer runs down (with no_fire_in_minicut during a minicut, DAT_8040AFA8: kept 0, interval x
// random + 2) and restarts at interval x (0.5 + random). Type 0x5D with +0xF28 0x1000 fires only within 2 (squared).
int a_engage_opponent(float dt, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                      bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    bool fire_set = false;
    c->x35c = 1.5f;  // DAT_804099EC
    c->x3d4 = 1.5f;  // DAT_804099E8
    float r = rand01();
    for (const std::string& a : args) {
      const char* t = a.c_str();
      if (const char* q = istrstr(t, "firerange")) {
        fire_set = true;
        c->x358 = arg_value(rec, q + 10);
      } else if (const char* q2 = istrstr(t, "goalrange")) {
        c->x3d4 = arg_value(rec, q2 + 10);
      } else if (const char* q3 = istrstr(t, "minrange=")) {
        c->x3d4 = arg_value(rec, q3 + 9);
        c->x352 |= 2;
      } else if (istrstr(t, "static")) {
        c->x3d4 = 0.0f;
      } else if (istrstr(t, "offscreen")) {
        c->x352 |= 1;
      } else if (istrstr(t, "no_fire_in_minicut")) {
        c->x352 |= 4;
      } else if (istrstr(t, "circle")) {
        c->x353 = 1;
        c->x440 ^= 0x400000u;
      } else if (const char* q4 = istrstr(t, "fireinterval")) {
        c->x35c = arg_value(rec, q4 + 13);
      } else if (istrstr(t, "instant")) {
        r = 0.0f;
      }
    }
    ctx.x40 = c->x35c * r;
    if (!fire_set) c->x358 = c->x3d4 != 0.0f ? c->x3d4 + 0.5f : 9999.9f;  // DAT_804099F0, DAT_801AD2F0
  }
  Creature* o = c->x304;
  if (!o) return 0;
  const float d2 = (c->pos[0] - o->pos[0]) * (c->pos[0] - o->pos[0]) +
                   (c->pos[1] - o->pos[1]) * (c->pos[1] - o->pos[1]) +
                   (c->pos[2] - o->pos[2]) * (c->pos[2] - o->pos[2]);  // 8000CD08
  float range = c->x3d4;
  const bool sensed = AISenses(*c, *o);
  if (range != 0.0f) range = sensed ? c->x3d4 : 0.1f;  // DAT_801AD2F4
  if (range == 0.0f) {
    if (c->type != 0x5D || (c->f28 & 0x1000u)) c->x43c = o->pos;
  } else {
    const float dist = range < o->x33c ? range : o->x33c;
    AiPathRef ref;
    ref.path = o->x3ac;
    ref.link = o->x3b0;
    ref.x28 = std::uint32_t(o->x3b4) << 24;  // (+0x114's byte as the word's first)
    std::memcpy(&ref.x2c, &o->x3b8, 4);      // (+0x118's flags in the float's place)
    ref.x30 = o->x3bc;
    ref.x34 = o->x3c0;
    const float lo = range - 0.5f, hi = range + 0.5f;
    if (d2 < lo * lo) {
      AISetDestination(dist, range, *c, o->x3c4, &ref, 2);
      c->x350 = 1;
    } else if (hi * hi < d2 && !(c->x352 & 2)) {
      AISetDestination(dist, range, *c, o->x3c4, &ref, 1);
      c->x350 = 0;
    } else if (c->x353) {
      AISetDestination(dist, range, *c, o->x3c4, &ref, 3);
      c->x350 = 0;
    }
  }
  c->f24 |= 0x8000000u;
  if (!sensed || !(c->drawn || (c->x352 & 1)) || !(d2 < c->x358 * c->x358) || (o->dead && !(0.0f < o->x103c)))
    return 0;
  const bool minicut = GameCameraCut() != 0;  // DAT_8040AFA8
  const auto tick = [&] {
    if (!minicut || !(c->x352 & 4)) ctx.x40 -= dt;
    else ctx.x40 = c->x35c * rand01() + 2.0f;  // DAT_801AD2F8
  };
  if (c->type == 0x5D) {
    tick();
    bool close = false;
    if (c->f28 & 0x1000u) {
      c->x43c = o->pos;
      if (d2 < 2.0f) close = true;
    }
    if (o->dead) return 0;
    if ((c->f28 & 0x1000u) && !close) return 0;
  } else {
    c->x43c = o->pos;
    tick();
    if (o->dead) return 0;
  }
  if (ctx.x40 <= 0.0f) {
    ctx.x40 = c->x35c * 0.5f + c->x35c * rand01();  // DAT_801AD2FC
    if (c->ai.pad) c->ai.pad->pressed |= 0x40u;
    c->xef0 = o;
    static const bool tr = std::getenv("LSW_TRACE_AWARE") != nullptr;  // (not in the original)
    if (tr) std::printf("[aware] engage fire: creature %d (type 0x%X) at %d d %.2f pad %d\n", c->index, c->type,
                        o->index, std::sqrt(d2), c->ai.pad ? 1 : 0);
  }
  return 0;
}

// DontRaycastLOS (8013C030): the near table's line-of-sight test off (+0x210 bit 31), back on when an argument is
// "false" (8008FCD0 then senses through walls).
int a_dont_raycast_los(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  bool on = true;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "false")) on = false;
  AIDontRaycastLOS(on);
  return 1;
}
// SetMaxMovementRange (80132E78): on the first run, the arguments in order: "Default" = DAT_8040900C, "All_Non_Party"
// = every live (+0x20C bit 31) +0x208 0x400 creature, "Locator" = mode 2, anything else a value (80083958; none = 0.0,
// DAT_801AD5C0). The range goes to +0x448 and the mode to +0x440 bits 3-4 (cleared when the range is <= 0). With
// All_Non_Party the original reuses its mode variable as the creature pointer, so those always get mode 1 (8).
int a_set_max_movement_range(float, AiSys*, ScriptCtx& ctx, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  if (!f) return 1;
  float range = 0.0f;
  bool all = false;
  std::uint32_t mode = 1;
  for (const std::string& w : a) {
    if (ieq("Default", w.c_str())) range = g_default_move_range;
    else if (ieq("All_Non_Party", w.c_str())) all = true;
    else if (ieq("Locator", w.c_str())) mode = 2;
    else range = arg_value(&ctx, w.c_str());
  }
  auto set = [&](Creature& c, std::uint32_t m) {
    c.x448 = range;
    c.x440 = (c.x440 & ~0x18u) | (range <= 0.0f ? 0u : m << 3);
    if (std::getenv("LSW_TRACE_MOVE_RANGE"))
      std::fprintf(stderr, "[move range] creature %d: max movement range %.2f mode %u\n", c.index, range,
                   range <= 0.0f ? 0u : m);
  };
  if (all) {
    for (int i = 0; i < CreatureCount(); ++i) {
      Creature* t = CreatureAt(i);
      if (t && (t->f20c & 0x80000000u) && (t->f208 & 0x400)) set(*t, 1);
    }
  } else if (Creature* c = creature_of(r)) {
    set(*c, mode);
  }
  return 1;
}
// SetDefaultMovementRange (8013A264): on the first run, each argument's value (80083958) in turn to DAT_8040900C
// (the last one stays): the leash CreatureAIReset gives the creatures reset after it.
int a_set_default_movement_range(float, AiSys*, ScriptCtx& ctx, ScriptCtx*, const std::vector<std::string>& a,
                                 bool f) {
  if (!f) return 1;
  for (const std::string& s : a) g_default_move_range = arg_value(&ctx, s.c_str());
  if (std::getenv("LSW_TRACE_MOVE_RANGE"))
    std::fprintf(stderr, "[move range] default movement range %.2f\n", g_default_move_range);
  return 1;
}
// PressSpecialButton (8013950C), every run, done at once: the record's creature's AI pad (+0xEEC +0x61C) gets 0x80 in
// its pressed word (+8), the special / use button, read by the creature's tick (creature.cpp: zip-ups, the Force,
// the special moves) as a player's press. (The original has no check for a missing pad.)
int a_press_special(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  if (Creature* c = creature_of(rec)) {
    if (c->ai.pad) c->ai.pad->pressed |= 0x80u;
    if (std::getenv("LSW_TRACE_PRESS_SPECIAL"))  // (not in the original)
      std::fprintf(stderr, "[press special] creature %d%s\n", c->index, c->ai.pad ? "" : " (no pad)");
  }
  return 1;
}
// UseWeapon (801395E4), every run, done at once: the record's creature's +0xF28 |= 0x80000000. The AI pad (aiaware.cpp,
// the same block of 80127FF8) then counts it engaged (weapon drawn) and, once the weapon is out, presses fire (0x40)
// and clears the bit: one use.
int a_use_weapon(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  if (Creature* c = creature_of(rec)) {
    c->f28 |= 0x80000000u;
    if (std::getenv("LSW_TRACE_USE_WEAPON"))  // (not in the original)
      std::fprintf(stderr, "[use weapon] creature %d (weapon %s)\n", c->index, c->ai.saber ? "out" : "away");
  }
  return 1;
}
// ApplyGravity (8013A35C), first run only: the record's creature's +0xF28 bit 0x20000000 (no gravity: 800E6638,
// creature.cpp gravity(), returns at once) cleared, then set again by any argument equal to "FALSE" (80007DA4):
// "ApplyGravity" turns gravity on, "ApplyGravity FALSE" off. (The inverse of flag_word's sense.)
int a_apply_gravity(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f28 &= ~0x20000000u;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "FALSE")) c->f28 |= 0x20000000u;
  if (std::getenv("LSW_TRACE_APPLY_GRAVITY"))  // (not in the original)
    std::fprintf(stderr, "[apply gravity] creature %d: gravity %s\n", c->index, (c->f28 & 0x20000000u) ? "off" : "on");
  return 1;
}
// IgnoreShoveSystem (8013A3F8): +0xF28 0x10000000 (a FALSE argument clears it again): the pushers (801031E0,
// pushers.cpp) leave the creature alone.
int a_ignore_shove_system(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_f28, 0x10000000u);
}
// CannotBeSeen (8013A494): +0xF28 0x8000000.
int a_cannot_be_seen(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_f28, 0x8000000u);
}
// PrefersPlayers (8013B734): +0xF28 0x40000000 (read by 80127FF8, aiaware.cpp: a player is chosen as target over a
// creature it already has, the nearer of two players).
int a_prefers_players(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_f28, 0x40000000u);
}
// SetDefensive (80137F84): +0xF24 0x20000000.
int a_set_defensive(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return flag_word(r, a, f, f_f24, 0x20000000u);
}
// CanShootOffScreen (8013B2C0): +0x105C bit 2; CanOpenDoors (8013B1FC): bit 0 (doors, 801070BC). Set first, then
// each argument: TRUE sets, FALSE clears.
int true_false_word(ScriptCtx* rec, const std::vector<std::string>& args, bool first, std::uint32_t bit) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f105c |= bit;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "TRUE")) c->f105c |= bit;
    else if (is_false(a)) c->f105c &= ~bit;
  }
  return 1;
}
int a_can_shoot_off_screen(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return true_false_word(r, a, f, 4u);
}
int a_can_open_doors(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return true_false_word(r, a, f, 1u);
}
// CanCollectCoins (8013B384): +0x105C bit 1 (mask 2), same rules. No load in main.dol reads the bit: a stored flag.
int a_can_collect_coins(float, AiSys*, ScriptCtx&, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return true_false_word(r, a, f, 2u);
}

// 8012D23C(aisys, name, ai_only): a live creature (+0x20C bit 31; with ai_only only those with +0x208 0x400) whose
// spawn record (with 0x400) or character file has the name; else (not ai_only) "player" = DAT_80409004,
// "player_2" = the other of the first two players, "Player<n>" = player slot n; else none.
Creature* creature_by_name(AiSys* s, const char* name, bool ai_only) {
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* t = CreatureAt(i);
    if (!t || !(t->f20c & 0x80000000u)) continue;
    if (ai_only && !(t->f208 & 0x400)) continue;
    if ((t->f208 & 0x400) && t->x346 != 0xFF && s && t->x346 < s->spawns.size() &&
        ieq(s->spawns[t->x346].name.c_str(), name))
      return t;
    if (t->chr && t->chr->file && ieq(t->chr->file, name)) return t;
  }
  if (ai_only) return nullptr;
  if (ieq(name, "player")) return s ? s->p1 : nullptr;
  if (ieq(name, "player_2")) return (s && s->p1 == g_players[0]) ? g_players[1] : g_players[0];
  for (int i = 0; i < 8; ++i) {
    if (!g_players[i]) continue;
    char b[16];
    std::snprintf(b, sizeof b, "Player%d", i);
    if (ieq(b, name)) return g_players[i];
  }
  return nullptr;
}

// "character=<name>" in the arguments: that creature (8012D23C(aisys, name, 0)).
const char* arg_after(const std::string& a, const char* key) {
  const char* p = istrstr(a.c_str(), key);
  return p ? p + std::strlen(key) : nullptr;
}

// AddPartDebris (80132C40), first run only: each argument by the first of these it contains (case-insensitive,
// anywhere in it): "name" -> the template named after the 5 characters "name=" (80074B88); "dx=" / "dy=" / "dz="
// -> an offset; "x=" / "y=" / "z=" -> the position's coordinate; "character=" -> the position = that creature's
// centre (+0x90, 8012D23C). Values by 80083958. With a template: started at position + offset for one throwing
// (80074D14(.., 1)). Only Grievous_A uses it (ROCK_FALL over the players, "y=4"). (The position starts as stack
// garbage in the original when nothing sets it; 0 here.)
int a_add_part_debris(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  int tmpl = -1;
  float pos[3] = {}, d[3] = {};
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if ((p = istrstr(t, "name")) != nullptr) tmpl = EmitterTemplateFind(p + 5);
    else if ((p = istrstr(t, "dx=")) != nullptr) d[0] = arg_value(rec, p + 3);
    else if ((p = istrstr(t, "dy=")) != nullptr) d[1] = arg_value(rec, p + 3);
    else if ((p = istrstr(t, "dz=")) != nullptr) d[2] = arg_value(rec, p + 3);
    else if ((p = istrstr(t, "x=")) != nullptr) pos[0] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "y=")) != nullptr) pos[1] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "z=")) != nullptr) pos[2] = arg_value(rec, p + 2);
    else if ((p = istrstr(t, "character=")) != nullptr) {
      if (const Creature* c = creature_by_name(s, p + 10, false)) pos[0] = c->mid[0], pos[1] = c->mid[1], pos[2] = c->mid[2];
    }
  }
  if (tmpl != -1) {
    pos[0] += d[0], pos[1] += d[1], pos[2] += d[2];  // 8000EDD4
    EmitterStartAt(tmpl, pos, 1);  // 80074D14
    if (std::getenv("LSW_TRACE_EMITTERS"))  // (not in the original)
      std::fprintf(stderr, "[emitter] AddPartDebris template %d at (%.2f %.2f %.2f)\n", tmpl, pos[0], pos[1], pos[2]);
  }
  return 1;
}

// KeepWeaponOut (8013B448): +0xF24 bit 0x10000000 = not FALSE; character= picks the creature.
// SetBoss (80138220), first run only: the record's creature (+0x50's first word) +0xF24 |= 2 (a boss: the level
// end tests 800BB3FC / 800C4614 look for it), then an argument "false" clears it again.
int a_set_boss(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f24 |= 2u;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "false")) c->f24 &= ~2u;
  return 1;
}

// SetDontMove (801389F0), first run only: +0xF28 bit 0x1000000 (the movement step leaves the creature in place,
// creature.cpp) on the record's creature, or the one "character=<name>" names (8012D23C, any creature). The original
// tests the FIRST argument for "FALSE" once per argument (*param_4, not the walking pointer), so FALSE counts only
// as the first argument.
int a_set_dont_move(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  std::uint32_t on = 1;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq("FALSE", args[0].c_str())) on = 0;
  }
  if (c) {
    c->f28 = (on << 24) | (c->f28 & ~0x1000000u);
    if (std::getenv("LSW_TRACE_DONT_MOVE"))
      std::fprintf(stderr, "[dont move] creature %d: %s\n", c->index, on ? "held" : "free");
  }
  return 1;
}

int a_keep_weapon_out(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  std::uint32_t on = 1;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "FALSE")) on = 0;
    else if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
  }
  if (c) c->f24 = (on << 28) | (c->f24 & ~0x10000000u);
  return 1;
}
// PlayCutScene (8013A934), first run only: the last argument holding "name" gives the minicut name 5 characters on
// ("name=<cut>"); found in the minicut table (8011E9F8), the minicut is asked for (8011E9C4: DAT_80409940 = it when the
// level has it, world +0x5EC). Done at once.
int a_play_cutscene(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  const char* name = nullptr;
  for (const std::string& a : args)
    if (const char* p = istrstr(a.c_str(), "name")) name = std::strlen(p) >= 5 ? p + 5 : "";  // (bare "name": past the end)
  if (!name) return 1;
  const int cut = MinicutFind(name);
  bool asked = false;
  if (cut != -1) asked = MinicutRequest(cut);
  if (std::getenv("LSW_TRACE_PLAY_CUTSCENE"))  // (not in the original)
    std::fprintf(stderr, "[play cutscene] \"%s\" -> minicut %d%s\n", name, cut, asked ? " asked for" : "");
  return 1;
}
// AnimTimeRandom (8013AD20): the record's creature's anim time set to a random point of its wanted anim (800955A8).
// Done at once, every run.
int a_anim_time_random(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  if (Creature* c = creature_of(rec)) {
    AnimStateRandomTime(c->anim, c->slot);
    if (std::getenv("LSW_TRACE_ANIM_TIME_RANDOM"))  // (not in the original)
      std::fprintf(stderr, "[anim time random] creature %d anim %d time %.2f\n", c->index, c->anim.want, c->anim.time);
  }
  return 1;
}
// DontSetStoppedFlag (80138BB0), first run only: the creature (the record's, or the last "character=<name>", 8012D23C;
// not found -> none) gets +0xF28 bit 0x400000 = 1, or 0 when an argument other than character= is met while the FIRST
// argument equals "FALSE" (80007DA4: the original compares argv[0], not the current one). No arguments sets it. Its
// reader is 800A76AC's resting test (the bit keeps +0x20C 0x20000000, "stopped", clear), which the port doesn't have:
// the port never sets the resting bit, so this changes nothing yet.
// The "<word> [character=<name>] [FALSE]" bit actions (80138BB0, 80138910, 80138738), first run only: the creature
// (the record's, or the last "character=<name>", 8012D23C; not found -> none) gets the bit = 1, or 0 when an argument
// other than character= equals "FALSE" (80007DA4). 80138BB0 / 80138910 compare argv[0] there, not the current argument
// (first_only). No arguments sets it.
template <typename F>
int char_flag(AiSys* s, ScriptCtx* rec, const std::vector<std::string>& args, bool first, F field, std::uint32_t bit,
              const char* trace_env, const char* trace_name, bool first_only = true) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  bool on = true;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq((first_only ? args[0] : a).c_str(), "FALSE")) on = false;
  }
  if (c) {
    std::uint32_t& f = field(*c);
    f = (f & ~bit) | (on ? bit : 0u);
  }
  if (std::getenv(trace_env))  // (not in the original)
    std::fprintf(stderr, "[%s] creature %d: bit = %d\n", trace_name, c ? c->index : -1, on ? 1 : 0);
  return 1;
}
int a_dont_set_stopped(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  return char_flag(s, rec, args, first, f_f28, 0x400000u, "LSW_TRACE_DONT_SET_STOPPED", "dont set stopped");
}
// SetAIOverrideControl (80138738): char_flag on +0x20C 0x800000, each argument compared with "FALSE". Read by the AI
// pad during a camera cut (aiaware.cpp, 80128E44: the pad keeps only 0x4000) and by the player's character-switch
// request (creature.cpp player_marker: none while set); also tested in 80102BE0 and 80136514.
int a_ai_override(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  return char_flag(s, rec, args, first, f_20c, 0x800000u, "LSW_TRACE_AI_OVERRIDE", "ai override control", false);
}
// Respawnable (801380BC), first run only: the record's creature's +0xF24 = (& ~0x80) | 0x100, then per argument
// "origin" (80007DA4, case-blind) sets 0x80 and "false" clears 0x100. Read at death (creature.cpp, the dead branch of
// 800D2AF0's loop): 0x100 skips the spawn record's placement limit (+0x89 / +0x8A by difficulty); then 0x80 = placed
// again from the spawn after a wait, else it stands up again where it fell.
int a_respawnable(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f24 = (c->f24 & ~0x80u) | 0x100u;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "origin")) c->f24 |= 0x80u;
    else if (ieq(a.c_str(), "false")) c->f24 &= ~0x100u;
  }
  if (std::getenv("LSW_TRACE_RESPAWNABLE"))  // (not in the original)
    std::fprintf(stderr, "[respawnable] creature %d: unlimited %d, origin %d\n", c->index, (c->f24 >> 8) & 1,
                 (c->f24 >> 7) & 1);
  return 1;
}
// SetShootOpponents (80138184), first run only: flag_word on +0xF24 0x1000000 (set; any argument "false" clears it).
// Read by the AI pad (aiaware.cpp, 80127FF8's block): with an opponent (+0x304) the creature counts as engaged and
// fires (0x40) when within 8 and facing it (15 / 45 / 75 degrees by distance). 800D0964 only keeps it across a reset.
int a_shoot_opponents(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  const int r = flag_word(rec, args, first, f_f24, 0x1000000u);
  if (std::getenv("LSW_TRACE_SHOOT_OPPONENTS"))  // (not in the original)
    if (Creature* c = creature_of(rec); c && first)
      std::fprintf(stderr, "[shoot opponents] creature %d: bit = %d\n", c->index, (c->f24 & 0x1000000u) ? 1 : 0);
  return r;
}
// SetIgnoreAntinodes (80138910): char_flag on +0x20C 0x4000. Its reader is 80088AAC (the antinodes' callbacks run on
// each creature with +0x20C & 0x1004000 clear), called from the crowd passes 80088CD8 / 8008911C (AIAntinodePass).
// (800A41D8 and 800D0964 only keep the bit across their resets.)
int a_ignore_antinodes(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  return char_flag(s, rec, args, first, f_20c, 0x4000u, "LSW_TRACE_IGNORE_ANTINODES", "ignore antinodes");
}
// CannotDropIn (8013BB74), first run only and only with arguments: the creature (the record's, or the last
// "character=<name>", 8012D23C) gets +0xF24 bit 2 (4) = an argument equal to "FALSE" (80007DA4, case ignored: 0 =
// equal); "tag_to=<name>" is looked up (8012D23C) and dropped. With no arguments nothing changes. Bit 4 (like
// SetTaggable's 8) keeps the player out of the drop-in / rejoin tests (creature.cpp: f24 & 0xC).
int a_cannot_drop_in(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  Creature* c = creature_of(rec);
  bool on = false;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "character=")) c = s ? creature_by_name(s, p + 10, false) : nullptr;
    else if (istrstr(a.c_str(), "tag_to=")) continue;
    else if (ieq(a.c_str(), "FALSE")) on = true;
  }
  if (c) c->f24 = (c->f24 & ~4u) | (on ? 4u : 0u);
  if (std::getenv("LSW_TRACE_CANNOT_DROP_IN"))  // (not in the original)
    std::fprintf(stderr, "[cannot drop in] creature %d: bit 4 = %d\n", c ? c->index : -1, on ? 1 : 0);
  return 1;
}
// CanAttack (8013BC84), first run only: the record's creature (+0x50's first word), or the last "character=<name>"
// (8012D23C, any creature; not found -> none), gets +0xF24 |= 0x800000. Any other argument is compared with "FALSE"
// (80007DA4) and the result dropped, so CanAttack FALSE sets the bit too. No code reads the bit in this build (a scan of
// every +0xF24 load for a test of 0x800000 finds none).
int a_can_attack(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  for (const std::string& a : args)
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
  if (c) c->f24 |= 0x800000u;
  if (std::getenv("LSW_TRACE_CAN_ATTACK"))  // (not in the original)
    std::fprintf(stderr, "[can attack] creature %d\n", c ? c->index : -1);
  return 1;
}
// SetForceBack (8013C0C4): on the first run, the Force push-back source = the creature (character= picks another,
// by 8012D23C; one not found sets nothing) with radius= (80083958; default 1.5, DAT_801AEBF4) -> 80103F70; any
// other argument equal to FALSE clears it instead (80103F64). Dooku_C's Dooku sets it after his jumps.
int a_set_force_back(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  float r = 1.5f;
  bool on = true;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (const char* v = arg_after(a, "radius=")) r = arg_value(rec, v);
    else if (ieq(a.c_str(), "FALSE")) on = false;
  }
  if (!on) CreatureClearForceBack();
  else if (c) CreatureSetForceBack(c, r);
  return 1;
}
// SnapWeaponOut (8013B520): out: AI +0x7B4 = 1, +0x6BC = 1.0 (DAT_801AEBEC), and with keep_out= (TRUE or not) +0xF24
// bit 0x10000000; FALSE: put away (+0x7B4 0, +0x6BC 0.0 (DAT_801AEBF0), the bit cleared).
int a_snap_weapon_out(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  int keep = -1;
  bool out = true;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (const char* k = arg_after(a, "keep_out=")) keep = ieq(k, "TRUE") ? 1 : 0;
    else if (ieq(a.c_str(), "FALSE")) out = false;
  }
  if (!c) return 1;
  if (out) {
    c->ai.saber = 1;
    c->ai.x6bc = 1.0f;
    if (keep == -1) return 1;
    c->f24 = (std::uint32_t(keep & 1) << 28) | (c->f24 & ~0x10000000u);
  } else {
    c->ai.saber = 0;
    c->ai.x6bc = 0.0f;
    c->f24 &= ~0x10000000u;
  }
  return 1;
}

// FormationMove (80139B70): its spawn group (record +0xF0 = creature +0x390) gets flag 0x10000000: modes 1 / 4
// then move the group as a formation (8008F45C, aimove.cpp).
int a_formation_move(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (c && c->group) c->group->flags |= 0x10000000u;
  return 1;
}

// BreakFormation (80139B48): its spawn group (record +0xF0 = creature +0x390) loses flag 0x10000000.
int a_break_formation(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (c && c->group) c->group->flags &= ~0x10000000u;
  return 1;
}

// SetFormationCommander (80139B98): the record's creature (**(r5 + 0x50)) with a spawn group (+0xF0 = creature +0x390)
// whose member number (+0xF4 = +0x394) is the last (group +0x07 count - 1), when the group has one column (+0x08) or
// count % columns == 1 (the odd one beyond full rows): +0x440 |= 0x40 (the formation move 8008BF14 places it in front,
// centred), then types 2 / 0x40 / 0x41 become 0x3F and 0x65 becomes 0x67 (800A41D8(c, new, old)) with the hit points
// (+0x1085 = +0x1084) the new character's info +0xC2. Other types keep theirs.
// 800952FC(char entry, name): the index of the entry's anim (list +0x10, 0x40 each) named so (case ignored); -1 none.
int char_anim_index(const CharEntry* e, const char* name) {
  if (e && e->anims)
    for (const CharAnim* r = e->anims; r->name; ++r)
      if (ieq(name, r->name)) return r->index;
  return -1;
}

// OverrideAnimation (80082C18), first frame only: each argument by the first it matches: "from=All" (whole, case
// ignored) -> from = the anim count (DAT_80408DF0 +0x0A: 0x60, any anim); containing "from=" -> from = the creature's
// anim named after it (800952FC on its character entry +0x64); containing "to=" -> to = likewise; anything else ->
// ctx +0x40 = the FIRST argument's value (80083958 inlined; the original reads argument 0 whatever i is). to -1 ->
// from -1. Record +0xA2 / +0xA4 (creature +0x342 / +0x344) = from / to: 800A76AC then turns a wanted anim (+0x4E)
// equal to from (or any with 0x60) into to. Done at once (1).
// SetTaggable (8013BA2C), first call only: the creature (the record's, or "character=<name>", 8012D23C) gets
// +0xF24 bit 3 (untaggable: the tag swaps 800EC9B8 skip it) = an argument "FALSE" (nustring_80007DA4, case ignored);
// any other argument (no "character=" / "tag_to=") leaves it clear. Made untaggable while a player (+0x20C
// 0x1000000): 800EC9B8 hands the role to "tag_to=<name>" (or the first fit); none: stays taggable. Then 800ABCC8.
int a_set_taggable(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  Creature* to = nullptr;
  bool untag = false;
  for (const std::string& a : args) {
    if (const char* p = istrstr(a.c_str(), "character=")) c = s ? creature_by_name(s, p + 10, false) : nullptr;
    else if (const char* q = istrstr(a.c_str(), "tag_to=")) to = s ? creature_by_name(s, q + 7, false) : nullptr;
    else if (ieq(a.c_str(), "FALSE")) untag = true;
  }
  if (!c) return 1;
  if (untag && (c->f20c & 0x1000000u)) {
    if (!CreatureTagSwap(*c, to)) untag = false;  // 800EC9B8
    CreaturesPadPlayers();                        // 800ABCC8
  }
  c->f24 = (c->f24 & ~8u) | (untag ? 8u : 0u);
  static const bool trace = std::getenv("LSW_TRACE_TAGGABLE") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[taggable] type %d untaggable %d player %d\n", int(c->type), int(untag), int((c->f20c >> 24) & 1));
  return 1;
}

int a_override_animation(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  int from = -1, to = -1;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "from=All")) from = kCharAnims;
    else if (const char* p = istrstr(a.c_str(), "from=")) from = char_anim_index(c->chr, p + 5);
    else if (const char* q = istrstr(a.c_str(), "to=")) to = char_anim_index(c->chr, q + 3);
    else ctx.x40 = arg_value(&ctx, args[0].c_str());
  }
  if (to == -1) from = -1;
  c->x342 = std::uint16_t(from);
  c->x344 = std::uint16_t(to);
  if (std::getenv("LSW_TRACE_OVERRIDE"))  // (not in the original)
  {
    std::printf("[override] creature %d (%s): from %d to %d,", c->index, c->chr && c->chr->file ? c->chr->file : "?", from, to);
    for (const std::string& a : args) std::printf(" '%s'", a.c_str());
    std::printf("\n");
  }
  return 1;
}

int a_set_formation_commander(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool) {
  Creature* c = creature_of(rec);
  if (!c || !c->group) return 1;
  const unsigned n = c->group->count, cols = c->group->cols;
  if (unsigned(c->x394) != n - 1u) return 1;
  // (divwu by 0 is undefined on the Gekko: a quotient of 0 is assumed (not in the original's terms).)
  if (cols != 1 && ((n - (cols ? n / cols : 0u) * cols) & 0xFFu) != 1u) return 1;
  c->x440 |= 0x40u;
  int to;
  if (c->type == 2 || c->type == 0x40 || c->type == 0x41) to = 0x3F;
  else if (c->type == 0x65) to = 0x67;
  else return 1;
  CreatureSetCharacter(*c, to, c->type);
  if (c->chr && c->chr->info()) c->x1085 = c->x1084 = std::int8_t(c->chr->info()->raw[0xC2]);
  if (std::getenv("LSW_TRACE_FORMATION"))  // (not in the original)
    std::fprintf(stderr, "[formation] commander: creature %d member %u of %u (cols %u) -> type 0x%X, hp %d\n",
                 c->index, unsigned(c->x394), n, cols, to, int(c->x1085));
  return 1;
}

// SetViewDistance (80081068) / SetHearDistance (80081554) / SetMaxViewHeight (800813B0) / SetMinViewHeight
// (8008120C): creature +0x234 / +0x238 / +0x23C / +0x240. Only for a creature on a path (record +0x10C and +0x110
// set). First the default: the spawn record's +0x98 / +0x9C / +0xA0 / +0xA4, or for a creature with no record 1.0
// (DAT_8019BEA8 / C0 / B8 / B0: the callbacks DAT_80408D3C / 40 / 44 / 48 that would override it are never set);
// then the first argument unless it is "default" (none: 0.0).
int view_word(AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first, int k) {
  Creature* c = creature_of(rec);
  if (!c || c->x3ac < 0 || c->x3b0 < 0 || !first) return 1;
  if (c->x346 == 0xFF || !s || c->x346 >= s->spawns.size()) c->x234[k] = 1.0f;
  else c->x234[k] = s->spawns[c->x346].x98[k];
  if (args.empty() || ieq(args[0].c_str(), "default")) return 1;
  c->x234[k] = arg_value(&ctx, args[0].c_str());
  return 1;
}
int a_view_distance(float, AiSys* s, ScriptCtx& x, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return view_word(s, x, r, a, f, 0);
}
int a_hear_distance(float, AiSys* s, ScriptCtx& x, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return view_word(s, x, r, a, f, 1);
}
int a_max_view_height(float, AiSys* s, ScriptCtx& x, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return view_word(s, x, r, a, f, 2);
}
int a_min_view_height(float, AiSys* s, ScriptCtx& x, ScriptCtx* r, const std::vector<std::string>& a, bool f) {
  return view_word(s, x, r, a, f, 3);
}

// SetSide (8012DC18): each argument (80007DA4 whole words) neutral (side 0), goodie / goody (-1), baddie / baddy (1);
// else "type" (80007CA8 substring) = type=<name>: DAT_80408D08 / D10 (8012CD50 / 8012CE4C, as CreateCreatures': the
// name's index in the area's character list -> its type; 0xFF skipped), up to 10; else character=<name> (8012D23C)
// picks the creature (default the record's). Side default neutral. Applying: +0x208 &= ~5, then |= 4 (neutral) / 1
// (baddie). With types: every creature in use (+0x20C 0x80080000) with +0x208 0x400 (AI) whose type (+0x1074) is
// listed gets it, and also +0xF00 = 0.0 (DAT_801AD0DC), +0xEFC = 0, +0x440 &= ~0x100000, +0x304 = 0 (character=
// ignored). Without: the one creature, +0x304 = 0, +0x440 &= ~0x100000.
int a_set_side(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  int side = 0;
  std::vector<int> types;
  for (const std::string& a : args) {
    if (ieq(a.c_str(), "neutral")) side = 0;
    else if (ieq(a.c_str(), "goodie") || ieq(a.c_str(), "goody")) side = -1;
    else if (ieq(a.c_str(), "baddie") || ieq(a.c_str(), "baddy")) side = 1;
    else if (const char* m = istrstr(a.c_str(), "type")) {
      const int idx = CharScriptIndex(m + 5);
      const int ty = idx == 0xFF ? 0xFF : CharScriptType(idx);
      if (idx != 0xFF && ty != 0xFF && types.size() < 10) types.push_back(ty);
    } else if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
  }
  static const bool trace = std::getenv("LSW_TRACE_SET_SIDE") != nullptr;
  if (!types.empty()) {
    const int n = CreatureCount();
    for (int i = 0; i < n; ++i) {
      Creature* k = CreatureAt(i);
      if (!k || (k->f20c & 0x80080000u) != 0x80080000u || !(k->f208 & 0x400)) continue;
      for (int t : types) {
        if (k->type != t) continue;
        k->f208 &= ~5u;
        if (side == 0) k->f208 |= 4;
        else if (side == 1) k->f208 |= 1;
        k->xf00 = 0.0f;  // DAT_801AD0DC
        k->xefc = nullptr;
        k->x440 &= ~0x100000u;
        k->x304 = nullptr;
        if (trace) std::printf("[set_side] creature %d type 0x%X -> side %d (f208 %08X)\n", i, t, side, k->f208);
        break;
      }
    }
    return 1;
  }
  if (!c) return 1;
  c->f208 &= ~5u;
  if (side == 0) c->f208 |= 4;
  else if (side == 1) c->f208 |= 1;
  c->x304 = nullptr;
  c->x440 &= ~0x100000u;
  if (trace) std::printf("[set_side] one creature type 0x%X -> side %d\n", int(c->type), side);
  return 1;
}

// type=<name> (80007CA8 "type", the name 5 on): DAT_80408D08 / D10 (8012CD50 / 8012CE4C: the name's index in the area's
// character list -> its type; 0xFF skipped), up to 10.
void add_type_arg(std::vector<int>& types, const char* m) {
  const int idx = CharScriptIndex(m + 5);
  const int ty = idx == 0xFF ? 0xFF : CharScriptType(idx);
  if (idx != 0xFF && ty != 0xFF && types.size() < 10) types.push_back(ty);
}
// With types: every creature in use (+0x20C 0x80080000) with +0x208 0x400 (AI) whose type (+0x1074) is listed.
template <typename F>
void for_listed_types(const std::vector<int>& types, F f) {
  const int n = CreatureCount();
  for (int i = 0; i < n; ++i) {
    Creature* k = CreatureAt(i);
    if (!k || (k->f20c & 0x80080000u) != 0x80080000u || !(k->f208 & 0x400)) continue;
    for (int t : types)
      if (k->type == t) f(*k);  // (once per matching entry, as the original's inner loop)
  }
}

// SetInvulnerable (801305D0), first run. Arguments (first match): type=<name> (up to 10 types), character=<name>
// (8012D23C; default the record's creature), FALSE (exact: off), still_do_take_hit_anim (exact). Applying to an AI
// creature (+0x208 0x400): on -> +0xF28 0x10, and 0x8000 = still_do_take_hit_anim; off -> 0x10 cleared. With types,
// every listed-type AI creature in use instead of the one.
int a_set_invulnerable(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  bool on = true;
  std::uint32_t anim = 0;
  std::vector<int> types;
  for (const std::string& a : args) {
    if (const char* m = istrstr(a.c_str(), "type")) add_type_arg(types, m);
    else if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq(a.c_str(), "FALSE")) on = false;
    else if (ieq(a.c_str(), "still_do_take_hit_anim")) anim = 1;
  }
  static const bool trace = std::getenv("LSW_TRACE_SET_INVULNERABLE") != nullptr;  // (not in the original)
  auto apply = [&](Creature& k) {
    if (on) k.f28 = (anim << 15) | (k.f28 & ~0x8000u) | 0x10;
    else k.f28 &= ~0x10u;
    if (trace) std::fprintf(stderr, "[set invulnerable] creature %d (type 0x%X): %s%s\n", k.index, int(k.type),
                            on ? "on" : "off", anim ? " (take-hit anim)" : "");
  };
  if (!types.empty()) {
    for_listed_types(types, apply);
    return 1;
  }
  if (c && (c->f208 & 0x400)) apply(*c);
  return 1;
}

// SetHitPoints (80139E14): +0x1085 (and +0x1084, the maximum, unless dont_set_max) = the value (80083958), or with
// "default" (or none) the character's (info +0xC2). character= picks the creature.
int a_set_hit_points(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  if (!c || !c->chr) return 1;
  std::uint32_t v = c->chr->info()->raw[0xC2];
  bool max = true;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq(a.c_str(), "dont_set_max")) max = false;
    else if (!ieq(a.c_str(), "default")) v = std::uint32_t(arg_value(rec, a.c_str()));
  }
  if (!c) return 1;
  if (max) c->x1084 = std::int8_t(v);
  c->x1085 = std::int8_t(v);
  return 1;
}

// SetVisibility (8013A530): the level scene's special name=<name> (80012D00, with the warning) drawn or not (FALSE).
int a_set_visibility(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  NuSpecial sp{};
  int vis = 1;
  LevelWorld* w = CurrentWorld();
  for (const std::string& a : args) {
    if (const char* n = istrstr(a.c_str(), "name")) {
      if (w && w->scene) NuSpecialFind(w->scene.get(), &sp, n + 5, 1);
    } else if (istrstr(a.c_str(), "FALSE")) {
      vis = 0;
    }
  }
  if (NuSpecialExists(&sp)) NuSpecialSetVisible(sp, vis);
  return 1;
}

// 8000C124(0): the integer random (Park-Miller over DAT_80407B48, its own seed).
std::uint32_t g_rand_i = 0;  // DAT_80407B48
std::uint32_t rand_int() {
  std::uint32_t& x = g_rand_i;
  const std::int32_t v = std::int32_t(x ^ 0x75BD924u);
  std::int32_t r = std::int32_t(std::uint32_t(v) * 0x41A7u + std::uint32_t(v / 0x1F31D) * 0x80000001u);
  if (r < 0) r += 0x7FFFFFFF;
  x = std::uint32_t(r) ^ 0x75BD924u;
  return x;
}

// The locator named by the arguments (SetLocator 80081E00 / SnapToLocator 8012E5DC): name=<base>, then indexed
// ("<base>_<n>" with the creature's +0x284 when set), personal ("<base>_<character file>"), random=<n> ("<base>_<r % n>"),
// else <base>; 8008F720 finds it by name (case-insensitive): -1 none.
int locator_by_name(AiSys* s, const char* name) {
  if (!s) return -1;
  for (std::size_t i = 0; i < s->locators.size(); ++i)
    if (ieq(s->locators[i].name.c_str(), name)) return int(i);
  return -1;
}
int named_locator(AiSys* s, const Creature* c, const char* base, bool personal, bool indexed, int random) {
  char b[80];
  if (indexed && c && c->player != -1) std::snprintf(b, sizeof b, "%s_%d", base, c->player);
  else if (personal && c && c->chr && c->chr->file) std::snprintf(b, sizeof b, "%s_%s", base, c->chr->file);
  else if (random == 0) std::snprintf(b, sizeof b, "%s", base);
  else std::snprintf(b, sizeof b, "%s_%d", base, int(rand_int() % std::uint32_t(random)));
  return locator_by_name(s, b);
}

// SetLocator (80081E00): for a creature on a path, record +0xFC (creature +0x39C) = the locator (cleared first; none
// named: left cleared).
int a_set_locator(float, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || c->x3ac < 0 || c->x3b0 < 0 || !first) return 1;
  c->x39c = -1;
  if (args.empty()) return 1;
  const char* base = nullptr;
  bool personal = false, indexed = false;
  int random = 0;
  for (const std::string& a : args) {
    if (const char* n = istrstr(a.c_str(), "name")) base = n + 5;
    else if (istrstr(a.c_str(), "personal")) personal = true;
    else if (istrstr(a.c_str(), "indexed")) indexed = true;
    else if (const char* r = istrstr(a.c_str(), "random")) random = int(arg_value(&ctx, std::strlen(r) >= 9 ? r + 9 : ""));
  }
  if (!base) return 1;
  c->x39c = named_locator(s, c, base, personal, indexed, random);
  return 1;
}

// SetDoomedEscapeLocator (8012EE28), first run only, with arguments: the record's creature, or "character=<name>"
// (8012D23C(aisys, name, 0)). Arguments by 80007CA8, first match: "character=", "name" (the base, 5 on), "personal",
// "indexed", "take_damage", "random" (80083958 from 9 on). The creature's +0xF38 = 0 and +0xF28 0x10000 cleared; with
// a name, +0xF38 = the locator named as SetLocator does (8008F720; "<base>_<n>" by +0x284, "<base>_<character file>",
// "<base>_<rand % n>" (8000C124), else <base>), and when found +0xF28 0x10000 = take_damage. An AI falling into a
// hazard jumps there instead of dying (creature.cpp hazards). Returns 1.
int a_set_doomed_escape(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  if (args.empty()) return 1;
  const char* base = nullptr;
  bool personal = false, indexed = false, hurt = false;
  int random = 0;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if ((p = istrstr(t, "character="))) c = s ? creature_by_name(s, p + 10, false) : nullptr;
    else if ((p = istrstr(t, "name"))) base = p + 5;
    else if (istrstr(t, "personal")) personal = true;
    else if (istrstr(t, "indexed")) indexed = true;
    else if (istrstr(t, "take_damage")) hurt = true;
    else if ((p = istrstr(t, "random"))) random = int(arg_value(rec, std::strlen(p) >= 9 ? p + 9 : ""));
  }
  if (!c) return 1;
  c->xf38 = -1;
  c->f28 &= ~0x10000u;
  if (!base) return 1;
  c->xf38 = named_locator(s, c, base, personal, indexed, random);
  if (c->xf38 != -1) c->f28 |= hurt ? 0x10000u : 0u;
  static const bool trace = std::getenv("LSW_TRACE_DOOMED") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[doomed] SetDoomedEscapeLocator type 0x%X: %s -> %d%s\n", c->type, base, c->xf38,
                 hurt ? " take_damage" : "");
  return 1;
}

// Kill (80138500), first run only: the record's creature, or "character=<name>" (80007CA8, 8012D23C(aisys, name, 0));
// "respawn" / "respawn_at_origin" (80007DA4) -> +0xF24 bit 0x100 (both) and 0x80 (at origin); then 800D3054(c, 5)
// (no effects, dead 3). Returns 1.
int a_kill(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  bool respawn = false, origin = false;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq(a.c_str(), "respawn")) respawn = true;
    else if (ieq(a.c_str(), "respawn_at_origin")) respawn = origin = true;
  }
  if (!c) return 1;
  c->f24 = (c->f24 & 0xFFFFFE7Fu) | (respawn ? 0x100u : 0u) | (origin ? 0x80u : 0u);
  CreatureKill(*c, 5);  // 800D3054
  return 1;
}

// SetRespawnLocator (801382BC), first run only, for a record with a creature: record +0x164 (creature +0x404, the
// locator the next respawn places it at, creature.cpp) = record +0xFC (creature +0x39C, its current locator); then
// every "locator=<name>" argument found (8008F720) is listed (up to 0x20) and, with any, one is picked by
// 8000C124 % count.
int a_set_respawn_locator(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->x404 = c->x39c;
  int list[0x20];
  int n = 0;
  for (const std::string& a : args) {
    const char* p = istrstr(a.c_str(), "locator=");
    if (!p || n >= 0x20) continue;
    const int l = locator_by_name(s, p + 8);
    if (l >= 0) list[n++] = l;
  }
  if (n != 0) c->x404 = list[std::int32_t(rand_int()) % n];
  if (std::getenv("LSW_TRACE_RESPAWN_LOCATOR"))  // (not in the original)
    std::fprintf(stderr, "[respawn locator] creature %d: %d of %d listed -> locator %d (%s)\n", c->index, n,
                 int(args.size()), c->x404,
                 s && c->x404 >= 0 && c->x404 < int(s->locators.size()) ? s->locators[std::size_t(c->x404)].name.c_str() : "-");
  return 1;
}
// SetCounterLocator (80139278), on Map_E (level 0x7B) only: an argument "Dexter" picks Dexter's side; the record's
// creature +0x39C = 800C72D4 (level_cbs.cpp). SetTableLocator (80139324): +0x39C = 800C71AC. CallDexter (80139388):
// 800C749C. All three return 1.
int a_set_counter_locator(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (CurrentLevelId() != 0x7B || !first || !c) return 1;
  bool dexter = false;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "Dexter")) dexter = true;  // 80007DA4
  c->x39c = DinerCounterLocator(dexter);
  return 1;
}
int a_set_table_locator(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  Creature* c = creature_of(rec);
  if (CurrentLevelId() != 0x7B || !first || !c) return 1;
  c->x39c = DinerTableLocator();
  return 1;
}
int a_call_dexter(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  Creature* c = creature_of(rec);
  if (CurrentLevelId() == 0x7B && first && c) DinerServe(*c);
  return 1;
}

// SnapToLocator (8012E5DC): the creature (character= picks another) moved to the named locator, or its own (+0x39C):
// position (also +0xA8 / +0x90 / +0x9C / +0x1C4), facing (+0x27E / +0x1066 / +0x1068 = the locator's +0x1E), path and
// link (+0x3AC..+0x3C0 = the locator's +0x20..+0x34), velocity 0; the floor probed (800A34B0) and, without
// dont_check_terrain, 800ABA9C(c, 0).
int a_snap_to_locator(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  const char* base = nullptr;
  bool personal = false, indexed = false, terrain = true;
  int random = 0;
  for (const std::string& a : args) {
    if (const char* n = istrstr(a.c_str(), "name")) base = n + 5;
    else if (istrstr(a.c_str(), "personal")) personal = true;
    else if (istrstr(a.c_str(), "indexed")) indexed = true;
    else if (const char* r = istrstr(a.c_str(), "random")) random = int(arg_value(rec, std::strlen(r) >= 9 ? r + 9 : ""));
    else if (const char* n2 = arg_after(a, "character=")) c = creature_by_name(s, n2, false);
    else if (istrstr(a.c_str(), "dont_check_terrain")) terrain = false;
  }
  if (!c) c = creature_of(rec);
  if (!c || !s) return 1;
  const int li = base ? named_locator(s, c, base, personal, indexed, random) : c->x39c;
  if (li < 0 || std::size_t(li) >= s->locators.size()) return 1;
  const AiLocator& l = s->locators[std::size_t(li)];
  std::memcpy(c->pos, l.pos, sizeof c->pos);
  const std::uint16_t ang = std::uint16_t(l.angle);
  c->ry = ang;
  c->yaw = c->yaw_want = ang;
  c->x3ac = l.path;
  c->x3b0 = l.link;
  c->x3b4 = l.x28;
  c->x3b8 = 0;  // (locator +0x2C: never written; the level buffer is cleared by 800CAC5C. Part 484: was kept, so a
                //  creature snapped off a link kept +0x3B8 0x8000 and fell through the floor, no floor query)
  c->x3bc = l.x30;
  c->x3c0 = l.x34;
  std::memcpy(c->mid, c->pos, sizeof c->mid);
  std::memcpy(c->x1c4, c->pos, sizeof c->x1c4);
  c->vel[0] = c->vel[1] = c->vel[2] = 0.0f;  // DAT_801D5964
  CreatureFloorProbe(*c);
  if (terrain) CreatureSnapToFloor(*c, 0);
  if (trace()) std::fprintf(stderr, "[script] %d snapped to locator %s\n", c->index, l.name.c_str());
  return 1;
}

// SnapToOrigin (8012F3AC), first run only: the record's creature, or "character=" (8012D23C, 10 on), back to its spawn
// record's place (aisys +0x14 + creature +0x346 x 0xA8) when it was spawned by the AI (+0x208 0x400): position (+0x30;
// also +0xA8 / +0x90 / +0x9C / +0x1DC / +0x1C4, DAT_803E04C4 scratch), facing (+0x27E / +0x1066 / +0x1068 = the record's
// +0x3E half), +0x3B8 bit 0x8000 cleared, velocity 0 (DAT_801D5964); the floor probed (800A34B0) and, without
// "dont_check_terrain", 800ABA9C(c, 0). Path / link are left alone (unlike SnapToLocator). Returns 1.
int a_snap_to_origin(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  bool terrain = true;
  for (const std::string& a : args) {
    if (const char* n = istrstr(a.c_str(), "character")) c = s ? creature_by_name(s, n + 10, false) : nullptr;
    else if (istrstr(a.c_str(), "dont_check_terrain")) terrain = false;
  }
  if (!c || !(c->f208 & 0x400u) || !s) return 1;
  if (c->x346 == 0xFF || std::size_t(c->x346) >= s->spawns.size()) return 1;  // (the original reads past the table)
  const AiSpawn& r = s->spawns[c->x346];
  std::memcpy(c->pos, r.pos, sizeof c->pos);
  const std::uint16_t ang = std::uint16_t(r.angle);
  c->ry = ang;
  c->yaw = c->yaw_want = ang;
  c->x3b8 &= ~0x8000u;
  std::memcpy(c->mid, c->pos, sizeof c->mid);
  std::memcpy(c->x1c4, c->pos, sizeof c->x1c4);
  c->vel[0] = c->vel[1] = c->vel[2] = 0.0f;  // DAT_801D5964
  CreatureFloorProbe(*c);
  if (terrain) CreatureSnapToFloor(*c, 0);
  if (trace() || std::getenv("LSW_TRACE_SNAP_TO_ORIGIN"))
    std::fprintf(stderr, "[script] %d snapped to origin %s (%.2f %.2f %.2f) yaw %04X%s\n", c->index,
                 r.name.c_str(), r.pos[0], r.pos[1], r.pos[2], unsigned(ang), terrain ? "" : " (no terrain)");
  return 1;
}

// BigJumpToLocator (8012E9AC): first run, record +0xB4 (creature +0x354) = +0xFC (+0x39C), then by the arguments
// (the first of "name" (+5), "personal", "indexed", "random" (+9), "jump_factor=" (+0xC, below 0: 0; default 1) each
// contains) the named locator ("%s_%d" with the player number / "%s_%s" with the character's name / "%s_%d" random /
// the name, 8008F720); with a locator the big jump to it (800EF8F4(factor, c, locator +0x10, 0)) and the creature's
// path (+0x3AC.. = the locator's +0x20..+0x34, +0x3C4 = its position). Done when the creature is out of state 0x24.
int a_big_jump_to_locator(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    c->x354 = c->x39c;
    const char* base = nullptr;
    bool personal = false, indexed = false;
    int random = 0;
    float factor = 1.0f;  // DAT_801AD1D8
    for (const std::string& a : args) {
      if (const char* n = istrstr(a.c_str(), "name")) base = n + 5;
      else if (istrstr(a.c_str(), "personal")) personal = true;
      else if (istrstr(a.c_str(), "indexed")) indexed = true;
      else if (const char* r = istrstr(a.c_str(), "random")) random = int(arg_value(rec, std::strlen(r) >= 9 ? r + 9 : ""));
      else if (const char* j = istrstr(a.c_str(), "jump_factor=")) {
        factor = arg_value(rec, j + 12);
        if (factor < 0.0f) factor = 0.0f;  // DAT_801AD1DC
      }
    }
    if (base && s) c->x354 = named_locator(s, c, base, personal, indexed, random);
    if (s && 0 <= c->x354 && std::size_t(c->x354) < s->locators.size()) {
      const AiLocator& l = s->locators[std::size_t(c->x354)];
      CreatureBigJump(*c, factor, l.pos, 0);
      c->x3ac = l.path;
      c->x3b0 = l.link;
      c->x3b4 = l.x28;
      c->x3b8 = 0;  // (locator +0x2C: never written)
      c->x3bc = l.x30;
      c->x3c0 = l.x34;
      std::memcpy(c->x3c4, l.pos, sizeof c->x3c4);
      if (trace()) std::fprintf(stderr, "[script] %d big jump to locator %s\n", c->index, l.name.c_str());
    }
  }
  return c->ai.state != 0x24;
}

// BigJump (8012EC80): first run, by the arguments ("tgt_character=" (+0xE, 8012D23C), "slam" (exact) = the landing
// blast, else "jump_factor=" (+0xC, below 0: 0; default 1)) the big jump to the character's +0x1C4 (800EF8F4) and its
// path (+0x3AC..+0x3CC copied). Done when out of state 0x24.
int a_big_jump(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    Creature* t = nullptr;
    unsigned slam = 0;
    float factor = 1.0f;  // DAT_801AD1F8
    for (const std::string& a : args) {
      if (const char* n = istrstr(a.c_str(), "tgt_character=")) t = creature_by_name(s, n + 14, false);
      else if (ieq(a.c_str(), "slam")) slam = 1;  // (80007DA4)
      else if (const char* j = istrstr(a.c_str(), "jump_factor=")) {
        factor = arg_value(rec, j + 12);
        if (factor < 0.0f) factor = 0.0f;  // DAT_801AD1FC
      }
    }
    if (t) {
      CreatureBigJump(*c, factor, t->x1c4, slam);
      c->x3ac = t->x3ac, c->x3b0 = t->x3b0, c->x3b4 = t->x3b4, c->x3b8 = t->x3b8;
      c->x3bc = t->x3bc, c->x3c0 = t->x3c0;
      std::memcpy(c->x3c4, t->x3c4, sizeof c->x3c4);
      if (trace()) std::fprintf(stderr, "[script] %d big jump to creature %d%s\n", c->index, t->index, slam ? " (slam)" : "");
    }
  }
  return c->ai.state != 0x24;
}

// DAT_80408D2C = 8012D0A4 (set by 8012A5D0 through 8008F444): the movement words read by every move action first:
// RUN -> record +0xB0 (creature +0x350) = 0, WALK -> 1, TIPTOE -> 2 (exact, case-insensitive); 1 = consumed.
bool speed_word(const char* a, Creature* c) {
  std::uint8_t v;
  if (ieq(a, "RUN")) v = 0;
  else if (ieq(a, "WALK")) v = 1;
  else if (ieq(a, "TIPTOE")) v = 2;
  else return false;
  if (c) c->x350 = v;
  return true;
}

// +0xC0 (creature +0x360) = (0, 0, 1) turned by the angle (8000C8BC) + the point: faced on arrival.
void ahead_point(Creature& c, const float* pos, std::int32_t angle) {
  const float sn = NuSin(std::uint32_t(angle)), cs = NuCos(std::uint32_t(angle));
  c.x360[0] = sn + pos[0];
  c.x360[1] = pos[1];
  c.x360[2] = cs + pos[2];
}

AiPathRef locator_ref(const AiLocator& l) {
  AiPathRef r;
  r.path = l.path, r.link = l.link, r.x28 = l.x28, r.x30 = l.x30, r.x34 = l.x34;  // (+0x2C: never written, 0)
  return r;
}
AiPathRef spawn_ref(const AiSpawn& sp) {
  AiPathRef r;  // (+0x4C..+0x54: never written by the loader, 0)
  r.path = sp.path, r.link = sp.link, r.x28 = std::uint32_t(std::uint8_t(sp.x48));
  return r;
}

// GoToLocator (800820DC): walk to a locator (record +0xB4, creature +0x354; the record's own +0x39C unless named).
// Tokens: RUN / WALK / TIPTOE (8012D0A4), "name" <base> or "teleport" <base> (the next token, with the personal /
// indexed / random flags seen so far; teleport puts the creature there and ends), personal, indexed, random=,
// waittime= (the wait on arrival: ctx +0x40), mintime= / maxtime= (else a random wait between them, 0.01 without),
// on_ground, xz_rangecheck; any other token = the arrival radius (+0x134). Done when within radius + 0.1 (x / z
// only with xz_rangecheck; grounded with on_ground) and the wait has run out; +0x19C = +0xC0 to face meanwhile.
int a_goto_locator(float dt, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                   bool first) {
  Creature* c = creature_of(rec);
  if (!c || !s || c->x3ac < 0 || c->x3b0 < 0) return 1;
  const AiLocator* loc = nullptr;
  if (first) {
    c->x354 = c->x39c;
    bool personal = false, indexed = false;
    int random = 0;
    float lo = 0.0f, hi = 0.0f;
    for (std::size_t i = 0; i < args.size(); ++i) {
      const char* a = args[i].c_str();
      if (speed_word(a, c)) continue;
      const bool tele = istrstr(a, "teleport") != nullptr;
      if (istrstr(a, "name") || tele) {
        if (i + 1 < args.size()) {
          c->x354 = named_locator(s, c, args[i + 1].c_str(), personal, indexed, random);
          ++i;
        }
        if (tele) {
          if (c->x354 >= 0 && std::size_t(c->x354) < s->locators.size()) {
            std::memcpy(c->pos, s->locators[std::size_t(c->x354)].pos, sizeof c->pos);
            return 1;
          }
        }
      } else if (istrstr(a, "personal")) {
        personal = true;
      } else if (istrstr(a, "indexed")) {
        indexed = true;
      } else if (const char* r = istrstr(a, "random")) {
        random = int(arg_value(rec, std::strlen(r) >= 9 ? r + 9 : ""));
      } else if (const char* w = istrstr(a, "waittime")) {
        ctx.x40 = arg_value(rec, std::strlen(w) >= 9 ? w + 9 : "");
      } else if (const char* m = istrstr(a, "mintime")) {
        lo = arg_value(rec, std::strlen(m) >= 8 ? m + 8 : "");
      } else if (const char* m2 = istrstr(a, "maxtime")) {
        hi = arg_value(rec, std::strlen(m2) >= 8 ? m2 + 8 : "");
      } else if (ieq(a, "on_ground")) {
        c->x352 = 1;
      } else if (ieq(a, "xz_rangecheck")) {
        c->x353 = 1;
      } else {
        c->x3d4 = arg_value(rec, a);
      }
    }
    if (ctx.x40 == 0.0f) ctx.x40 = (lo == 0.0f || hi == 0.0f) ? 0.01f : rand01() * (hi - lo) + lo;  // DAT_8019BF5C
    if (c->x354 >= 0 && std::size_t(c->x354) < s->locators.size()) {
      loc = &s->locators[std::size_t(c->x354)];
      const AiPathRef ref = locator_ref(*loc);
      AISetDestination(0.0f, c->x3d4, *c, loc->pos, &ref, 1);
      ahead_point(*c, loc->pos, loc->angle);
      return 0;
    }
    // No locator (+0xB4 0, e.g. Kamino_A's "broken_pole": the level has BROKENPOLE): done at once, both here and on
    // later runs (800820DC falls through to its final return 1).
    if (trace()) std::fprintf(stderr, "[script] %d GoToLocator: no locator: done\n", c->index);
    return 1;
  }
  if (c->x354 < 0 || std::size_t(c->x354) >= s->locators.size()) return 1;
  loc = &s->locators[std::size_t(c->x354)];
  const AiPathRef ref = locator_ref(*loc);
  AISetDestination(0.0f, c->x3d4, *c, loc->pos, &ref, 1);
  if (c->x352 && !c->grounded) return 0;
  const float dx = c->x3a0[0] - loc->pos[0], dy = c->x3a0[1] - loc->pos[1], dz = c->x3a0[2] - loc->pos[2];
  const float d2 = c->x353 ? dx * dx + dz * dz : dx * dx + dy * dy + dz * dz;  // 8000CDFC / 8000CD08
  const float r = c->x3d4 + 0.1f;  // DAT_80408CFC
  if (r * r <= d2) return 0;
  c->x43c = c->x360;
  if (ctx.x40 <= 0.0f) return 1;
  ctx.x40 -= dt;
  if (ctx.x40 < 0.0f) ctx.x40 = 0.0f;
  return 0;
}

// GoToOrigin (80081B7C): walk back to the spawn record's place (+0x208 0x400: a spawn record's creature), radius 0.2
// or the arguments' values; done within it (x / z), facing 1 ahead of the record's angle.
int a_goto_origin(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !s || c->x3ac < 0 || c->x3b0 < 0 || !(c->f208 & 0x400u) || c->x346 == 0xFF ||
      c->x346 >= s->spawns.size())
    return 1;
  const AiSpawn& sp = s->spawns[c->x346];
  const AiPathRef ref = spawn_ref(sp);
  if (first) {
    c->x3d4 = 0.2f;  // DAT_8019BEE0
    for (const std::string& a : args)
      if (!speed_word(a.c_str(), c)) c->x3d4 = arg_value(rec, a.c_str());
    AISetDestination(0.0f, c->x3d4, *c, sp.pos, &ref, 1);
    ahead_point(*c, sp.pos, sp.angle);
    return 0;
  }
  AISetDestination(0.0f, c->x3d4, *c, sp.pos, &ref, 1);
  const float dx = c->x3a0[0] - sp.pos[0], dz = c->x3a0[2] - sp.pos[2];
  if (dx * dx + dz * dz < c->x3d4 * c->x3d4) {
    c->x43c = c->x360;
    return 1;
  }
  return 0;
}

// GoToLevelPath (8013417C): onto the level's current path (aisys +0xC's +8, 8008F294 sets it). No creature: done.
// First run: with the AI record, a path (+0x10C) and a link (+0x110): done at once, after (unless already on that
// path) 8008F57C(rec, the current path) and 8008A04C(aisys, c, rec, 0xFF, 1) (the link it is on); without them, not
// done. Later runs walk to record +0xB4 (a path node: +4 position, +0x14 radius): within the radius (8000CDFC) the
// path ref (+0x10C, 0x18 bytes) is cleared, 8008F57C(rec, the current path), with the node's +0x2B bit 1 8008B204 on
// its link (+0x2C), done; else 8008F45C(DAT_801AD818, +0x134, rec, node +4, rec +0xCC, 1). +0xB4 is cleared at every
// action's start and only other actions set it (GoToLocator, UseForce, GoToOriginalPath), so here it is always null:
// a creature with no path / link never finishes this action.
int a_goto_level_path(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (!first) return 0;  // (record +0xB4 is null here: see above)
  if (!s || c->x3ac < 0 || c->x3b0 < 0) return 0;
  if (c->x3ac == s->cur_path) return 1;
  if (trace())
    std::fprintf(stderr, "[script] %d GoToLevelPath: path %d -> %d\n", c->index, c->x3ac, s->cur_path);
  AIRecSetPath(*c, s->cur_path);        // 8008F57C
  AITrackLinks(*s, *c, 0xFF, 1);        // 8008A04C
  return 1;
}

// SetLevelPath (8013A9BC; part 487), first run with a path set (aisys +0xC): the name after the last argument holding
// "name" (+5: "name=<path>"), else none. 8008F294(aisys, name): the path of that name (80007DA4, case ignored; none
// named: the first) becomes current (+0xC's +8) when it is found and not current already. Then each player (801D5338,
// 8) in use (+0x20C bit 31) is put on it: 8008F57C(+0x2A0, the current path), 8008A04C(aisys, c, +0x2A0, 0xFF,
// +0x285). 1.
int a_set_level_path(float, AiSys* s, ScriptCtx&, ScriptCtx*, const std::vector<std::string>& args, bool first) {
  if (!first || !s || s->paths.empty()) return 1;
  const char* name = nullptr;
  for (const std::string& a : args)
    if (const char* p = istrstr(a.c_str(), "name")) name = p + 5;
  int path = -1;
  if (!name) {
    path = 0;
  } else {
    for (std::size_t i = 0; i < s->paths.size(); ++i)
      if (ieq(s->paths[i].name.c_str(), name)) {
        path = int(i);
        break;
      }
  }
  if (trace()) std::fprintf(stderr, "[script] SetLevelPath %s: path %d (current %d)\n", name ? name : "-", path, s->cur_path);
  if (path < 0 || path == s->cur_path) return 1;  // (8008F294 returned 0)
  s->cur_path = path;
  for (Creature* c : g_players)
    if (c && (c->f20c & 0x80000000u)) {
      AIRecSetPath(*c, s->cur_path);                // 8008F57C
      AITrackLinks(*s, *c, 0xFF, int(c->grounded));  // 8008A04C
      if (trace()) std::fprintf(stderr, "[script]   player %d (type 0x%X): path %d link %d\n", c->index, int(c->type), c->x3ac, c->x3b0);
    }
  return 1;
}

// A path ref from a record's +0x10C (path, link, direction, flags, along, across), as FollowPlayer passes it.
AiPathRef record_ref(const Creature& p) {
  AiPathRef r;
  r.path = p.x3ac, r.link = p.x3b0, r.x28 = p.x3b4;
  std::memcpy(&r.x2c, &p.x3b8, sizeof r.x2c);
  r.x30 = p.x3bc, r.x34 = p.x3c0;
  return r;
}

// BoulderSection (800C5D68, Kashyyyk_D's own word; part 488). First run: record +0xB8 (boulder_range=) and +0xBC
// (attack_time=, never read) = 1.0 (DAT_801A2CD4); "boulder_range=" / "attack_time=" set them, any other argument is the
// radius (+0x134 = creature +0x3D4; 80083958 on the context). Every run, in free play (DAT_804091F8): a character with
// none of the abilities 8 / 0xC (both not for type 0x4A) / 0x80 (its entry +0x64's +4) counts the context's +0x40 down
// by DAT_80408E9C; below 0.0 it is 0.5 (DAT_801A2CDC) and the pad presses 0x100; such a character never presses 0x40.
// Then +0xF24 |= 0x10000000 and the nearest of Kashyyyk_D's 3 balls (803ED320: their parts' +0x30) within +0xB8 of the
// creature's centre (+0x90; 8000CD08 squared): none -> 8008F45C(the lead player's +0x9C, +0x134, rec, its +0x124, its
// +0x10C, 1) (FollowPlayer's move); else +0x19C (creature +0x43C) = the ball, and the pad presses 0x40. Never done (0).
int a_boulder_section(float, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    rec->xb8 = rec->xbc = 1.0f;
    for (const std::string& a : args) {
      if (const char* r = istrstr(a.c_str(), "boulder_range=")) rec->xb8 = arg_value(rec, r + 14);
      else if (const char* t = istrstr(a.c_str(), "attack_time=")) rec->xbc = arg_value(rec, t + 12);
      else c->x3d4 = arg_value(&ctx, a.c_str());
    }
  }
  bool press = true;
  if (GameFreePlay()) {
    const std::uint32_t f = c->chr ? c->chr->flags() : 0u;
    const bool a8 = (f & 8u) == 8u && c->type != 0x4A;      // (801D63A4)
    const bool ac = (f & 0xCu) == 0xCu && c->type != 0x4A;  // (801D63A8)
    const bool a80 = (f & 0x80u) == 0x80u;                  // (801D63AC)
    if (!a8 && !ac && !a80) {
      press = false;
      ctx.x40 -= g_frame_dt;  // DAT_80408E9C
      if (ctx.x40 < 0.0f) {
        ctx.x40 = 0.5f;
        if (c->ai.pad) c->ai.pad->pressed |= 0x100u;
      }
    }
  }
  c->f24 |= 0x10000000u;
  const Part* ball = nullptr;
  float best = rec->xb8 * rec->xb8;
  for (int i = 0; i < 3; ++i)
    if (const Part* b = KashyyykDBallPart(i)) {
      const float dx = c->mid[0] - b->m[3][0], dy = c->mid[1] - b->m[3][1], dz = c->mid[2] - b->m[3][2];
      const float d = dx * dx + dy * dy + dz * dz;  // 8000CD08
      if (d < best) ball = b, best = d;
    }
  if (!ball) {
    if (s && s->p1) {
      const Creature* p = s->p1;  // (aisys +0x1380's record)
      const AiPathRef ref = record_ref(*p);
      AISetDestination(p->x33c, c->x3d4, *c, p->x3c4, &ref, 1);  // 8008F45C
    }
  } else {
    c->x43c = ball->m[3];
    if (press && c->ai.pad) c->ai.pad->pressed |= 0x40u;
  }
  return 0;
}

// FollowPlayer: the game list's 8013C4F4 (it shadows the system's 8007FF9C, the same less the player test). Needs
// aisys +0x1380 (the lead player's record). Tokens: RUN / WALK / TIPTOE (8012D0A4), else the radius (+0x134).
// Every frame: the destination = the lead player's nearest path point (+0x124) with its path ref (+0x10C), its step
// (+0x9C) as the distance, mode 1. The game version uses radius 0.01 (DAT_801AEC08) for a player creature (+0x284 !=
// -1) while DAT_804099B0 > 0 (the rejoin timer, 8013C5B0).
int follow_player(AiSys* s, ScriptCtx* rec, const std::vector<std::string>& args, bool first, bool game) {
  Creature* c = creature_of(rec);
  if (!c || !s || !s->p1) return 1;
  if (first)
    for (const std::string& a : args)
      if (!speed_word(a.c_str(), c)) c->x3d4 = arg_value(rec, a.c_str());
  const Creature& p = *s->p1;
  const AiPathRef ref = record_ref(p);
  float radius = c->x3d4;
  const float swap_timer = g_rejoin_t;  // DAT_804099B0
  if (game && c->player != -1 && 0.0f < swap_timer) radius = 0.01f;
  AISetDestination(p.x33c, radius, *c, p.x3c4, &ref, 1);
  return 0;
}
int a_follow_player_g(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  return follow_player(s, rec, args, first, true);
}
int a_follow_player(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  return follow_player(s, rec, args, first, false);
}

// FollowPath (80085628): wander along the path (mode 4, 8008E650: a random link at each node). On a path and link
// only; the first frame clears the chosen link (+0x13C) and reads RUN / WALK / TIPTOE (other tokens are ignored).
// Never done.
int a_follow_path(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !s) return 1;
  if (c->x3ac >= 0 && c->x3b0 >= 0) {
    if (first) {
      c->x3dc = -1;
      for (const std::string& a : args) speed_word(a.c_str(), c);
    }
    AISetDestination(0.0f, c->x3d4, *c, nullptr, nullptr, 4);  // DAT_8019C68C
  }
  return 0;
}

// The game list's DontPush (80130820; it shadows the system's 80085294), first run: +0x20C bit 30 = not FALSE (exact);
// character= picks the creature; type=<name> (as SetInvulnerable, up to 10) sets it on every listed-type AI creature
// in use instead. (Without types the original writes the one creature without a null test.)
int a_dont_push_g(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  std::uint32_t on = 1;
  std::vector<int> types;
  for (const std::string& a : args) {
    if (const char* m = istrstr(a.c_str(), "type")) add_type_arg(types, m);
    else if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (ieq(a.c_str(), "FALSE")) on = 0;
  }
  auto apply = [&](Creature& k) { k.f20c = (on << 30) | (k.f20c & ~0x40000000u); };
  if (!types.empty()) {
    static const bool trace = std::getenv("LSW_TRACE_SET_INVULNERABLE") != nullptr;  // (not in the original)
    for_listed_types(types, [&](Creature& k) {
      apply(k);
      if (trace) std::fprintf(stderr, "[dont push] creature %d (type 0x%X): %u\n", k.index, int(k.type), on);
    });
    return 1;
  }
  if (c) apply(*c);
  return 1;
}

// The game list's SetLocator (8012E2F4; shadows the system's 80081E00, which only works on a path): +0x39C = the
// locator named name=<base> with personal / indexed (exact words), random=<n> (80083958) or nearest: "<base>_0",
// "<base>_1".. while they exist, the closest (8000CD08, below FLT_MAX) to record +0x100 (creature +0x3A0, the
// floor-clamped centre 800D3814 keeps, AIFloorCentre). No name: none. character= picks
// whose +0x39C is set (personal / indexed still read the script's own creature).
int a_set_locator_g(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || args.empty()) return 1;
  Creature* self = creature_of(rec);
  Creature* c = self;
  const char* base = nullptr;
  bool personal = false, indexed = false, nearest = false;
  int random = 0;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "name=")) base = n;
    else if (ieq(a.c_str(), "personal")) personal = true;
    else if (ieq(a.c_str(), "indexed")) indexed = true;
    else if (ieq(a.c_str(), "nearest")) nearest = true;
    else if (const char* r = arg_after(a, "random=")) random = int(arg_value(rec, r));
    else if (const char* n2 = arg_after(a, "character=")) c = creature_by_name(s, n2, false);
  }
  int li = -1;
  if (base) {
    if (nearest) {
      float best = 3.4028235e38f;  // DAT_801AD1A0
      for (int i = 0;; ++i) {
        char b[80];
        std::snprintf(b, sizeof b, "%s_%d", base, i);
        const int k = locator_by_name(s, b);
        if (k < 0) break;
        if (!self) continue;
        const float* q = s->locators[std::size_t(k)].pos;
        const float dx = q[0] - self->x3a0[0], dy = q[1] - self->x3a0[1], dz = q[2] - self->x3a0[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < best) best = d, li = k;
      }
    } else {
      li = named_locator(s, self, base, personal, indexed, random);
    }
  }
  if (c) c->x39c = li;
  return 1;
}

// FacePlayer (80084D40): on the first frame +0x40 = the time (first argument, 80083958; none: 0); each frame record
// +0x19C (creature +0x43C) = the lead player's position (aisys +0x1380 + 0x6C), the facing itself being the AI's
// (not ported). Done when the time runs out; with no time it never is.
int a_face_player(float dt, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first && !args.empty()) ctx.x40 = arg_value(&ctx, args[0].c_str());
  if (s && s->p1) c->x43c = s->p1->pos;
  if (ctx.x40 <= 0.0f) return 0;
  ctx.x40 -= dt;
  if (0.0f < ctx.x40) return 0;
  ctx.x40 = 0.0f;
  return 1;
}

// FaceCharacter (8013C414, part 441): on the first frame record +0xB4 (creature +0x354; a creature pointer in the
// original, its index here) = the creature named by "character=" (8012D23C); each frame, with one, record +0x19C
// (creature +0x43C) = its position (+0x6C), the facing itself being the AI's. Timer as FacePlayer's, but +0x40 is
// never set here (the runner zeroes it), so it is never done (DAT_801AEC00 = 0).
int a_face_character(float dt, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    for (const std::string& a : args) {
      const char* p = istrstr(a.c_str(), "character=");
      if (!p) continue;
      Creature* t = s ? creature_by_name(s, p + 10, false) : nullptr;
      c->x354 = t ? t->index : -1;
      if (trace()) std::fprintf(stderr, "[script] %d FaceCharacter: %s -> %d\n", c->index, p + 10, c->x354);
    }
  }
  if (c->x354 >= 0) {
    if (Creature* t = CreatureAt(c->x354)) c->x43c = t->pos;
  }
  if (ctx.x40 <= 0.0f) return 0;
  ctx.x40 -= dt;
  if (0.0f < ctx.x40) return 0;
  ctx.x40 = 0.0f;
  return 1;
}

// GoToDoorTrigger (8012D8F8, part 443): walk to a free trigger of a door and stand on it until the door opens.
// - First run: creature +0x660 (the trigger walked to) = none; an argument holding "name" takes the next as the door's
//   name: record +0xB4 (creature +0x354; a trigger-record pointer, here its index) = 80109128 (door-trigger record by
//   its door's name); "waittime" (+9) sets context +0x40 (80083958).
// - No record: not done.
// - The door opening (+0x18 bit 0x80): done (record +0xB4 cleared), unless walking to a trigger with +0x40 > 0: then
//   +0x40 counts down and only on going below 0 is it done (+0x40 = 0); till then the walk goes on.
// - No trigger yet: the nearest (x / z, 8000CDFC, from FLT_MAX) of the record's triggers that nobody else opened this
//   frame (+0xA0 none or this creature) and with +0xA4 = 0; none: not done. +0x664 = 1; the path ref +0x66C.. = the
//   creature's (+0x3AC..) when on a link (flag 0x8000) of the current path, flag 0x8000 cleared, else zeroed.
// - With +0x664 1 and the trigger not opened by another: its +0xA4 = 0.25 (DAT_801AD098: taken; 80107828 counts it
//   down), then without the ref's flag 0x8000 8008B4D8(aisys, its centre +0x38, ref, 0, 1) (find the link holding it,
//   one node a call), else 8008F45C(0, 0, rec, its centre, ref, 1) (the destination). Otherwise +0x660 = none.
// Never done but by the door.
int a_goto_door_trigger(float dt, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                        bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    c->x660 = -1;
    for (std::size_t i = 0; i < args.size(); ++i) {
      if (istrstr(args[i].c_str(), "name")) {
        if (++i < args.size()) {
          c->x354 = DoorTriggerFind(args[i].c_str());
          if (trace()) std::fprintf(stderr, "[script] %d GoToDoorTrigger: %s -> record %d\n", c->index, args[i].c_str(), c->x354);
        }
      } else if (const char* w = istrstr(args[i].c_str(), "waittime")) {
        ctx.x40 = arg_value(rec, w + 9);
      }
    }
  }
  const std::vector<int>* pads = DoorTriggerPads(c->x354);
  if (!pads) return 0;
  std::vector<Obstacle>& list = Obstacles();
  const int door = DoorTriggerDoor(c->x354);
  if (0 <= door && std::size_t(door) < list.size() && (list[std::size_t(door)].flags & 0x80u)) {
    bool done = true;
    if (c->x660 >= 0 && 0.0f < ctx.x40) {
      ctx.x40 -= dt;
      if (ctx.x40 < 0.0f) ctx.x40 = 0.0f;
      else done = false;
    }
    if (done) {
      if (trace()) std::fprintf(stderr, "[script] %d GoToDoorTrigger: door open, done\n", c->index);
      c->x354 = -1;
      return 1;
    }
  }
  if (c->x660 < 0) {
    float best = 3.4028235e38f;  // DAT_801AD094
    for (int k : *pads) {
      if (k < 0 || std::size_t(k) >= list.size()) continue;
      const Obstacle& o = list[std::size_t(k)];
      if ((o.opener && o.opener != c) || o.fA4 != 0.0f) continue;
      const float dx = c->pos[0] - o.c[0], dz = c->pos[2] - o.c[2];
      const float d2 = dx * dx + dz * dz;  // 8000CDFC
      if (d2 < best) c->x660 = k, best = d2;
    }
    if (c->x660 < 0) return 0;
    c->x664 = 1;
    if ((c->x3b8 & 0x8000u) && s && c->x3ac == s->cur_path) {
      c->x66c = c->x3ac, c->x670 = c->x3b0, c->x674 = std::uint32_t(c->x3b4) << 24;
      c->x678 = c->x3b8 & 0xFFFF7FFFu, c->x67c = c->x3bc, c->x680 = c->x3c0;
    } else {
      c->x66c = -1, c->x670 = -1, c->x674 = 0, c->x678 = 0, c->x67c = 0.0f, c->x680 = 0.0f;
    }
    if (trace()) std::fprintf(stderr, "[script] %d GoToDoorTrigger: trigger %d (%s)\n", c->index, c->x660,
                              list[std::size_t(c->x660)].name ? list[std::size_t(c->x660)].name : "");
  }
  Obstacle& o = list[std::size_t(c->x660)];
  if (c->x664 == 1 && (!o.opener || o.opener == c)) {
    o.fA4 = 0.25f;  // DAT_801AD098
    AiPathRef ref;
    ref.path = c->x66c, ref.link = c->x670, ref.x28 = c->x674, ref.x30 = c->x67c, ref.x34 = c->x680;
    if (!(c->x678 & 0x8000u)) {
      if (s) AILocatorTrack(*s, o.c, ref, c->x678, 1);  // 8008B4D8(.., 0, 1)
      c->x66c = ref.path, c->x670 = ref.link, c->x674 = ref.x28, c->x67c = ref.x30, c->x680 = ref.x34;
    } else {
      std::memcpy(&ref.x2c, &c->x678, 4);  // (the flags word in the float's place, as aimove.cpp's ref copies)
      AISetDestination(0.0f, 0.0f, *c, o.c, &ref, 1);  // 8008F45C
    }
  } else {
    c->x660 = -1;
  }
  return 0;
}

// GoToCollectable (80139154): with no creature, done. On the first run each argument: RUN / WALK / TIPTOE
// (DAT_80408D2C = 8012D0A4), else the arrival radius (record +0x134, creature +0x3D4) = 80083958. Then, with a stud
// chosen by LocatedCollectable (+0x660): +0x664 set drops it, else 8008F45C(0, 0 (DAT_801AEBAC), rec, the stud,
// ref +0x66C, 1) (the destination). Never done (the script leaves by LocatedCollectable / CollectedCount).
int a_goto_collectable(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first)
    for (const std::string& a : args)
      if (!speed_word(a.c_str(), c)) c->x3d4 = arg_value(rec, a.c_str());
  if (0 <= c->x660) {
    int n = 0;
    Pickup* list = PickupTypeList(0, &n);
    if (c->x664 != 0 || !list || n <= c->x660) {
      c->x660 = -1;
    } else {
      AiPathRef ref;
      ref.path = c->x66c, ref.link = c->x670, ref.x28 = c->x674, ref.x30 = c->x67c, ref.x34 = c->x680;
      std::memcpy(&ref.x2c, &c->x678, 4);  // (the flags word in the float's place, as GoToDoorTrigger)
      AISetDestination(0.0f, 0.0f, *c, list[c->x660].pos, &ref, 1);  // 8008F45C
      static long calls = 0;
      if (trace() && (++calls & 255) == 1)
        std::fprintf(stderr, "[script] %d GoToCollectable: to stud %d (%.2f %.2f %.2f) from (%.2f %.2f %.2f), call %ld\n",
                     c->index, c->x660, list[c->x660].pos[0], list[c->x660].pos[1], list[c->x660].pos[2], c->mid[0],
                     c->mid[1], c->mid[2], calls);
    }
  }
  return 0;
}

// ResetGameCamera (8013A900, part 446): on the first run the camera record reset (800AFF58(803E0118)); always done.
int a_reset_game_camera(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>&, bool first) {
  if (first) {
    if (const LevelWorld* w = CurrentWorld()) GameCameraReset(*w);
    if (trace()) std::fprintf(stderr, "[script] %d ResetGameCamera\n", rec && rec->creature ? rec->creature->index : -1);
  }
  return 1;
}

// ForceFreeze (80138C90, part 160): on the first frame the target: the players taken in turn (a toggle,
// DAT_804099E4: the second pad player on odd calls, else the first), "character=" another (8012D23C) -> 801034C4.
// Every frame, while it has a victim (+0x650): the destination = the victim's path point (8008F45C(its +0x33C,
// 0.75 (DAT_801AEBA8), rec, +0x3C4, its path ref +0x3AC, 2)) and record +0x19C (creature +0x43C) = its position.
// Never done (0): Maul_F's Maul and Cruiser_C's Dooku hold a player still with it.
int a_force_freeze(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    static bool toggle = false;
    toggle = !toggle;
    Creature* t = (s && s->p2 && toggle) ? s->p2 : (s ? s->p1 : nullptr);
    for (const std::string& a : args)
      if (const char* n = arg_after(a, "character=")) t = creature_by_name(s, n, false);
    ForceFreezeSetTarget(*c, t);
  }
  if (Creature* o = c->ai.x650) {
    AiPathRef ref;
    ref.path = o->x3ac;
    ref.link = o->x3b0;
    ref.x28 = std::uint32_t(o->x3b4) << 24;  // (+0x114's byte as the word's first)
    std::memcpy(&ref.x2c, &o->x3b8, 4);      // (+0x118's flags in the float's place)
    ref.x30 = o->x3bc;
    ref.x34 = o->x3c0;
    AISetDestination(o->x33c, 0.75f, *c, o->x3c4, &ref, 2);
    c->x43c = o->pos;
  }
  return 0;
}

// DeflectPlayersPart (8013BF90, part 161): on the first run the record's creature gets +0xF28 0x80000 (800F4E8C then
// takes player 1's part with it and keeps holding it), cleared instead by an argument "FALSE" (80007DA4). Done (1).
int a_deflect_players_part(float, AiSys*, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c || !first) return 1;
  c->f28 |= 0x80000u;
  for (const std::string& a : args)
    if (ieq(a.c_str(), "FALSE")) c->f28 &= ~0x80000u;
  return 1;
}

// SetForceLightningTarget (8013C1F4, part 160): on the first run the caster (the record's creature, or
// "character=") gets "target=" as its lightning target (+0x654: 800F72B8 starts the lightning). Dooku_C.
int a_set_lightning_target(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  Creature* c = creature_of(rec);
  Creature* t = nullptr;
  for (const std::string& a : args) {
    if (const char* n = arg_after(a, "character=")) c = creature_by_name(s, n, false);
    else if (const char* n2 = arg_after(a, "target=")) t = creature_by_name(s, n2, false);
  }
  if (c && t) c->ai.x654 = t;
  return 1;
}

// FollowOpponent (8007FC1C): as RetreatFromOpponent but closing in: no range set before the arguments (the record's
// +0x134 = creature +0x3D4 kept unless an argument sets it; a missing one 0, DAT_8019BE30), then each frame with an
// opponent AISetDestination(its +0x33C, the range, its point +0x3C4 and path state, mode 1). 1 without a creature, else
// never done (0).
int a_follow_opponent(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first)
    for (const std::string& a : args)
      if (!speed_word(a.c_str(), c)) c->x3d4 = arg_value(&ctx, a.c_str());
  if (Creature* o = c->x304) {
    AiPathRef ref;
    ref.path = o->x3ac;
    ref.link = o->x3b0;
    ref.x28 = std::uint32_t(o->x3b4) << 24;  // (as AttackOpponent)
    std::memcpy(&ref.x2c, &o->x3b8, 4);
    ref.x30 = o->x3bc;
    ref.x34 = o->x3c0;
    AISetDestination(o->x33c, c->x3d4, *c, o->x3c4, &ref, 1);
    static const bool trace = std::getenv("LSW_TRACE_FOLLOW_OPPONENT") != nullptr;  // (not in the original)
    static int n = 0;
    if (trace && (n++ % 20) == 0)  // (every 20th)
      std::fprintf(stderr, "[follow opponent] creature %d (type 0x%X) to %d (type 0x%X): range %.2f, apart %.2f\n",
                   c->index, c->type, o->index, o->type, c->x3d4,
                   std::sqrt((c->pos[0] - o->pos[0]) * (c->pos[0] - o->pos[0]) +
                             (c->pos[2] - o->pos[2]) * (c->pos[2] - o->pos[2])));
  }
  return 0;
}

// MoveAwayFromOpponent (8007FDBC): as FollowOpponent (no range set first: the record's +0x134 = creature +0x3D4 kept
// unless an argument sets it), but backing off (mode 2), and the argument "face" (80007DA4, DAT_8019BE34) sets record
// +0xB2 (creature +0x352; never cleared here) instead of the range: then +0x19C = the opponent's +0x6C to face, after
// each move. 1 without a creature, else never done (0). Cruiser_C.
int a_move_away_from_opponent(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                              bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first)
    for (const std::string& a : args) {
      if (speed_word(a.c_str(), c)) continue;
      if (ieq(a.c_str(), "face")) c->x352 = 1;
      else c->x3d4 = arg_value(&ctx, a.c_str());
    }
  if (Creature* o = c->x304) {
    AiPathRef ref;
    ref.path = o->x3ac;
    ref.link = o->x3b0;
    ref.x28 = std::uint32_t(o->x3b4) << 24;  // (as AttackOpponent)
    std::memcpy(&ref.x2c, &o->x3b8, 4);
    ref.x30 = o->x3bc;
    ref.x34 = o->x3c0;
    AISetDestination(o->x33c, c->x3d4, *c, o->x3c4, &ref, 2);
    if (c->x352) c->x43c = o->pos;
    static const bool trace = std::getenv("LSW_TRACE_MOVE_AWAY") != nullptr;  // (not in the original)
    static int n = 0;
    if (trace && (n++ % 20) == 0)  // (every 20th)
      std::fprintf(stderr, "[move away] creature %d (type 0x%X) from %d (type 0x%X): range %.2f, apart %.2f%s\n",
                   c->index, c->type, o->index, o->type, c->x3d4,
                   std::sqrt((c->pos[0] - o->pos[0]) * (c->pos[0] - o->pos[0]) +
                             (c->pos[2] - o->pos[2]) * (c->pos[2] - o->pos[2])), c->x352 ? ", facing" : "");
  }
  return 0;
}

// RetreatFromOpponent (80080800): back away from the opponent (+0x304) to a range. 1 (done) without a creature,
// else never done (0). First frame: the range (record +0x134, creature +0x3D4) = 1 (DAT_8019BE7C), then each argument
// not taken by the movement words (8012D0A4: RUN / WALK / TIPTOE) sets it: a value (80083958's rule, inlined:
// "param<n>" or a parameter name, else the number; a missing argument 0). Each frame with an opponent:
// AISetDestination(its +0x33C, the range, its point +0x3C4 and path state, mode 2: back off).
int a_retreat_from_opponent(float, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                            bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    c->x3d4 = 1.0f;  // DAT_8019BE7C
    for (const std::string& a : args)
      if (!speed_word(a.c_str(), c)) c->x3d4 = arg_value(&ctx, a.c_str());
  }
  if (Creature* o = c->x304) {
    AiPathRef ref;
    ref.path = o->x3ac;
    ref.link = o->x3b0;
    ref.x28 = std::uint32_t(o->x3b4) << 24;  // (as AttackOpponent)
    std::memcpy(&ref.x2c, &o->x3b8, 4);
    ref.x30 = o->x3bc;
    ref.x34 = o->x3c0;
    AISetDestination(o->x33c, c->x3d4, *c, o->x3c4, &ref, 2);
    static const bool trace = std::getenv("LSW_TRACE_RETREAT") != nullptr;  // (not in the original)
    if (trace)
      std::fprintf(stderr, "[retreat] type 0x%X from type 0x%X: range %.2f, apart %.2f%s", c->type, o->type, c->x3d4,
                   std::sqrt((c->pos[0] - o->pos[0]) * (c->pos[0] - o->pos[0]) +
                             (c->pos[2] - o->pos[2]) * (c->pos[2] - o->pos[2])), "\n");
  }
  return 0;
}

// CameraCut (80134EA8), first run only. Arguments in order, first match: "Reset" (80007DA4: the scripted camera
// stopped, 800B01C4(0, 0, 0, 0, none), at once), "use_current_campos", "start_time=" (default 0), "end_time_infinite"
// (3.4e38, DAT_801AD9E0, the default), "end_time=", "blend_in_time=", "blend_out_time=" (default 0, DAT_801AD9DC),
// "tgt_locator=", "tgt_character=", "tgt_obj=", "cam_locator=", "range=" (default 1, DAT_801AD9E4), "roty=" / "rotx="
// (degrees as an int x 182.04445 (DAT_801AD9F0), rotx negated), "FollowTgt", "campos_x=" / "_y=" / "_z=", "tgtpos_x="
// / "_y=" / "_z=" (default 3.4e38, DAT_801AD604..60C), "no_borders", "freeplay_not_party" (in free play, DAT_804091F8:
// characters by name only among the AI, 8012D23C's third argument). Values by 80083958.
// The target: the locator's position (8008F720, +0x10); else the character's +0x90 ("myself" = the record's own,
// else 8012D23C); else the level scene's special (80012D00 with the warning, 80013380); else tgtpos when all three
// were given; none: nothing happens. The eye: campos when all three were given; else the cam_locator's position, or
// with use_current_campos the frame camera's eye (80023D8C = 80313268, +0x30); else (none of those found) (0, 0,
// range) turned about x by rotx (8000C844) and about y by roty (8000C8BC), from the target. Then 800B01C4(start, end,
// blend in, blend out, eye, target, FollowTgt, borders). Returns 1.
int a_camera_cut(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first) return 1;
  constexpr float kNone = 3.4028235e38f;
  float start = 0.0f, end = kNone, blend_in = 0.0f, blend_out = 0.0f, range = 1.0f;
  float cam[3] = {kNone, kNone, kNone}, tp[3] = {kNone, kNone, kNone};
  const char *tgt_loc = nullptr, *tgt_chr = nullptr, *tgt_obj = nullptr, *cam_loc = nullptr;
  bool use_current = false, follow = false, ai_only = false;
  int borders = 1;
  std::int32_t rot_y_a = 0, rot_x_a = 0;
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* p;
    if (ieq("Reset", t)) {
      GameCameraScripted(0.0f, 0.0f, 0.0f, 0.0f, nullptr, nullptr, nullptr, 0);
      return 1;
    }
    if (ieq("use_current_campos", t)) use_current = true;
    else if ((p = istrstr(t, "start_time="))) start = arg_value(rec, p + 11);
    else if (ieq("end_time_infinite", t)) end = kNone;
    else if ((p = istrstr(t, "end_time="))) end = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "blend_in_time="))) blend_in = arg_value(rec, p + 14);
    else if ((p = istrstr(t, "blend_out_time="))) blend_out = arg_value(rec, p + 15);
    else if ((p = istrstr(t, "tgt_locator="))) tgt_loc = p + 12;
    else if ((p = istrstr(t, "tgt_character="))) tgt_chr = p + 14;
    else if ((p = istrstr(t, "tgt_obj="))) tgt_obj = p + 8;
    else if ((p = istrstr(t, "cam_locator="))) cam_loc = p + 12;
    else if ((p = istrstr(t, "range="))) range = arg_value(rec, p + 6);
    else if ((p = istrstr(t, "roty="))) rot_y_a = std::int32_t(float(int(arg_value(rec, p + 5))) * 182.04445f);
    else if ((p = istrstr(t, "rotx="))) rot_x_a = std::int32_t(float(-int(arg_value(rec, p + 5))) * 182.04445f);
    else if (ieq(t, "FollowTgt")) follow = true;
    else if ((p = istrstr(t, "campos_x="))) cam[0] = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "campos_y="))) cam[1] = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "campos_z="))) cam[2] = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "tgtpos_x="))) tp[0] = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "tgtpos_y="))) tp[1] = arg_value(rec, p + 9);
    else if ((p = istrstr(t, "tgtpos_z="))) tp[2] = arg_value(rec, p + 9);
    else if (ieq("no_borders", t)) borders = 0;
    else if (ieq("freeplay_not_party", t) && GameFreePlay()) ai_only = true;
  }
  // The target, as a pointer the camera may keep reading (FollowTgt, DAT_80409088).
  static float s_tgt[3];  // (STAND-IN: the original keeps a pointer to its stack copy of tgtpos / a static special's
                          // matrix row; FollowTgt then reads a dead stack slot. The values as given here.)
  const float* tgt = nullptr;
  if (tgt_loc) {
    const int li = locator_by_name(s, tgt_loc);
    if (li != -1) tgt = s->locators[std::size_t(li)].pos;
  } else if (tgt_chr) {
    Creature* c = (!rec || !rec->creature || !ieq(tgt_chr, "myself")) ? (s ? creature_by_name(s, tgt_chr, ai_only) : nullptr)
                                                                     : rec->creature;
    if (c) tgt = c->mid;
  } else if (tgt_obj) {
    NuSpecial sp{};
    LevelWorld* w = CurrentWorld();
    if (w && w->scene && NuSpecialFind(w->scene.get(), &sp, tgt_obj, 1)) {
      if (const NuInstAnim* an = NuSpecialAnim(sp)) {
        tgt = an->mtx[3];
      } else {
        NuSpecialTranslation(sp, s_tgt);
        tgt = s_tgt;
      }
    }
  } else if (tp[0] != kNone && tp[1] != kNone && tp[2] != kNone) {
    for (int k = 0; k < 3; ++k) s_tgt[k] = tp[k];
    tgt = s_tgt;
  }
  if (!tgt) return 1;
  bool have_eye = true;
  if (cam[0] == kNone || cam[1] == kNone || cam[2] == kNone) {
    have_eye = false;
    if (cam_loc) {
      const int li = locator_by_name(s, cam_loc);
      if (li != -1) {
        for (int k = 0; k < 3; ++k) cam[k] = s->locators[std::size_t(li)].pos[k];
        have_eye = true;
      }
    } else if (use_current) {
      for (int k = 0; k < 3; ++k) cam[k] = GameCamera().mtx[3][k];
      have_eye = true;
    }
  }
  if (!have_eye) {
    float v[3] = {0.0f, 0.0f, range};
    const float sx = NuSin(std::uint32_t(rot_x_a)), cx = NuCos(std::uint32_t(rot_x_a));  // 8000C844
    const float y = v[1];
    v[1] = y * cx - v[2] * sx;
    v[2] = y * sx + v[2] * cx;
    const float sy = NuSin(std::uint32_t(rot_y_a)), cy = NuCos(std::uint32_t(rot_y_a)), x = v[0];  // 8000C8BC
    v[0] = x * cy + v[2] * sy;
    v[2] = v[2] * cy - x * sy;
    for (int k = 0; k < 3; ++k) cam[k] = v[k] + tgt[k];  // 8000EDD4
  }
  GameCameraScripted(start, end, blend_in, blend_out, cam, tgt, follow ? tgt : nullptr, borders);
  return 1;
}
// FaceCamera (8013C2E8, part 158): on the first frame "look_at_camera" sets the record's +0xB2 (creature +0x352)
// and any other argument the time (+0x40, 80083958); each frame +0x19C (creature +0x43C) = the frame camera's eye
// (80023D8C = 80313268, +0x30), and with +0xB2 the head turned to it (80103680(1, 0, 0, c, +0x43C, 4)). Done when
// the time runs out; with no time it never is.
// FaceOpponent (80080B50): on the first frame record +0xB2 (creature +0x352) = 0 and the arguments: "mintime=" /
// "maxtime=" (80083958 values), "faceoffset=" (record +0xB8, creature +0x358), anything else the time (+0x40, that
// argument's value); with no time, a random one between min and max (8000C038), or 0.01 (DAT_8019BE9C) when either is 0.
// Each frame, with an opponent (record +0x64 = creature +0x304; its +4 set: ASSUMED always for a live creature):
// faceoffset 0 -> +0x19C (creature +0x43C) = its position (+0x6C); else +0xC0 (creature +0x360) = its position moved
// faceoffset along the normalised (opp.z - me.z, 0, me.x - opp.x) (beside it, 8000CB74), y the opponent's, and +0x19C =
// +0xC0. Done when a time above 0 runs out; with none, never. No record: done.
int a_face_opponent(float dt, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first) {
    c->x352 = 0;
    float lo = 0.0f, hi = 0.0f;
    for (const std::string& a : args) {
      if (const char* p = istrstr(a.c_str(), "mintime")) lo = arg_value(&ctx, p + 8);
      else if (const char* q = istrstr(a.c_str(), "maxtime")) hi = arg_value(&ctx, q + 8);
      else if (const char* f = istrstr(a.c_str(), "faceoffset")) c->x358 = arg_value(&ctx, f + 11);
      else ctx.x40 = arg_value(&ctx, a.c_str());
    }
    if (ctx.x40 == 0.0f) {
      if (lo == 0.0f || hi == 0.0f) ctx.x40 = 0.01f;  // DAT_8019BE9C
      else ctx.x40 = rand01() * (hi - lo) + lo;
    }
  }
  if (const Creature* o = c->x304) {
    if (c->x358 == 0.0f) {
      c->x43c = o->pos;
    } else {
      float v[3] = {o->pos[2] - c->pos[2], 0.0f, c->pos[0] - o->pos[0]};
      const float l = std::sqrt(v[0] * v[0] + v[2] * v[2]);  // 8000CB74
      if (0.0f < l) v[0] /= l, v[2] /= l;
      c->x360[0] = v[0] * c->x358 + o->pos[0];
      c->x360[1] = o->pos[1];
      c->x360[2] = v[2] * c->x358 + o->pos[2];
      c->x43c = c->x360;
    }
  }
  static const bool trace = std::getenv("LSW_TRACE_FACE_OPPONENT") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && n++ < 20)
    std::fprintf(stderr, "[face opponent] creature %d: opponent %d offset %.2f time %.2f\n", c->index, c->x304 ? c->x304->index : -1,
                 c->x358, ctx.x40);
  if (ctx.x40 <= 0.0f) return 0;
  ctx.x40 -= dt;
  if (0.0f < ctx.x40) return 0;
  ctx.x40 = 0.0f;
  return 1;
}
int a_face_camera(float dt, AiSys*, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  Creature* c = creature_of(rec);
  if (!c) return 1;
  if (first)
    for (const std::string& a : args) {
      if (ieq("look_at_camera", a.c_str())) c->x352 = 1;
      else ctx.x40 = arg_value(&ctx, a.c_str());
    }
  c->x43c = GameCamera().mtx[3];
  if (c->x352) CreatureLookAt(*c, c->x43c, c->x43c, 1.0f, 0.0f, 0.0f, 4);  // (DAT_801AEBF8 / 801AEBFC)
  if (ctx.x40 <= 0.0f) return 0;
  ctx.x40 -= dt;
  if (0.0f < ctx.x40) return 0;
  ctx.x40 = 0.0f;
  return 1;
}

struct Impl {
  std::uint32_t addr;
  ScpEvalFn eval;
  ScpParseFn parse;
};
const Impl kCondImpl[] = {
    {0x80083A6C, c_timer, nullptr},          {0x80083A74, c_random, nullptr},
    {0x80137DD4, c_in_minicut, nullptr},
    {0x80084A08, c_player_to_locator, p_locator},
    {0x80083C38, c_current_locator_is, p_locator},
    {0x8008474C, c_origin_range, nullptr},  {0x800847B8, c_opponent_to_origin, nullptr},
    {0x80084824, c_player_to_origin, nullptr},
    {0x800848C4, c_opponent_to_locator, p_locator},  {0x80084928, c_opponent_to_locator_xz, p_locator},
    {0x8008498C, c_opponent_to_locator_y, p_locator},
    {0x80083AC8, c_locator_range, p_locator},  {0x80083B2C, c_locator_range_xz, p_locator},
    {0x80084A74, c_nearest_player_to_locator, p_locator},
    {0x80137D20, c_cheat_progress, nullptr}, {0x80137AF8, c_using_force_freeze, nullptr}, {0x801362E8, c_player_deflecting_part, nullptr}, {0x80136BFC, c_been_hit, nullptr}, {0x80136678, c_been_alerted, nullptr}, {0x80137318, c_been_to_level, p_been_to_level}, {0x801374D8, c_rigid_anim_frame, p_rigid_anim_frame}, {0x80137428, c_animation_finished, p_rigid_anim_frame}, {0x80135D2C, c_category_is, p_category}, {0x80135D88, c_player_category_is, p_category}, {0x8013642C, c_is_alive, p_creature}, {0x80136CEC, c_hit_points, p_creature}, {0x80136514, c_ai_override, p_creature}, {0x80135ED0, c_can_fight_like_a_jedi, nullptr}, {0x80135E8C, c_i_am_a, p_character_type}, {0x80135C44, c_i_am, p_creature}, {0x80135A08, c_gadget_active, p_obstacle}, {0x80136240, c_player_using_force, p_force}, {0x8012D420, c_either_player_using_force, p_force}, {0x80135AB8, c_using_force, p_force}, {0x801368F4, c_on_object, p_on_object}, {0x80136710, c_player_on_object, p_on_object}, {0x801367D8, c_either_player_on_object, p_on_object}, {0x80083D30, c_player_range, nullptr}, {0x801370AC, c_num_baddies, parse_stub}, {0x80083D90, c_nearest_player_range, nullptr}, {0x80137580, c_cutscene_finished, p_cutscene_finished}, {0x80137518, c_cutscene_started, p_cutscene_started}, {0x801375D0, c_cutscene_playing, p_cutscene_started}, {0x80136D58, c_stuck_time, nullptr}, {0x80136634, c_on_ground, nullptr}, {0x80136604, c_player_on_ground, nullptr},  // part 465
    {0x80083CA0, c_in_area, p_area},         {0x800840FC, c_got_area, nullptr}, {0x80083B90, c_got_locator, nullptr}, {0x80135DDC, c_party_char, nullptr},
    {0x8008415C, c_player_in_area, p_area}, {0x80084200, c_player2_in_area, p_area},  {0x800842A4, c_either_in_area, p_area}, {0x800843B0, c_baddy_in_area, p_area}, {0x80084430, c_goody_in_area, p_area}, {0x800844B0, c_opponent_in_area, p_area}, {0x800845B0, c_opponent_on_same_path, nullptr},
    {0x801373BC, c_message, p_message},      {0x80137A80, c_freeplay, nullptr},
    {0x801369E0, c_collected_count, nullptr},  // part 461
    {0x8012D56C, c_located_collectable, nullptr},  // part 462
    {0x8012D7E0, c_maul_run_away, nullptr},  // part 459
    {0x80137984, c_current_hint, nullptr},   {0x801379F8, c_hint_available, p_hint_id},
    {0x80137A3C, c_hint_complete, p_hint_id},  // part 94
    {0x801357CC, c_door_locked, p_obstacle}, {0x8013581C, c_door_opened, p_obstacle}, {0x80135848, c_door_opened_by_player, p_obstacle}, {0x801358A8, c_door_open, p_obstacle}, {0x80135754, c_got_blaster, nullptr}, {0x801358F8, c_obstacle_finished, p_obstacle},
    {0x80136DA8, c_player_on_door_trigger, p_door_trigger}, {0x80136E04, c_either_player_on_door_trigger, p_door_trigger},
    {0x801363C0, c_force_complete, p_force}, {0x8013636C, c_force_being_used, p_force}, {0x80136084, c_either_player_is, p_creature},  // part 95
    {0x80135BD8, c_turret_alive, p_turret},  // part 99
    {0x8013596C, c_chain_phase, p_obstacle}, {0x8008454C, c_got_opponent, nullptr}, {0x80084600, c_opponent_range, nullptr}, {0x80084628, c_nearest_opponent_range, nullptr},
    {0x80084578, c_opponent_threat, nullptr},
    {0x8013761C, c_race_lap, nullptr},  // part 152
    {0x80136C54, c_hover_phase, nullptr},  // part 484
    {0x80135B70, c_using_force_lightning, nullptr},  // part 485
    {0x80135FCC, c_side, p_side}, {0x80136974, c_on_same_object_as_player, nullptr},  // part 488
};
// CreateCreatures (801311F4): on the first frame. The arguments (80007CA8 substrings, in this order; values 80083958):
// mingroupsize= / maxgroupsize= (the count: min + 8000C124 % (max - min) when min < max, min when equal), groupsize=
// (else; default 1), locator=<name> (up to 0x20, 8008F720), type=<name> (up to 10: DAT_80408D08 / D10 = 8012CD50 /
// 8012CE4C, 0xFF skipped), script=<name> (default "default"), xspacing= / zspacing= (0.8 each, DAT_801AD474),
// xoffset= / yoffset= / zoffset= (0), nacross= (the formation's columns, default 2), crate_height= / crate_delay= (0);
// "not_grouped" (exactly, 80007DA4) spawns them one at a time. The place: the record's creature's position (+0x6C),
// angle (+0x27E) and path (record +0x10C = creature +0x3AC); with locators, each round a random one of them
// (8000C0C0 % the number still listed, used as an index into the whole list as the original does: a used slot there
// ends the action) and its position (+0x10), angle (+0x1C), path (+0x20). The offset (once per place) is turned by the
// angle (8000C8BC) and added. Each round: a random type of the list (8000C124), n = the count left (grouped) or 1; the
// first of n > 1 makes a group (8008F180: spacings, the type's run speed (info +0x18), nacross); each spawned by
// 8012C1C8(type, place, angle, script, path, group, 0) gets +0x39C = the locator (-1 none), and with crate_height a
// crate drop (800D07B0(height, delay, c)); delay += crate_delay.
// PORT: the original loops forever when a round can spawn nothing (no type, no place, or a count below 0); the port
// stops there.
int a_create_creatures(float, AiSys* s, ScriptCtx&, ScriptCtx* rec, const std::vector<std::string>& args, bool first) {
  if (!first || !s) return 1;
  int lo = -1, hi = -1, count = 1, cols = 2;
  std::vector<int> locs;  // (local_1f0: -1 = a used / empty slot)
  std::vector<int> types;
  std::string script = "default";  // s_default_801AD3D4
  float xsp = 0.8f, zsp = 0.8f, off[3] = {0.0f, 0.0f, 0.0f}, crate_h = 0.0f, crate_d = 0.0f, delay = 0.0f;
  bool grouped = true;
  float pos[3] = {0.0f, 0.0f, 0.0f};
  int angle = 0;
  bool have_ref = false;
  AiPathRef ref;
  Creature* me = creature_of(rec);
  if (me) {
    std::memcpy(pos, me->pos, sizeof pos);
    angle = me->ry;
    ref.path = me->x3ac, ref.link = me->x3b0, ref.x28 = std::uint32_t(me->x3b4);
    have_ref = true;
  }
  for (const std::string& a : args) {
    const char* t = a.c_str();
    const char* m;
    if ((m = istrstr(t, "mingroupsize"))) lo = int(arg_value(rec, m + 0xD));
    else if ((m = istrstr(t, "maxgroupsize"))) hi = int(arg_value(rec, m + 0xD));
    else if ((m = istrstr(t, "groupsize"))) count = int(arg_value(rec, m + 10));
    else if ((m = istrstr(t, "locator"))) {
      if (locs.size() < 0x20) {
        const int l = locator_by_name(s, m + 8);
        if (l >= 0) locs.push_back(l);
      }
    } else if ((m = istrstr(t, "type"))) {
      const int idx = CharScriptIndex(m + 5);
      const int ty = idx == 0xFF ? 0xFF : CharScriptType(idx);
      if (idx != 0xFF && ty != 0xFF && types.size() < 10) types.push_back(ty);
    } else if ((m = istrstr(t, "script"))) script = m + 7;
    else if ((m = istrstr(t, "xspacing"))) xsp = arg_value(rec, m + 9);
    else if ((m = istrstr(t, "zspacing"))) zsp = arg_value(rec, m + 9);
    else if ((m = istrstr(t, "xoffset"))) off[0] = arg_value(rec, m + 8);
    else if ((m = istrstr(t, "yoffset"))) off[1] = arg_value(rec, m + 8);
    else if ((m = istrstr(t, "zoffset"))) off[2] = arg_value(rec, m + 8);
    else if ((m = istrstr(t, "nacross"))) cols = int(arg_value(rec, m + 8));
    else if ((m = istrstr(t, "crate_height="))) crate_h = arg_value(rec, m + 0xD);
    else if ((m = istrstr(t, "crate_delay="))) crate_d = arg_value(rec, m + 0xC);
    else if (ieq("not_grouped", t)) grouped = false;
  }
  if (lo >= 0) {
    if (lo < hi) count = lo + int(rand_int() % std::uint32_t(hi - lo));
    else if (hi == lo) count = lo;
  }
  static const bool trace = std::getenv("LSW_TRACE_CREATE") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[create] %d to make, %zu types, %zu locators, script %s, nacross %d%s\n", count, types.size(),
                 locs.size(), script.c_str(), cols, grouped ? "" : ", not grouped");
  const std::size_t nloc = locs.size();
  bool offset_done = false;
  int locator = -1;
  while (count != 0) {
    if (nloc != 0) {
      std::vector<std::size_t> live;
      for (std::size_t k = 0; k < nloc; ++k)
        if (locs[k] != -1) live.push_back(k);
      locator = -1;
      if (!live.empty()) {
        const std::size_t k = AIRandomStep() % std::uint32_t(live.size());
        locator = locs[k];  // (the original's index into the whole list)
        locs[k] = -1;
      }
      if (locator < 0) return 1;
      const AiLocator& l = s->locators[std::size_t(locator)];
      std::memcpy(pos, l.pos, sizeof pos);
      angle = l.angle;
      ref = locator_ref(l);
      have_ref = true;
      offset_done = false;
    }
    if (!offset_done && (off[0] != 0.0f || off[1] != 0.0f || off[2] != 0.0f)) {
      offset_done = true;
      const float sn = NuSin(std::uint32_t(angle) & 0xFFFF), cs = NuCos(std::uint32_t(angle) & 0xFFFF);
      const float x = off[0] * cs + off[2] * sn, z = off[2] * cs - off[0] * sn;
      off[0] = x, off[2] = z;  // (8000C8BC turns the offset in place: later places use it as turned)
      pos[0] += off[0], pos[1] += off[1], pos[2] += off[2];
    }
    if (types.empty() || count <= 0 || !have_ref) break;  // (PORT: the original's endless loop)
    const int type = types[rand_int() % std::uint32_t(types.size())];
    const int n = grouped ? count : 1;
    count -= n;
    AiGroup* g = nullptr;
    for (int k = 0; k < n; ++k) {
      if (k == 0 && 1 < n) g = AIGroupNew(*s, xsp, zsp, bef32(Char(type).info()->raw + 0x18), cols);
      Creature* c = CreatureScriptSpawn(type, pos, angle, script.c_str(), have_ref ? &ref : nullptr, false, g);
      if (!c) continue;
      c->x39c = locator;
      if (crate_h != 0.0f) CrateDrop(crate_h, delay, *c);  // 800D07B0
      delay += crate_d;
      if (trace)
        std::fprintf(stderr, "[create] type %d at %.1f %.1f %.1f angle %04X%s (creature %d)\n", type, c->pos[0], c->pos[1],
                     c->pos[2], unsigned(angle & 0xFFFF), g ? " grouped" : "", c->index);
    }
  }
  return 1;
}
struct ImplA {
  std::uint32_t addr;
  ScpActionFn fn;
};
const ImplA kActImpl[] = {
    {0x8007F8A8, a_idle},      {0x80084C88, a_set_state},   {0x80084D24, a_reset_timer},
    {0x8013287C, a_set_message}, {0x80137EAC, a_activate},
    {0x801326F0, a_set_run_speed}, {0x80139D84, a_set_walk_speed},  // part 177
    {0x801336A0, a_cycle_character},  // part 454
    {0x80139620, a_press_jump_button},  // part 455
    {0x80139594, a_press_action_button}, {0x80139550, a_press_tag_button}, {0x8013A2C4, a_set_gravity_height},
    {0x8013A014, a_set_hover_phase}, {0x80138818, a_set_last_safe_path_pos}, {0x80138618, a_set_script_state},  // part 484
    {0x8013BE98, a_tag_character},  // part 485
    {0x8013BD64, a_take_damage},  // part 486
    {0x8013A9BC, a_set_level_path},  // part 487
    {0x801393E0, a_set_circle_direction}, {0x8013B8FC, a_can_shoot_obstructions},
    {0x80138020, a_immune_to_kill_terrain}, {0x8013923C, a_dump_collectables}, {0x80137E10, a_reset_door_trigger},
    {0x800C5D68, a_boulder_section},  // part 488
    {0x8013B18C, a_end_looping_animation},  // part 458
    {0x80133AD8, a_cnx_controller},  // part 183
    {0x80134A14, a_set_path_cnx_flag},  // part 184
    {0x80133EB0, a_object_controller},  // part 185
    {0x80134C48, a_play_sfx},  // part 194
    {0x8012F3AC, a_snap_to_origin},  // part 362
    {0x801334CC, a_make_explosion},  // part 361
    {0x8013AAB0, a_set_hint}, {0x8013AB40, a_set_hint_complete}, {0x8013ABCC, a_cancel_hint},  // part 94
    {0x8013AD6C, a_lock_door}, {0x8013ADA8, a_unlock_door}, {0x8013ADE4, a_close_door}, {0x8013AE20, a_open_door},
    {0x8013AEC8, a_door_stay_open},  // part 96
    {0x8013AF84, a_set_door_finished},  // part 97
    {0x80139F30, a_activate_turret},  // part 99
    // part 37
    {0x80085294, a_dont_push},          {0x80085328, a_can_see_behind},
    {0x800850D8, a_flat_terrain}, {0x80084FB0, a_no_terrain}, {0x80085044, a_no_los_check}, {0x8008516C, a_shadow_terrain},       {0x80085200, a_no_shadow_terrain},
    {0x80084EA8, a_ignore_wall_splines}, {0x800853BC, a_requires_los},
    {0x801389F0, a_set_dont_move}, {0x80132E78, a_set_max_movement_range}, {0x8013A264, a_set_default_movement_range}, {0x8013A3F8, a_ignore_shove_system}, {0x8013A494, a_cannot_be_seen},     {0x8013B734, a_prefers_players},     {0x80137F84, a_set_defensive},
    {0x8013B2C0, a_can_shoot_off_screen}, {0x8013B1FC, a_can_open_doors},
    {0x8013B384, a_can_collect_coins},  // part 460
    {0x8013BC84, a_can_attack},
    {0x801395E4, a_use_weapon},
    {0x8013950C, a_press_special},
    {0x80138BB0, a_dont_set_stopped},
    {0x80138910, a_ignore_antinodes},
    {0x80138738, a_ai_override},
    {0x801382BC, a_set_respawn_locator},
    {0x80138184, a_shoot_opponents},
    {0x8012FB7C, a_attack_opponent},
    {0x801380BC, a_respawnable},
    {0x8013A35C, a_apply_gravity},
    {0x8013A934, a_play_cutscene},
    {0x8013AD20, a_anim_time_random},
    {0x8013B048, a_activate_gadget},
    {0x8013B0BC, a_set_chain_phase},
    {0x8013BB74, a_cannot_drop_in},
    {0x8013B448, a_keep_weapon_out},    {0x8013B520, a_snap_weapon_out},    {0x8013C0C4, a_set_force_back},  {0x80138220, a_set_boss},  {0x80132C40, a_add_part_debris},
    {0x80139B48, a_break_formation}, {0x80139B70, a_formation_move}, {0x80139B98, a_set_formation_commander}, {0x80082C18, a_override_animation}, {0x8013BA2C, a_set_taggable},    {0x8013C030, a_dont_raycast_los},
    {0x8012FD28, a_engage_opponent},    {0x80081068, a_view_distance},
    {0x80081554, a_hear_distance},      {0x800813B0, a_max_view_height},
    {0x8008120C, a_min_view_height},    {0x8012DC18, a_set_side},
    {0x801305D0, a_set_invulnerable},   {0x80139E14, a_set_hit_points},
    {0x8013A530, a_set_visibility},     {0x80081E00, a_set_locator}, {0x80130820, a_dont_push_g}, {0x8012E2F4, a_set_locator_g},
    {0x80138500, a_kill}, {0x80139278, a_set_counter_locator}, {0x80139324, a_set_table_locator}, {0x80139388, a_call_dexter},
    {0x8012E5DC, a_snap_to_locator},    {0x80084D40, a_face_player}, {0x8013C2E8, a_face_camera}, {0x80080B50, a_face_opponent}, {0x80080800, a_retreat_from_opponent}, {0x8007FC1C, a_follow_opponent}, {0x8007FDBC, a_move_away_from_opponent}, {0x80083190, a_path_cnx_max_length}, {0x80134EA8, a_camera_cut}, {0x8012EE28, a_set_doomed_escape},  // (part 158)
    {0x8012E9AC, a_big_jump_to_locator}, {0x8012EC80, a_big_jump},
    // part 38
    {0x800820DC, a_goto_locator},       {0x80081B7C, a_goto_origin},
    // part 39
    {0x8013C4F4, a_follow_player_g},    {0x8007FF9C, a_follow_player},
    {0x80085628, a_follow_path},
    {0x8013417C, a_goto_level_path},  // part 440
    {0x8013C414, a_face_character},  // part 441
    {0x8012D8F8, a_goto_door_trigger},  // part 443
    {0x80139154, a_goto_collectable},  // part 463
    {0x8013A900, a_reset_game_camera},  // part 446
    {0x8014F3EC, a_create_pod}, {0x801311F4, a_create_creatures}, {0x8015022C, a_set_lap_time},  // part 152
    {0x8014F86C, a_sebulba},  // part 153
    {0x8014EDCC, a_mushroom_collapse}, {0x8013A608, a_enable_sock},  // part 167
    {0x80134574, a_use_force}, {0x80139C90, a_remove_thrown},  // part 157
    {0x8013A6E0, a_judder_camera}, {0x8013A7E8, a_camera_shake},  // part 158
    {0x80138C90, a_force_freeze}, {0x8013C1F4, a_set_lightning_target},  // part 160
    {0x8013BF90, a_deflect_players_part},  // part 161
};

int act_stub(float, AiSys*, ScriptCtx&, ScriptCtx*, const std::vector<std::string>&, bool) { return 1; }
bool word_c_is_stub(const ScpWordC* w) { return w->eval == cond_stub; }
bool word_a_is_stub(const ScpWordA* w) { return w->fn == act_stub; }
// LSW_STUB_SURVEY (test hook, not in the original): each unported word a parsed script uses, once.
void stub_survey_word(const char* name, std::uint32_t addr, bool stub, const std::string& script, const std::string& state) {
  static const bool on = std::getenv("LSW_STUB_SURVEY") != nullptr;
  if (!on || !stub) return;
  static std::set<std::string> seen;
  if (seen.insert(std::string(name) + "|" + script + "|" + state).second)
    std::fprintf(stderr, "[stub survey] script word %s (%08X) in %s / %s\n", name, unsigned(addr), script.c_str(), state.c_str());
}

void bind_words() {
  static bool done = false;
  if (done) return;
  done = true;
  auto bindc = [](ScpWordC& w) {
    if (!w.eval_addr) return;  // (no evaluation)
    w.eval = cond_stub;
    w.parse = w.parse_addr ? parse_stub : nullptr;
    for (const Impl& i : kCondImpl)
      if (i.addr == w.eval_addr) {
        w.eval = i.eval;
        w.parse = i.parse;
      }
  };
  for (ScpWordC& w : kGameCond) bindc(w);
  for (ScpWordC& w : kSysCond) bindc(w);
  auto binda = [](ScpWordA& w) {
    w.fn = act_stub;
    for (const ImplA& i : kActImpl)
      if (i.addr == w.addr) w.fn = i.fn;
  };
  for (ScpWordA& w : kGameAct) binda(w);
  for (ScpWordA& w : kSysAct) binda(w);
}

}  // namespace

bool AIScriptTrace() { return trace(); }

std::uint32_t AIRandomInt() { return rand_int(); }  // 8000C124(0)

std::uint32_t AIRandomStep() {  // fn_8000C0C0
  g_seed = g_seed * 0x19660Du + 0x3C6EF35Fu;
  return g_seed;
}

void AIMessagesInit() {  // 8008EE48(.., 0x40) -> 8008F968
  AIMessagesClear();
}
float* AIMessageValue(const char* name) {  // 8008FA44(pool, name, 0) -> +0x28
  Message* m = message_get(name);
  return m ? &m->value : nullptr;
}

void AIMessagesClear() {  // 8008F968: every record to the free list
  g_msg_used.clear();
  g_msg_free.clear();
  for (Message& m : g_msgs) {
    m = Message{};
    g_msg_free.push_back(&m);
  }
}

void AIScriptsLoadGlobal() {  // 800CA018's end: 8007E3CC("scripts", .., 0)
  bind_words();
  g_global.clear();
  load_folder("scripts", g_global, false);
}

void AIScriptsLoadLevel(AiSys& s, const std::string& dir) {  // 80086A04's end
  bind_words();
  s.scripts.clear();
  load_folder(dir, s.scripts, true);
}

void AIScriptsLink(AiSys& s) {  // 8007E97C(aisys): the level's scripts, then the global ones
  for (auto& sc : s.scripts) link_script(s, *sc);
  for (auto& sc : g_global) link_script(s, *sc);
}

Script* AIScriptFind(AiSys* s, const char* name, bool fallback_default, bool level, bool global) {  // 80083754
  if (name) {
    if (level && s)
      if (Script* f = find_in(s->scripts, name)) return f;
    if (global)
      if (Script* f = find_in(g_global, name)) return f;
  }
  if (fallback_default) return find_in(g_global, "default");
  return nullptr;
}

void AIScriptSet(AiSys* s, ScriptCtx* rec, ScriptCtx& ctx, const void* spawn, const char* name,
                 const char* state_name, bool fallback_default, Script* script, ScpState* state) {  // 8007ECB8
  if (!script) {
    if (name) {
      if (s) script = find_in(s->scripts, name);
      if (!script) script = find_in(g_global, name);
    }
    if (!script && fallback_default) script = find_in(g_global, "default");
    if (!script) goto done;
  }
  ctx.pending = nullptr;
  ctx.script = script;
  if (!ctx.first) ctx.first = script;
  if (!spawn) {
    for (int i = 0; i < 4; ++i) ctx.params[i] = script->param_value[i];
  } else {
    // The record's +0x6C values, but for the PARAMs whose bit (2 << i) of +0x58 is clear: the script's.
    const AiSpawn& r = *static_cast<const AiSpawn*>(spawn);
    for (int i = 0; i < 4; ++i) {
      ctx.params[i] = r.x6c[i];
      if (!(std::uint32_t(r.flags) & (2u << i))) ctx.params[i] = script->param_value[i];
    }
  }
  if (!state) {
    if (state_name) state = state_by_name(*script, state_name);
    if (!state) {
      AIScriptGotoState(ctx, "Base");
      goto done;
    }
  }
  goto_state(ctx, state);
done:
  ctx.x4c = nullptr;
  ctx.x45 = 0;
  ctx.x48 = 0.0f;  // DAT_8019BE0C
  ctx.x44 = 0;
  (void)rec;
  if (trace())
    std::fprintf(stderr, "[script] %s: %s / %s\n", ctx.creature ? "creature" : "level",
                 ctx.script ? ctx.script->name.c_str() : "-", AIScriptStateName(ctx));
}

bool AIScriptGotoState(ScriptCtx& ctx, const char* name) {  // 8007EBD0
  if (!name || !ctx.script) return false;
  ScpState* st = state_by_name(*ctx.script, name);
  if (!st) return false;
  goto_state(ctx, st);
  return true;
}

const char* AIScriptStateName(const ScriptCtx& ctx) { return ctx.state ? ctx.state->name.c_str() : ""; }

void AIScriptTick(float dt, AiSys* s, ScriptCtx* rec, ScriptCtx& ctx) {  // 8007F354
  ctx.timer += dt;
  // A reference whose conditions fail drops back: to the first script (with the record's PARAMs) or the one
  // below, at its ReturnState.
  for (int i = 0; i < ctx.depth; ++i) {
    ScpRef* r = ctx.stack[i];
    if (r->conds.empty() || eval_list(s, r->conds, rec, ctx)) continue;
    ctx.depth = i;
    if (i == 0) AIScriptSet(s, rec, ctx, spawn_of(s, rec), nullptr, nullptr, false, ctx.first, r->ret_state);
    else AIScriptSet(s, rec, ctx, nullptr, nullptr, nullptr, false, ctx.stack[i - 1]->resolved, r->ret_state);
    break;
  }
  // A referenced script back in its Base returns too.
  if (ctx.depth != 0 && !ctx.pending && ctx.script && ctx.script->base == ctx.state) {
    ScpRef* r = ctx.stack[ctx.depth - 1];
    --ctx.depth;
    if (ctx.depth == 0) AIScriptSet(s, rec, ctx, spawn_of(s, rec), nullptr, nullptr, false, ctx.first, r->ret_state);
    else AIScriptSet(s, rec, ctx, nullptr, nullptr, nullptr, false, ctx.stack[ctx.depth - 1]->resolved, r->ret_state);
  }
  if (ctx.pending) {
    goto_state(ctx, ctx.pending);
  } else if (!ctx.state) {
    if (ctx.script && !ctx.script->states.empty()) goto_state(ctx, ctx.script->states.front().get());
  }
  // The actions: each runs until it reports done, then the next starts at once; a state change in one restarts.
  while (ctx.state) {
    if (ctx.action < 0) break;
    const ScpAction& a = ctx.state->actions[std::size_t(ctx.action)];
    if (!a.w || !a.w->fn) {
      ctx.flags &= ~0x80000000u;
    } else {
      bool first = false;
      if (ctx.flags & 0x80000000u) {
        ctx.x40 = 0.0f;
        if (rec && rec->creature) {
          Creature& c = *rec->creature;  // (record +0xB0 / +0xB2 / +0xB3 / +0xB4 / +0x130 / +0x134 / +0xB8 / +0xBC)
          c.x350 = c.x352 = c.x353 = 0;
          c.x354 = -1;  // (a pointer: null)
          c.x3d4 = 0.0f;
          c.x3d0 = 0;
          c.x358 = c.x35c = 0.0f;
          // (DAT_80408D28: never set.)
        }
        first = true;
        ctx.flags &= ~0x80000000u;
      }
      if (trace() && first)
        std::fprintf(stderr, "[script] %s %s: %s%s\n", ctx.script ? ctx.script->name.c_str() : "-",
                     ctx.state->name.c_str(), a.w->name, a.w->fn == act_stub ? " (not ported)" : "");
      if (a.w->fn == act_stub) stub_hit(a.w->addr, a.w->name);
      if (!a.w->fn(dt, s, ctx, rec, a.args, first)) break;
      if (ctx.flags & 0x80000000u) continue;
    }
    // Done: the next action.
    if (ctx.action + 1 < int(ctx.state->actions.size())) {
      ++ctx.action;
      ctx.flags |= 0x80000000u;
    } else {
      ctx.action = -1;
    }
  }
  if (take_ref(s, rec, ctx)) return;
  // The +0x48 countdown to +0x4C, else the state's conditions.
  if (0.0f < ctx.x48 && (ctx.x48 -= dt) <= 0.0f && ctx.x4c) {
    goto_state(ctx, ctx.x4c);
    ctx.x4c = nullptr;
    ctx.x44 = 0;
    return;
  }
  if (ctx.state)
    if (const ScpCond* hit = eval_list(s, ctx.state->conds, rec, ctx))
      if (hit->target) {
        if (trace())
          std::fprintf(stderr, "[script] %s %s -> %s (%s)\n", ctx.script ? ctx.script->name.c_str() : "-",
                       ctx.state->name.c_str(), hit->target->name.c_str(), hit->w->name);
        goto_state(ctx, hit->target);
      }
}

float ScriptRand01() { return rand01(); }
void ScriptRandSeed(std::uint32_t s) { g_seed = s; }  // 8000C108

Creature* AICreatureByName(const char* name, bool ai_only) { return creature_by_name(AISys(), name, ai_only); }

}  // namespace lsw
