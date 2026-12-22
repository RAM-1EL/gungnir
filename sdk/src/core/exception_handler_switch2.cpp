/**
 * @file        rex/core/exception_handler_switch2.cpp
 * @brief       Host exception handlers on the Switch 2 under kaiHEN, in place of exception_handler_switch.cpp
 *
 * A CPU fault ends the program (the system's generic error screen). kaiHEN's hbloader gives it to the NRO first
 * (its __libnx_exception_entry, since kaiHEN 20261127): __libnx_exception_handler below writes the registers and the
 * stack to rex_crash.log, then the program ends. Nothing resumes after a fault, so the Switch 1 machinery (commit on
 * first touch, watched pages through a shadow, MMIO emulation, exception slots) is left out. Handlers are recorded
 * so Install/Uninstall stay balanced, and nothing calls them: code that relied on a fault has to check addresses
 * itself (Trishula's layer, the same way).
 *
 * Kept from exception_handler_switch.cpp: RexSwitchCrashLog, which abort(), exit() and std::terminate call
 * (switch_crash_hooks.c, runtime_switch.cpp) and which writes rex_crash.log to the SD card: the only trace a crash
 * leaves.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/platform.h>

#if REX_PLATFORM_SWITCH2

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

#include <rex/assert.h>
#include <rex/crash_trace.h>
#include <rex/cvar.h>
#include <rex/exception_handler.h>

#include <switch.h>

// rexglue log folder, ending in '/' (switch_crash_hooks.c).
extern "C" const char* RexSwitchLogDir(void);
extern "C" size_t RexLogUnwrittenTail(char* out, size_t cap);  // logging.cpp (log_file_writer)
// The guest arena (memory_switch2.cpp).
extern "C" uint8_t* RexGmBase(void);
extern "C" size_t RexGmSize(void);

extern "C" void _start(void);

REXCVAR_DEFINE_INT32(switch_crash_test_seconds, 0, "Kernel",
                     "Switch 2: a deliberate CPU fault this many seconds after the start, to check that rex_crash.log "
                     "is written (0 = off)");

namespace {

struct CrashBuf {
  char data[16384];
  size_t len = 0;
};

__attribute__((format(printf, 2, 3))) void Append(CrashBuf& b, const char* fmt, ...) {
  if (b.len + 1 >= sizeof(b.data)) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  const int n = std::vsnprintf(b.data + b.len, sizeof(b.data) - b.len, fmt, ap);
  va_end(ap);
  if (n > 0) {
    b.len = std::min(sizeof(b.data) - 1, b.len + static_cast<size_t>(n));
  }
}

/* Region of 'addr' if it is readable and spans 'bytes'. */
bool QueryReadable(uint64_t addr, size_t bytes, MemoryInfo* out) {
  u32 page_info = 0;
  if (R_FAILED(svcQueryMemory(out, &page_info, addr))) {
    return false;
  }
  return out->type != MemType_Unmapped && (out->perm & Perm_R) &&
         addr + bytes <= out->addr + out->size;
}

/*
 * Without frame pointers (GCC omits them at -O2 on aarch64) there is no chain to follow. The stack
 * is walked and the values that fall in the executable's code right after a BL or BLR are recorded:
 * they are almost certainly return addresses. Some may be leftovers from an earlier call; the order
 * matters more than any single line.
 */
void ScanStack(CrashBuf& b, uint64_t stack, uint64_t base, uint64_t text_lo, uint64_t text_hi) {
  stack &= ~uint64_t(7);
  MemoryInfo mi;
  if (!QueryReadable(stack, 8, &mi)) {
    Append(b, "unreadable stack at 0x%016" PRIx64 "\n", stack);
    return;
  }
  const uint64_t end = std::min(mi.addr + mi.size, stack + 0x10000);
  Append(b, "possible returns on the stack (0x%016" PRIx64 "):\n", stack);
  int hits = 0;
  for (uint64_t p = stack; p + 8 <= end && hits < 48; p += 8) {
    const uint64_t v = *reinterpret_cast<const uint64_t*>(p);
    if (v < text_lo + 4 || v >= text_hi || (v & 3)) {
      continue;
    }
    const uint32_t prev = *reinterpret_cast<const uint32_t*>(v - 4);
    const bool bl = (prev & 0xFC000000u) == 0x94000000u;
    const bool blr = (prev & 0xFFFFFC1Fu) == 0xD63F0000u;
    if (!bl && !blr) {
      continue;
    }
    Append(b, "  sp+0x%05" PRIx64 "  image+0x%" PRIx64 "\n", p - stack, v - base);
    ++hits;
  }
}

