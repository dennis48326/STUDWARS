// The play log (port tooling): see playlog.hpp.
#include "platform/playlog.hpp"

#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/level.hpp"
#include "lsw/port.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif

#ifndef LSW_PLAYLOG_DIR_DEFAULT
#define LSW_PLAYLOG_DIR_DEFAULT ""
#endif

namespace lsw {

long PcFrameCount();

namespace {

bool g_on = false;
std::FILE* g_file = nullptr;
std::string g_base;  // the file's path without ".txt" (the markers' screenshots: <base>_mark<n>.png)
std::chrono::steady_clock::time_point g_t0;
std::mutex g_snap_mutex;
std::string g_snap = "-";  // the stamp's context, written by the game's thread each frame
std::thread g_reader;
int g_saved_err = -1;  // the original stderr
#ifdef _WIN32
HANDLE g_pipe_read = nullptr;
#endif
std::atomic<bool> g_busy{false};  // the reader is writing a chunk
int g_marks = 0;

std::string stamp() {
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count();
  char t[48];
  std::snprintf(t, sizeof t, "%02d:%04.1f f%-6ld", int(s / 60), s - 60 * int(s / 60), PcFrameCount());
  std::lock_guard lock(g_snap_mutex);
  return std::string(t) + " " + g_snap + " | ";
}

void reader() {
#ifdef _WIN32
  std::string line;
  char buf[4096];
  DWORD n = 0;
  while (ReadFile(g_pipe_read, buf, sizeof buf, &n, nullptr) && n > 0) {
    g_busy = true;
    if (g_saved_err >= 0) _write(g_saved_err, buf, unsigned(n));  // (the console keeps the plain output)
    for (DWORD i = 0; i < n; ++i) {
      if (buf[i] == '\n') {
        std::fprintf(g_file, "%s%s\n", stamp().c_str(), line.c_str());
        line.clear();
      } else if (buf[i] != '\r') {
        line += buf[i];
      }
    }
    std::fflush(g_file);
    g_busy = false;
  }
  if (!line.empty()) std::fprintf(g_file, "%s%s\n", stamp().c_str(), line.c_str()), std::fflush(g_file);
#endif
}

std::string default_path() {
  std::string dir;
  if (const char* e = std::getenv("LSW_PLAYLOG_DIR")) dir = e;
  else dir = LSW_PLAYLOG_DIR_DEFAULT;
  if (dir.empty()) dir = "playlogs";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  char name[64];
  std::strftime(name, sizeof name, "play-%Y%m%d-%H%M%S.txt", &tm);
  return (std::filesystem::path(dir) / name).string();
}

}  // namespace

bool PlayLogOn() { return g_on; }

void PlayLogStart(bool headless) {
#ifdef _WIN32
  if (std::getenv("LSW_NO_PLAYLOG")) return;
  const char* given = std::getenv("LSW_PLAYLOG");
  if (headless && !given) return;
  const std::string path = given ? std::string(given) : default_path();
  g_file = std::fopen(path.c_str(), "w");
  if (!g_file) {
    std::fprintf(stderr, "[play] can't write the play log %s\n", path.c_str());
    return;
  }
  g_base = path.size() > 4 && path.compare(path.size() - 4, 4, ".txt") == 0 ? path.substr(0, path.size() - 4) : path;
  g_t0 = std::chrono::steady_clock::now();
  HANDLE w = nullptr;
  if (!CreatePipe(&g_pipe_read, &w, nullptr, 1 << 16)) {
    std::fclose(g_file), g_file = nullptr;
    return;
  }
  std::fflush(stderr);
  g_saved_err = _dup(_fileno(stderr));
  const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(w), _O_WRONLY | _O_TEXT);
  _dup2(fd, _fileno(stderr));
  _close(fd);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  g_on = true;
  g_reader = std::thread(reader);
  std::fprintf(stderr, "[play] play log %s (F9: a marker + screenshot)\n", path.c_str());
#else
  (void)headless;
#endif
}

void PlayLogDrain() {
#ifdef _WIN32
  if (!g_on) return;
  std::fflush(stderr);
  for (int i = 0; i < 100; ++i) {  // (at most a second)
    DWORD avail = 0;
    if (!PeekNamedPipe(g_pipe_read, nullptr, 0, nullptr, &avail, nullptr)) break;
    if (avail == 0 && !g_busy) break;
    Sleep(10);
  }
#endif
}

void PlayLogTick() {
  if (!g_on) return;
  const Creature* p = g_players[0];
  const LevelWorld* w = CurrentWorld();
  char s[200];
  const char* level = w && w->level >= 0 ? Level(w->level).name : nullptr;
  const char* who = p && p->chr && p->chr->file ? p->chr->file : nullptr;
  if (p)
    std::snprintf(s, sizeof s, "%s | P1 %s (%.2f %.2f %.2f) hp %d", level ? level : "-", who ? who : "?", p->pos[0],
                  p->pos[1], p->pos[2], int(p->x1085));
  else
    std::snprintf(s, sizeof s, "%s | no player", level ? level : "-");
  {
    std::lock_guard lock(g_snap_mutex);
    g_snap = s;
  }
  // The log's own events.
  static const char* last_who = nullptr;
  static int last_hp = -1000;
  if (p && who != last_who) {
    if (last_who) std::fprintf(stderr, "[play] player 1 is now %s\n", who ? who : "?");
    last_who = who;
  }
  if (p) {
    const int hp = int(p->x1085);
    if (last_hp > 0 && hp <= 0) std::fprintf(stderr, "[play] player 1 lost all hearts\n");
    last_hp = hp;
  }
  static long last_beat = 0;
  const long f = PcFrameCount();
  if (f - last_beat >= 1800) last_beat = f, std::fprintf(stderr, "[play] heartbeat\n");
}

std::string PlayLogMark() {
  if (!g_on) return {};
  ++g_marks;
  const std::string png = g_base + "_mark" + std::to_string(g_marks) + ".png";
  std::fprintf(stderr, "[play] MARK %d (F9): screenshot %s\n", g_marks, png.c_str());
  return png;
}

void PlayLogStop() {
#ifdef _WIN32
  if (!g_on) return;
  stub_report();
  std::fprintf(stderr, "[play] end of the play log\n");
  std::fflush(stderr);
  _dup2(g_saved_err, _fileno(stderr));  // (closes the pipe's write end: the reader sees the end)
  g_reader.join();
  CloseHandle(g_pipe_read);
  std::fclose(g_file);
  g_on = false;
#endif
}

}  // namespace lsw
