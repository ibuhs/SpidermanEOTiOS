// Spider-Man: Edge of Time: game-specific host code.
//
// Every address belongs to default.xex 0.0.0.2 (title 415608B2, media 13B1B679),
// as pinned in disc-manifest.json.
#include "spidermaneot_pch.h"

#include <rex/logging/log_category.h>

#include <sched.h>
#include <time.h>

#include <chrono>

#include "renderer_options.h"

namespace {
using Clock = std::chrono::steady_clock;

void SleepMicroseconds(long microseconds) {
  const timespec pause = {0, microseconds * 1000};
  nanosleep(&pause, nullptr);
}
}  // namespace

// The XDK Direct3D library waits for the GPU (ring buffer space, fences) in loops that call
// sub_82231CF0 until the GPU has caught up. It pauses with 32 db16cyc instructions, looks for a GPU
// hang, and returns 1 to keep waiting. The pause translates to nothing, so a waiting thread would
// spin a host core. A check that says "keep waiting" yields during the first millisecond of a wait,
// so short waits end as soon as the GPU catches up, and sleeps 0.1 ms at a time after that. A check
// that comes more than 2 ms after the previous one starts a new wait. The same function and fix as
// in Spider-Man: Shattered Dimensions, which has the same engine.
REX_EXTERN(__imp__sub_82231CF0);
REX_HOOK_RAW(sub_82231CF0) {
  thread_local Clock::time_point wait_started;
  thread_local Clock::time_point last_check;
  __imp__sub_82231CF0(ctx, base);
  if (ctx.r3.u32 == 0) {
    return;
  }
  const Clock::time_point now = Clock::now();
  if (now - last_check > std::chrono::milliseconds(2)) {
    wait_started = now;
  }
  last_check = now;
  if (now - wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    SleepMicroseconds(100);
  }
}

// XContentCreate (user, drive name, content, flags, disposition, license mask, overlapped). With an
// overlapped the runtime opens the package after this has returned and reads the drive name only
// then, but the name may be in the caller's stack frame. So the call comes back when the package is
// open, as in Shattered Dimensions and Batman: Arkham City.
REX_EXTERN(__imp__sub_8224A360);
REX_HOOK_RAW(sub_8224A360) {
  constexpr u32 kPending = 997;
  const u32 overlapped = ctx.r9.u32;
  __imp__sub_8224A360(ctx, base);
  if (ctx.r3.u32 != kPending || overlapped == 0) {
    return;
  }
  const auto start = Clock::now();
  while (REX_LOAD_U32(overlapped) == kPending) {
    if (Clock::now() - start > std::chrono::seconds(10)) {
      REXLOG_WARN("XContentCreate did not finish in 10 s");
      break;
    }
    SleepMicroseconds(1000);
  }
}

// Called at every start: Xenith starts a game more than once in one process.
void spidermaneot::ResetGameFixes() {}