void WriteCrashFile(const char* data, size_t len) {
  FsFileSystem* fs = nullptr;
  char path[FS_MAX_PATH];
  // In <NRO folder>/logs/rex/ (switch_crash_hooks.c computes it at startup, without allocating here).
  // If that path cannot be translated, the default one.
  char file_path[FS_MAX_PATH];
  std::snprintf(file_path, sizeof(file_path), "%srex_crash.log", RexSwitchLogDir());
  if ((fsdevTranslatePath(file_path, &fs, path) < 0 || !fs) &&
      (fsdevTranslatePath("sdmc:/switch/rex_crash.log", &fs, path) < 0 || !fs)) {
    return;
  }
  // sa2-nx: logs/ and logs/rex/ are only created when something is written there (switch_crash_hooks.c). Both levels,
  // with the file system's own calls (no allocation here); each fails harmlessly when it exists.
  {
    char folder[FS_MAX_PATH];
    std::snprintf(folder, sizeof(folder), "%s", path);
    if (char* last = std::strrchr(folder, '/')) {
      *last = '\0';
      if (char* parent = std::strrchr(folder, '/')) {
        *parent = '\0';
        fsFsCreateDirectory(fs, folder);
        *parent = '/';
      }
      fsFsCreateDirectory(fs, folder);
    }
  }
  fsFsCreateFile(fs, path, 0, 0);  // fails if it already exists, which is fine
  FsFile f;
  if (R_FAILED(fsFsOpenFile(fs, path, FsOpenMode_Write | FsOpenMode_Append, &f))) {
    return;
  }
  s64 size = 0;
  fsFileGetSize(&f, &size);
  fsFileWrite(&f, size, data, len, FsWriteOption_Flush);
  fsFileClose(&f);
}

}  // namespace

extern "C" void RexSwitchCrashLog(const char* reason, const ThreadExceptionDump* ctx,
                                  uint64_t stack, uint64_t pc) {
  // A second fault while the first is being written (on this thread or another)
  // does not write: the first one is what explains what happened.
  static std::atomic_flag busy = ATOMIC_FLAG_INIT;
  if (busy.test_and_set()) {
    return;
  }
  static CrashBuf b;
  b.len = 0;

  const uint64_t base = reinterpret_cast<uint64_t>(&_start);
  uint64_t text_lo = base, text_hi = base;
  MemoryInfo mi;
  if (QueryReadable(base, 4, &mi)) {
    text_lo = mi.addr;
    text_hi = mi.addr + mi.size;
  }
  u64 tid = 0;
  svcGetThreadId(&tid, CUR_THREAD_HANDLE);

  Append(b, "==== %s ====\n", reason ? reason : "?");
  Append(b, "thread %" PRIu64 ", image 0x%016" PRIx64 " (code up to 0x%016" PRIx64 ")\n", tid,
         base, text_hi);
  Append(b, "pc 0x%016" PRIx64 " = image+0x%" PRIx64 "\n", pc, pc - base);

  if (ctx) {
    const uint32_t esr = ctx->esr;
    Append(b, "lr 0x%016" PRIx64 " = image+0x%" PRIx64 "\n", ctx->lr.x, ctx->lr.x - base);
    Append(b, "esr 0x%08x (EC 0x%02x)  far 0x%016" PRIx64 "  error_desc 0x%x  pstate 0x%08x\n",
           esr, esr >> 26, ctx->far.x, ctx->error_desc, ctx->pstate);
    if (QueryReadable(pc, 4, &mi) && (mi.perm & Perm_X)) {
      Append(b, "instruction 0x%08x\n", *reinterpret_cast<const uint32_t*>(pc));
    }
    MemoryInfo fm;
    u32 page_info = 0;
    if (R_SUCCEEDED(svcQueryMemory(&fm, &page_info, ctx->far.x))) {
      Append(b,
             "far in region 0x%016" PRIx64 "+0x%" PRIx64 " type 0x%x permissions 0x%x\n",
             fm.addr, fm.size, fm.type, fm.perm);
    }
    const uint64_t gm = reinterpret_cast<uint64_t>(RexGmBase());
    if (gm && ctx->far.x >= gm && ctx->far.x < gm + RexGmSize()) {
      Append(b, "far inside the guest memory: 0x%08" PRIx64 "\n", ctx->far.x - gm);
    }
    for (int i = 0; i < 29; ++i) {
      Append(b, "x%-2d 0x%016" PRIx64 "%s", i, ctx->cpu_gprs[i].x, (i % 3 == 2) ? "\n" : "  ");
    }
    Append(b, "fp  0x%016" PRIx64 "  sp  0x%016" PRIx64 "\n", ctx->fp.x, ctx->sp.x);
  }

  // Frame chain: the ELF keeps x29 as the frame pointer (the Atmosphere report of
  // the first abort walked it completely). More reliable than the scan below,
  // which remains as a fallback for when the chain breaks.
  Append(b, "frame chain:\n");
  uint64_t frame = ctx ? ctx->fp.x : stack;
  for (int i = 0; i < 40 && (frame & 7) == 0 && QueryReadable(frame, 16, &mi); ++i) {
    const uint64_t next = reinterpret_cast<const uint64_t*>(frame)[0];
    const uint64_t ret = reinterpret_cast<const uint64_t*>(frame)[1];
    if (ret >= text_lo && ret < text_hi) {
      Append(b, "  #%02d image+0x%" PRIx64 "\n", i, ret - base);
    } else {
      Append(b, "  #%02d 0x%016" PRIx64 "\n", i, ret);
    }
    if (next <= frame) {
      break;
    }
    frame = next;
  }

  ScanStack(b, ctx ? ctx->sp.x : stack, base, text_lo, text_hi);
  Append(b, "\n");
  WriteCrashFile(b.data, b.len);
  // The log's last lines, which its writer thread had not put in the log file yet (log_file_writer).
  static char tail[12288];
  const size_t tail_len = RexLogUnwrittenTail(tail, sizeof(tail));
  if (tail_len) {
    static const char kHead[] = "log lines not yet in the log file (newest last):\n";
    WriteCrashFile(kHead, sizeof(kHead) - 1);
    WriteCrashFile(tail, tail_len);
    WriteCrashFile("\n", 1);
  }
  busy.clear();
}

