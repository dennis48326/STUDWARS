// gameapi ai/aisys/aiscript.c (port, the AI scripts: .scp state machines). Original:
//   8007E3CC  load a folder's scripts (its script.txt lists the names; each "<name>.scp")
//   8007D248  parse one .scp (nufpar 80006C78: tables 801BC068 (PARAM / STATE / REFERENCESCRIPT /
//             DERIVEFROMSCRIPT) and 801BC040 (CONDITIONS / ACTIONS / REFERENCESCRIPT / "}"))
//   8007BFD8  a Conditions block, 8007C534 an Actions block, 8007C8A4 STATE, 8007CAFC PARAM,
//   8007CE54  REFERENCESCRIPT, 8007CC34 DERIVEFROMSCRIPT (no shipped script uses it), 8007E064 its merge
//   8007E97C  link (at mode start): conditions' parse functions, each script's Base state, 8007E550 references
//   8007ECB8  a context set to a script / state, 8007EBD0 a context to a state by name
//   8007F354  a context's tick, 8007EFA0 a condition list, 8007F130 a reference taken
//   80083754  a script by name
// Words: game tables 801E0D08 (91 conditions {name, eval, parse}) / 801E1158 (145 actions {name, func}), searched
// before the system tables 801BC090 (41) / 801BC288 (45). A context is 0x50 bytes: a creature's at +0x2A0, the
// level scripts' at world +0x2F0 + i x 0x50 (count +0x2EC).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lsw {

struct AiSys;
struct LevelWorld;
struct Creature;
struct ScriptCtx;
struct ScpState;
struct Script;
struct ScpCond;

// A condition word's evaluation (aisys, ctx, the creature's record (null for level scripts), the condition).
using ScpEvalFn = float (*)(AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const ScpCond& c);
// A condition word's parse at link time (aisys, its argument) -> the condition's +0x14.
using ScpParseFn = std::intptr_t (*)(AiSys* s, const std::string& arg);
// An action (dt, aisys, ctx, record, arguments, first frame): nonzero = done, the next action runs.
using ScpActionFn = int (*)(float dt, AiSys* s, ScriptCtx& ctx, ScriptCtx* rec, const std::vector<std::string>& args,
                            bool first);

struct ScpWordC {  // a condition word (12 bytes in the tables)
  const char* name;
  std::uint32_t eval_addr, parse_addr;  // (0 none: no evaluation keeps the list's last value: PreviousResult)
  ScpEvalFn eval;
  ScpParseFn parse;
};
struct ScpWordA {  // an action word (8 bytes)
  const char* name;
  std::uint32_t addr;
  ScpActionFn fn;
};

struct ScpCond {  // 0x24 bytes
  const ScpWordC* w = nullptr;  // +0x18
  float value = 0.0f;           // +0x08
  std::uint8_t op = 0;          // +0x0C: 0 "=" / "==", 1 "<", 2 ">", 3 "!="
  std::uint8_t param = 0;       // +0x0D: the PARAM compared with (flag 0x4000)
  bool use_param = false;       // (+0x0C 0x4000)
  bool and_next = false;        // (+0x0C 0x8000): "and": the next condition must hold too
  std::string arg;              // +0x10 (the quoted argument)
  std::intptr_t parsed = 0;     // +0x14 (the word's parse at link)
  std::string goto_name;        // +0x1C
  ScpState* target = nullptr;   // +0x20 (resolved in its script; null when missing)
};

struct ScpAction {  // 0x14 bytes
  const ScpWordA* w = nullptr;    // +0x10
  std::vector<std::string> args;  // +0x08 / +0x0C (up to 64)
};

struct ScpRef {  // REFERENCESCRIPT, 0x24 bytes
  std::string script;            // +0x08
  Script* resolved = nullptr;    // +0x0C
  std::string ret;               // +0x10 (ReturnState)
  ScpState* ret_state = nullptr; // +0x14
  std::uint32_t src = 0;         // +0x18: 0x80000000 Source=Global, 0x40000000 Source=Level (none: both)
  std::vector<ScpCond> conds;    // +0x1C
};

struct ScpState {  // 0x24 bytes
  std::string name;                      // +0x18
  std::vector<ScpCond> conds;            // +0x08
  std::vector<ScpAction> actions;        // +0x10
  std::vector<std::unique_ptr<ScpRef>> refs;  // +0x1C
};

