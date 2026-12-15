// On a crash (an unhandled SEH exception: access violation, stack overflow, ...), prints the
// exception, the faulting address and the stack with symbols from lsw.pdb to stderr, so a
// headless run's log says where it died.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>

#include <cstdio>
#include <cstdarg>
#ifdef _DEBUG
#include <rtcapi.h>
#endif

namespace lsw {
void PlayLogDrain();  // (platform/playlog.cpp)
}

namespace {

LONG WINAPI report(EXCEPTION_POINTERS* info) {
  const EXCEPTION_RECORD* rec = info->ExceptionRecord;
  std::fprintf(stderr, "[crash] exception 0x%08lX at %p", rec->ExceptionCode, rec->ExceptionAddress);
  if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
    std::fprintf(stderr, " (%s address %p)", rec->ExceptionInformation[0] ? "writing" : "reading",
                 reinterpret_cast<void*>(rec->ExceptionInformation[1]));
  std::fprintf(stderr, "\n");
  HANDLE process = GetCurrentProcess(), thread = GetCurrentThread();
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  SymInitialize(process, nullptr, TRUE);
  // An uncaught C++ exception (0xE06D7363): the context's walk stops at RaiseException, but the filter runs on the
  // throwing thread with the thrower's frames still below it, so the current stack is printed instead.
  if (rec->ExceptionCode == 0xE06D7363) {
    void* pcs[62];
    const USHORT n = CaptureStackBackTrace(0, 62, pcs, nullptr);
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
    for (USHORT i = 0; i < n; ++i) {
      auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
      sym->SizeOfStruct = sizeof(SYMBOL_INFO);
      sym->MaxNameLen = 255;
      DWORD64 disp = 0;
      IMAGEHLP_LINE64 line = {sizeof(line)};
      DWORD lineDisp = 0;
      const DWORD64 a = reinterpret_cast<DWORD64>(pcs[i]);
      const bool named = SymFromAddr(process, a, &disp, sym);
      const bool lined = SymGetLineFromAddr64(process, a, &lineDisp, &line);
      std::fprintf(stderr, "[crash]   c++ #%02u %s+0x%llx", unsigned(i), named ? sym->Name : "?", static_cast<unsigned long long>(disp));
      if (lined) std::fprintf(stderr, "  %s:%lu", line.FileName, line.LineNumber);
      std::fprintf(stderr, "\n");
    }
  }
  CONTEXT ctx = *info->ContextRecord;
  STACKFRAME64 frame = {};
  frame.AddrPC.Offset = ctx.Rip;
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrFrame.Offset = ctx.Rbp;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrStack.Offset = ctx.Rsp;
  frame.AddrStack.Mode = AddrModeFlat;
  alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256];
  for (int depth = 0; depth < 40; ++depth) {
    if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx, nullptr, SymFunctionTableAccess64,
                     SymGetModuleBase64, nullptr) ||
        !frame.AddrPC.Offset)
      break;
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    IMAGEHLP_LINE64 line = {sizeof(line)};
    DWORD lineDisp = 0;
    const bool named = SymFromAddr(process, frame.AddrPC.Offset, &disp, sym);
    const bool lined = SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisp, &line);
    std::fprintf(stderr, "[crash]   #%02d %s+0x%llx", depth, named ? sym->Name : "?", static_cast<unsigned long long>(disp));
    if (lined) std::fprintf(stderr, "  %s:%lu", line.FileName, line.LineNumber);
    std::fprintf(stderr, "\n");
  }
  std::fflush(stderr);
  lsw::PlayLogDrain();  // (the play log gets the report before the process ends)
  return EXCEPTION_EXECUTE_HANDLER;
}

#ifdef _DEBUG
// Debug builds (/RTC1): a run-time check failure (an uninitialised local, a stack overrun) is printed with the
// current stack instead of the CRT's dialog, and the run goes on (not in the original: a debugging aid).
int __cdecl rtc_report(int type, const wchar_t* file, int line, const wchar_t* module, const wchar_t* format, ...) {
  wchar_t msg[512];
  va_list ap;
  va_start(ap, format);
  _vsnwprintf_s(msg, sizeof(msg) / sizeof(msg[0]), _TRUNCATE, format, ap);
  va_end(ap);
  std::fprintf(stderr, "[rtc] type %d: %ls (%ls:%d)\n", type, msg, file ? file : L"?", line);
  HANDLE process = GetCurrentProcess();
  static bool sym_ready = false;
  if (!sym_ready) {
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    sym_ready = true;
  }
  void* pcs[16];
  const USHORT n = CaptureStackBackTrace(0, 16, pcs, nullptr);
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
  for (USHORT i = 0; i < n; ++i) {
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    IMAGEHLP_LINE64 ln = {sizeof(ln)};
    DWORD lineDisp = 0;
    const DWORD64 a = reinterpret_cast<DWORD64>(pcs[i]);
    const bool named = SymFromAddr(process, a, &disp, sym);
    const bool lined = SymGetLineFromAddr64(process, a, &lineDisp, &ln);
    std::fprintf(stderr, "[rtc]   #%02u %s+0x%llx", unsigned(i), named ? sym->Name : "?", static_cast<unsigned long long>(disp));
    if (lined) std::fprintf(stderr, "  %s:%lu", ln.FileName, ln.LineNumber);
    std::fprintf(stderr, "\n");
  }
  std::fflush(stderr);
  return 0;
}
#endif

}  // namespace

namespace lsw {
// The current stack, as the crash report prints it (for fatal checks that end the run themselves).
void CrashReportStack(const char* why) {
  std::fprintf(stderr, "[crash] %s\n", why);
  HANDLE process = GetCurrentProcess();
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  SymInitialize(process, nullptr, TRUE);
  void* pcs[40];
  const USHORT n = CaptureStackBackTrace(1, 40, pcs, nullptr);
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
  for (USHORT i = 0; i < n; ++i) {
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    IMAGEHLP_LINE64 ln = {sizeof(ln)};
    DWORD lineDisp = 0;
    const DWORD64 a = reinterpret_cast<DWORD64>(pcs[i]);
    const bool named = SymFromAddr(process, a, &disp, sym);
    const bool lined = SymGetLineFromAddr64(process, a, &lineDisp, &ln);
    std::fprintf(stderr, "[crash]   #%02u %s+0x%llx", unsigned(i), named ? sym->Name : "?", static_cast<unsigned long long>(disp));
    if (lined) std::fprintf(stderr, "  %s:%lu", ln.FileName, ln.LineNumber);
    std::fprintf(stderr, "\n");
  }
  std::fflush(stderr);
}
}  // namespace lsw

namespace {

struct Install {
  Install() {
    SetUnhandledExceptionFilter(report);
#ifdef _DEBUG
    _RTC_SetErrorFuncW(rtc_report);
#endif
  }
} install;

}  // namespace
#endif
