#pragma once
/* Switch 2, diagnostic build only (cmake -DFF13_CRASH_TRACE=ON): log/trace.txt, 96-byte text lines each written to the
 * SD card before the traced thing runs, so its last lines are where the program died whatever killed it. Quiet until
 * RexTraceArm. Without the option every macro is empty. */
#include <stdint.h>
#if defined(REX_CRASH_TRACE)
#ifdef __cplusplus
extern "C" {
#endif
extern volatile uint8_t g_rex_trace_gen; /* 0: quiet; else the current period (RexTraceArm starts a new one) */
void RexTraceArm(const char* why);
void RexTraceCall(const char* name, uint64_t a, uint64_t b);
void RexTraceLine(const char* what, uint64_t a, uint64_t b);
int RexTraceHot(void); /* the first seconds of a period: everything is written, not only first times */
#ifdef __cplusplus
}
#endif
/* The function's first run in each period; every run (but repeats on the same thread) while the period is
 * REX_TRACE_EVERY, which starts at REX_TRACE_TRIGGER's first run after a zone change and ends by itself. */
#define REX_TRACE_EVERY 255
#define REX_TRACE_TRIGGER "sub_826D36B8" /* the game's Direct3D WorkerDpc: the last thing in the first trace */
#define REX_TRACE_CALL(name, a, b)                                              \
  do {                                                                          \
    static uint8_t rex_trace_seen_ = 0;                                         \
    const uint8_t rex_trace_gen_ = g_rex_trace_gen;                             \
    if (__builtin_expect(rex_trace_gen_ != rex_trace_seen_, 0)) {               \
      if (rex_trace_gen_ != REX_TRACE_EVERY) rex_trace_seen_ = rex_trace_gen_;  \
      if (rex_trace_gen_) RexTraceCall(name, a, b);                             \
    }                                                                           \
  } while (0)
#define REX_TRACE_FIRST_RUN() REX_TRACE_CALL(__func__, (uint32_t)ctx.lr, ctx.r3.u32)
#define REX_TRACE_ARM(why) RexTraceArm(why)
#define REX_TRACE_ARM_AGAIN(why) (g_rex_trace_gen ? RexTraceArm(why) : (void)0)
#define REX_TRACE_HOT(what, a, b) \
  (__builtin_expect(g_rex_trace_gen != 0, 0) && RexTraceHot() ? RexTraceLine(what, a, b) : (void)0)
#else
#define REX_TRACE_FIRST_RUN() ((void)0)
#define REX_TRACE_CALL(name, a, b) ((void)0)
#define REX_TRACE_ARM(why) ((void)0)
#define REX_TRACE_ARM_AGAIN(why) ((void)0)
#define REX_TRACE_HOT(what, a, b) ((void)0)
#endif
