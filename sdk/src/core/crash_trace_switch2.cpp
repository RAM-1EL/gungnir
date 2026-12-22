// See rex/crash_trace.h. Writes only log/trace.txt, on the SD card.
#include <rex/crash_trace.h>

#if defined(REX_CRASH_TRACE)
#include <switch.h>

#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>

extern "C" const char* RexSwitchLogDir(void);
extern "C" void _start(void);
extern "C" {
volatile uint8_t g_rex_trace_gen = 0;
}

namespace {
constexpr uint32_t kLine = 96, kLines = 1u << 17;  // 12 MB, then over the oldest lines (the number tells)
constexpr uint64_t kHotSeconds = 120;
std::atomic<uint32_t> g_next{0};
std::atomic<uint64_t> g_period_start{0};
std::atomic<int> g_state{0};  // 0 closed, 1 opening, 2 open, 3 failed
FsFile g_file;
constexpr uint32_t kEveryLines = 1500000;  // about a minute and a half on the SD card
std::atomic<uint32_t> g_every{0};
volatile uint32_t g_period_changes = 0;
volatile uint8_t g_resume = 1;

void Open() {
  int expected = 0;
  if (!g_state.compare_exchange_strong(expected, 1)) return;
  char name[FS_MAX_PATH], path[FS_MAX_PATH];
  std::snprintf(name, sizeof(name), "%strace.txt", RexSwitchLogDir());
  FsFileSystem* fs = nullptr;
  if (fsdevTranslatePath(name, &fs, path) < 0 || !fs) {
    g_state = 3;
    return;
  }
  fsFsDeleteFile(fs, path);  // the run before's trace
  const bool ok = R_SUCCEEDED(fsFsCreateFile(fs, path, int64_t(kLine) * kLines, 0)) &&
                  R_SUCCEEDED(fsFsOpenFile(fs, path, FsOpenMode_Write, &g_file));
  g_state = ok ? 2 : 3;
}
}  // namespace

extern "C" int RexTraceHot(void) {
  return armGetSystemTick() - g_period_start.load(std::memory_order_relaxed) < kHotSeconds * armGetSystemTickFreq();
}

extern "C" __attribute__((noinline, cold)) void RexTraceLine(const char* what, uint64_t a, uint64_t b) {
  if (g_state.load(std::memory_order_acquire) != 2) return;
  if (!std::strncmp(what, "__imp__", 7)) what += 7;
  const uint32_t n = g_next.fetch_add(1, std::memory_order_relaxed);
  char line[kLine + 1];
  std::memset(line, ' ', sizeof(line));
  const uint32_t ms = uint32_t(armTicksToNs(armGetSystemTick()) / 1000000);
  // The thread by its TLS address: no system call.
  const int len = std::snprintf(line, kLine, "%06X %07u %05X %.36s %" PRIX64 " %" PRIX64, n & 0xFFFFFF, ms % 10000000,
                                uint32_t(reinterpret_cast<uintptr_t>(armGetTls()) >> 9) & 0xFFFFF, what, a, b);
  if (len > 0 && len < int(kLine)) line[len] = ' ';
  line[kLine - 1] = '\n';
  fsFileWrite(&g_file, int64_t(n % kLines) * kLine, line, kLine, FsWriteOption_None);
}

extern "C" __attribute__((noinline, cold)) void RexTraceCall(const char* name, uint64_t a, uint64_t b) {
  if (!std::strncmp(name, "__imp__", 7)) name += 7;
  if (g_rex_trace_gen == REX_TRACE_EVERY) {
    // Not the same function again on the same thread (a wait's loop).
    static std::atomic<const char*> last[1024];
    auto& l = last[(reinterpret_cast<uintptr_t>(armGetTls()) >> 9) & 1023];
    if (l.exchange(name, std::memory_order_relaxed) == name) return;
    if (g_every.fetch_add(1, std::memory_order_relaxed) == kEveryLines) {
      RexTraceLine("== every call: end", 0, 0);
      g_rex_trace_gen = g_resume;
    }
  } else if (g_period_changes >= 2 && !g_every && !std::strcmp(name, REX_TRACE_TRIGGER)) {
    RexTraceLine("== every call: start", 0, 0);
    g_every = 1;
    g_resume = g_rex_trace_gen;
    g_rex_trace_gen = REX_TRACE_EVERY;
  }
  RexTraceLine(name, a, b);
}

extern "C" void RexTraceArm(const char* why) {
  Open();
  g_period_changes = g_period_changes + 1;
  if (g_rex_trace_gen == REX_TRACE_EVERY) {
    RexTraceLine(why && *why ? why : "?", 0, 0);
    return;
  }
  g_every = 0;
  g_period_start = armGetSystemTick();
  const uint8_t next = uint8_t(g_rex_trace_gen + 1);
  RexTraceLine("==", next, reinterpret_cast<uint64_t>(&_start));  // the image's address, for the items'
  RexTraceLine(why && *why ? why : "?", 0, 0);
  g_rex_trace_gen = next && next != REX_TRACE_EVERY ? next : 1;
}

// The library's own ends (a failed check in libounce, deko3d's errors): no exception, no abort(), so no rex_crash.log.
extern "C" {
void __real_diagAbortWithResult(Result res) __attribute__((noreturn));
void __wrap_diagAbortWithResult(Result res) __attribute__((noreturn));
void __wrap_diagAbortWithResult(Result res) {
  RexTraceLine("!! diagAbortWithResult", reinterpret_cast<uint64_t>(__builtin_return_address(0)), res);
  __real_diagAbortWithResult(res);
}
Result __real_svcBreak(u32 reason, uintptr_t address, uintptr_t size);
Result __wrap_svcBreak(u32 reason, uintptr_t address, uintptr_t size) {
  RexTraceLine("!! svcBreak", reinterpret_cast<uint64_t>(__builtin_return_address(0)), reason);
  return __real_svcBreak(reason, address, size);
}
void __real_svcExitProcess(void) __attribute__((noreturn));
void __wrap_svcExitProcess(void) __attribute__((noreturn));
void __wrap_svcExitProcess(void) {
  RexTraceLine("!! svcExitProcess", reinterpret_cast<uint64_t>(__builtin_return_address(0)), 0);
  __real_svcExitProcess();
}
}
#endif
