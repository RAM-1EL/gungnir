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
void RexTraceLine(const char* what, uint64_t a, uint64_t b);
int RexTraceHot(void); /* the first seconds of a period: everything is written, not only first times */
#ifdef __cplusplus
}
#endif
/* The function's first run in each period. */
#define REX_TRACE_FIRST_RUN()                                     \
  do {                                                            \
    static uint8_t rex_trace_seen_ = 0;                           \
    const uint8_t rex_trace_gen_ = g_rex_trace_gen;               \
    if (__builtin_expect(rex_trace_gen_ != rex_trace_seen_, 0)) { \
      rex_trace_seen_ = rex_trace_gen_;                           \
      if (rex_trace_gen_) RexTraceLine(__func__, 0, 0);           \
    }                                                             \
  } while (0)
#define REX_TRACE_ARM(why) RexTraceArm(why)
#define REX_TRACE_ARM_AGAIN(why) (g_rex_trace_gen ? RexTraceArm(why) : (void)0)
#define REX_TRACE_HOT(what, a, b) \
  (__builtin_expect(g_rex_trace_gen != 0, 0) && RexTraceHot() ? RexTraceLine(what, a, b) : (void)0)
#else
#define REX_TRACE_FIRST_RUN() ((void)0)
#define REX_TRACE_ARM(why) ((void)0)
#define REX_TRACE_ARM_AGAIN(why) ((void)0)
#define REX_TRACE_HOT(what, a, b) ((void)0)
#endif