struct Script {  // 0x48 bytes
  std::string name;                       // +0x08
  std::string derive;                     // +0x0C (DERIVEFROMSCRIPT: unused on the disc)
  std::vector<std::unique_ptr<ScpState>> states;  // +0x10 ("Base" first)
  std::string param_name[4];              // +0x18 + i x 8
  float param_value[4] = {};              // +0x1C + i x 8
  std::uint32_t flags = 0;                // +0x3C (bit 31: a level script)
  ScpState* base = nullptr;               // +0x38 (its "Base", set at link)
  std::vector<std::unique_ptr<ScpRef>> refs;  // +0x40 (script-level references)
};

// A script context (0x50 bytes).
struct ScriptCtx {
  Script* first = nullptr;       // +0x00 (the first script set)
  Script* script = nullptr;      // +0x04
  ScpState* state = nullptr;     // +0x08
  int action = -1;               // +0x0C (the current action: index, -1 none)
  ScpState* pending = nullptr;   // +0x10 (SetState's)
  float params[4] = {};          // +0x14
  float timer = 0.0f;            // +0x24 (Timer / ResetTimer)
  ScpRef* stack[4] = {};         // +0x28 (references taken)
  int depth = 0;                 // +0x38
  std::uint32_t flags = 0;       // +0x3C (bit 31: the current action is new)
  float x40 = 0.0f;              // +0x40 (Idle's time left)
  std::uint8_t x44 = 0, x45 = 0; // +0x44 / +0x45
  float x48 = 0.0f;              // +0x48 (a countdown to +0x4C)
  ScpState* x4c = nullptr;       // +0x4C
  Creature* creature = nullptr;  // (+0x50 of a creature's record: the creature)
  // CycleCharacter's (801336A0) record fields: +0xB2 / +0xB3 the wanted categories (800CC284; 8 none), +0xB8 the time
  // before a switch, +0xBC the least info run speed (0 none).
  std::uint8_t xb2 = 0, xb3 = 0;
  float xb8 = 0.0f, xbc = 0.0f;
};

// 8007E3CC for "scripts" (800CA018's end): the global scripts (DAT_8040AF30).
void AIScriptsLoadGlobal();
// 8007E3CC for "levels\<dir>\ai" (80086A04's end): the level's scripts (aisys +0x18, flag 0x80000000).
void AIScriptsLoadLevel(AiSys& s, const std::string& dir);
// 8007E97C (800B4DF0 after 8012C884): the level's and the global scripts linked.
void AIScriptsLink(AiSys& s);
// 8013560C(world, list): every PlaySfx action (80134C48) of the global scripts (s null) or the level's (aisys
// +0x18) adds each argument's text after "name=" (80007CA8) as a sound user (800E3928(world, 0, name, -1)).
void AIScriptsSoundUsers(LevelWorld& w, AiSys* s);
// 80083754(aisys, name, default, level, global).
Script* AIScriptFind(AiSys* s, const char* name, bool fallback_default, bool level, bool global);
// 8007ECB8(aisys, rec, ctx, spawn record (null: the script's PARAMs), name, state name, default, script, state).
void AIScriptSet(AiSys* s, ScriptCtx* rec, ScriptCtx& ctx, const void* spawn, const char* name,
                 const char* state_name, bool fallback_default, Script* script, ScpState* state);
// 8007EBD0: the context to a state of its script, by name (true when found).
bool AIScriptGotoState(ScriptCtx& ctx, const char* name);
// 8007F354(dt, aisys, creature, rec, ctx).
void AIScriptTick(float dt, AiSys* s, ScriptCtx* rec, ScriptCtx& ctx);
// The state's name ("" none).
const char* AIScriptStateName(const ScriptCtx& ctx);
// The message pool (DAT_80408F58: 8008EE48 with 0x40 records of 0x2C; 8008F968 clears it).
void AIMessagesInit();
void AIMessagesClear();
// 8008FA44(pool, name, 0): the message's value (+0x28), found or made (null when the pool is full). 8008FA0C(v,
// pool, name, 0) sets it.
float* AIMessageValue(const char* name);
// 8012D23C(aisys, name, ai_only): a live creature by its spawn record or character name ("player", "player_2",
// "Player<n>" too unless ai_only); null none.
Creature* AICreatureByName(const char* name, bool ai_only);
// Test hook (not in the original): LSW_TRACE_SCRIPTS.
bool AIScriptTrace();
// fn_8000C0C0: the random seed DAT_80407B40 stepped (x 0x19660D + 0x3C6EF35F) and returned (rand01's sequence).
std::uint32_t AIRandomStep();
// 8000C124(0): the integer random (Park-Miller over DAT_80407B48).
std::uint32_t AIRandomInt();

// 8000C038: the game's random float in [0, 1) (the scripts' Random and the turrets share it).
float ScriptRand01();
// 8000C108: the seed of 8000C038's sequence (DAT_80407B40).
void ScriptRandSeed(std::uint32_t seed);

}  // namespace lsw