// libnx runs the handler on this stack, whichever thread faulted (a stack overflow is reported too). Its own is 1 KB;
// the report's paths and formatting need more.
extern "C" {
alignas(16) u8 __nx_exception_stack[0x10000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
u32 __nx_exception_ignoredebug = 1;  // the handler runs even when a debugger is attached
}

// In the same object as ExceptionHandler::Install, which is referenced strongly: libnx's reference is weak and would
// not pull it out of the library. libnx ends the program (svcBreak) when it returns.
extern "C" void __libnx_exception_handler(ThreadExceptionDump* ctx) {
#if defined(REX_CRASH_TRACE)
  RexTraceLine("!! CPU fault", ctx->pc.x, ctx->far.x);
  RexTraceLine("!! CPU fault (lr, esr)", ctx->lr.x, ctx->esr);
#endif
  RexSwitchCrashLog("CPU fault", ctx, ctx->sp.x, ctx->pc.x);
}

// libounce's own ends (a failed check of its own, drako3d's errors: dk::detail::RaiseError) are neither a CPU fault nor
// abort(): they closed the program without a word. Linked with --wrap (app/CMakeLists.txt).
extern "C" {
void __real_diagAbortWithResult(Result res) __attribute__((noreturn));
void __wrap_diagAbortWithResult(Result res) __attribute__((noreturn));
void __wrap_diagAbortWithResult(Result res) {
  char reason[96];
  std::snprintf(reason, sizeof(reason), "diagAbortWithResult 0x%x (module %u, description %u)", res, R_MODULE(res),
                R_DESCRIPTION(res));
#if defined(REX_CRASH_TRACE)
  RexTraceLine("!! diagAbortWithResult", reinterpret_cast<uint64_t>(__builtin_return_address(0)), res);
  auto* frame = static_cast<uint64_t*>(__builtin_frame_address(0));
  for (int i = 0; i < 24; ++i) {
    MemoryInfo mi;
    if ((reinterpret_cast<uint64_t>(frame) & 7) || !QueryReadable(reinterpret_cast<uint64_t>(frame), 16, &mi)) break;
    RexTraceLine("!! called from image+", frame[1] - reinterpret_cast<uint64_t>(&_start), uint64_t(i));
    auto* next = reinterpret_cast<uint64_t*>(frame[0]);
    if (next <= frame) break;
    frame = next;
  }
#endif
  RexSwitchCrashLog(reason, nullptr, reinterpret_cast<uint64_t>(__builtin_frame_address(0)),
                    reinterpret_cast<uint64_t>(__builtin_return_address(0)));
  __real_diagAbortWithResult(res);
}
}

extern "C" void RexSwitchStartCrashTest(void) {
  const int seconds = REXCVAR_GET(switch_crash_test_seconds);
  if (seconds <= 0) {
    return;
  }
  std::thread([seconds] {
    svcSleepThread(int64_t(seconds) * 1000000000ll);
    *reinterpret_cast<volatile uint32_t*>(uintptr_t(0x10)) = 0xDEAD;
  }).detach();
}

namespace rex::arch {

static std::pair<ExceptionHandler::Handler, void*> handlers_[8];

void ExceptionHandler::Install(Handler fn, void* data) {
  for (auto& h : handlers_) {
    if (!h.first) {
      h = {fn, data};
      return;
    }
  }
  assert_always("Too many exception handlers installed");
}

void ExceptionHandler::Uninstall(Handler fn, void* data) {
  for (auto& h : handlers_) {
    if (h.first == fn && h.second == data) {
      h = {nullptr, nullptr};
    }
  }
}

}  // namespace rex::arch

#endif  // REX_PLATFORM_SWITCH2

// ff13 port: the Switch 1 handler's diagnostics that fnxf_xiii's renderer and stall report read. No CPU fault reaches
// this process on kaiHEN: the hook is never called and the fault loop counters stay 0.
extern "C" {
bool (*g_rex_fault_probe_hook)(uint64_t far, uint64_t pc, bool is_write) = nullptr;
volatile uint64_t g_rex_fault_loop_far = 0, g_rex_fault_loop_pc = 0, g_rex_fault_loop_count = 0, g_rex_fault_loop_tick = 0;
volatile uint32_t g_rex_fault_loop_esr = 0;
}
