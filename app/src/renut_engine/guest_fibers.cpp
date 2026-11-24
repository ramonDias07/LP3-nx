// lp3-nx: the XDK's SwitchToFiber (guest 0x8330FE30), as host fibers.
//
// Lost Planet 3 runs coroutines on XDK fibers. 0x8330FE30 (reached through the thunk at 0x83300CE8, from the two
// methods at 0x824B24F0 and 0x824B2538) saves the registers into the current fiber's context
// (*(*(r13+256)+356): r1 at +48, lr at +28, r14-r31 at +152.., f14-f31 at +424.., v64-v127 at +1616..), loads
// the target's (r3) and ends in a tail call to KeSetCurrentStackPointers, so the code continues on the other
// fiber's stack at its saved lr. Recompiled code keeps the call chain on the host stack, so a stack switch of the
// guest alone returns into the wrong frame (first PC boot: access violation at guest 0x70460008, in
// sub_824B24F0 after "r1 mirror DIFFERENCE"). Each guest fiber context therefore gets a host fiber, and a switch
// is a switch of host fibers, with the guest registers (the thread's PPCContext) saved and restored around it.
//
// A guest context that was never switched out is a new fiber: its host fiber starts by calling the function at
// the context's saved lr, with r1 and the non-volatile registers the context holds.
//
// Both platforms go through rex::thread::Fiber (sdk/include/rex/thread/fiber.h): Windows fibers on the PC bench, and on
// the Switch (libnx has no fibers, devkitA64 no ucontext) the SDK's own aarch64 switch (sdk/src/core/fiber_switch.cpp:
// x19-x30, sp and d8-d15 saved in assembly, one host stack per fiber).
#include "renut_pch.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

#include <rex/hook.h>
#include <rex/logging.h>

#include <chrono>
#include <thread>

#include <rex/thread/fiber.h>

// The generated code calls sub_8330FE30 (not __imp__): this source names it, so tools/direct_calls.py leaves it weak
// and this hook replaces it. __imp__sub_8330FE30 is the original body, not used.
REX_EXTERN(__imp__KeSetCurrentStackPointers);

namespace {

constexpr uint32_t kThreadFiberOffset = 356;  // *(thread + 356): the current fiber context
constexpr uint32_t kThreadOffsetInPcr = 256;  // *(r13 + 256): the thread object
constexpr size_t kFiberStackBytes = 4u << 20;  // the host stack of a guest fiber (recompiled calls nest on it)

inline uint32_t LoadU32(uint8_t* base, uint32_t ea) {
  uint32_t v;
  std::memcpy(&v, base + ea, 4);
  return __builtin_bswap32(v);
}
inline uint64_t LoadU64(uint8_t* base, uint32_t ea) {
  uint64_t v;
  std::memcpy(&v, base + ea, 8);
  return __builtin_bswap64(v);
}
inline void StoreU32(uint8_t* base, uint32_t ea, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + ea, &v, 4);
}
inline void StoreU64(uint8_t* base, uint32_t ea, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(base + ea, &v, 8);
}

struct Fiber {
  rex::thread::Fiber* host = nullptr;
  std::unique_ptr<PPCContext> saved;  // the thread's registers while this fiber is switched out
  bool started = false;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Fiber*> g_fibers;  // by guest context address
uint32_t g_switches = 0;

struct StartInfo {
  PPCContext* ctx;
  uint8_t* base;
  uint32_t guest_ctx;
  uint32_t thread;
};

// Sets the registers the target context holds and the kernel's stack pointers, as the tail of 0x8330FE30 does.
void LoadGuestContext(PPCContext& ctx, uint8_t* base, uint32_t guest_ctx, uint32_t thread) {
  ctx.r3.u64 = LoadU64(base, guest_ctx + 48);  // the new r1
  ctx.r4.u64 = thread;
  ctx.r5.u64 = LoadU32(base, guest_ctx + 4);
  ctx.r6.u64 = LoadU32(base, guest_ctx + 8);
  ctx.r7.u64 = LoadU32(base, guest_ctx + 12);
  __imp__KeSetCurrentStackPointers(ctx, base);
}

void FiberStart(void* param) {
  std::unique_ptr<StartInfo> info(static_cast<StartInfo*>(param));
  PPCContext& ctx = *info->ctx;
  uint8_t* base = info->base;
  const uint32_t gc = info->guest_ctx;
  // The non-volatile registers of the new context (r14-r31 at +152, 8 bytes each).
  uint64_t* const gprs[] = {&ctx.r14.u64, &ctx.r15.u64, &ctx.r16.u64, &ctx.r17.u64, &ctx.r18.u64, &ctx.r19.u64,
                            &ctx.r20.u64, &ctx.r21.u64, &ctx.r22.u64, &ctx.r23.u64, &ctx.r24.u64, &ctx.r25.u64,
                            &ctx.r26.u64, &ctx.r27.u64, &ctx.r28.u64, &ctx.r29.u64, &ctx.r30.u64, &ctx.r31.u64};
  for (int i = 0; i < 18; ++i)
    *gprs[i] = LoadU64(base, gc + 152 + 8 * i);
  LoadGuestContext(ctx, base, gc, info->thread);
  const uint32_t entry = LoadU32(base, gc + 28);
  REXLOG_INFO("[fiber] new fiber: guest context {:08X} starts at {:08X} with r1={:08X}", gc, entry, ctx.r1.u32);
  // The context's lr is 0x8330FE20 (`mr r3,r31; bl 0x83300CF8; li r3,14; bl <exit>`): the fiber's start stub, which
  // reads r31 (the function) on entry. The recompiled stub keeps r31 in a local that starts at zero, so the stub's
  // two calls are made here: 0x83300CF8 calls r3 with the context's first word as its argument.
  if (entry == 0x8330FE20) {
    ctx.r3.u64 = ctx.r31.u64;
    PPCFunc* run = REX_LOOKUP_FUNC(base, 0x83300CF8);
    run(ctx, base);
  } else {
    REXLOG_WARN("[fiber] unknown start {:08X}: non-volatile registers read on entry will be zero", entry);
    PPCFunc* fn = REX_LOOKUP_FUNC(base, entry);
    fn(ctx, base);
  }
  REXLOG_ERROR("[fiber] the function of fiber {:08X} (entry {:08X}) returned: nothing to return to", gc, entry);
  for (;;)
    std::this_thread::sleep_for(std::chrono::seconds(1));
}

}  // namespace

REX_HOOK_RAW(sub_8330FE30) {
  const uint32_t pcr = ctx.r13.u32;
  const uint32_t thread = LoadU32(base, pcr + kThreadOffsetInPcr);
  const uint32_t cur = LoadU32(base, thread + kThreadFiberOffset);
  const uint32_t target = ctx.r3.u32;
  if (target == cur) {
    REXLOG_WARN("[fiber] switch to the current fiber {:08X}: ignored", cur);
    return;
  }

  Fiber* from;
  Fiber* to;
  bool fresh = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!rex::thread::Fiber::Current())
      rex::thread::Fiber::ConvertCurrentThread();
    auto& f = g_fibers[cur];
    if (!f) {
      f = new Fiber();
      f->started = true;
    }
    from = f;
    from->host = rex::thread::Fiber::Current();
    StoreU64(base, cur + 48, ctx.r1.u64);  // std r1,48(r5): the capture half; the switch back reads it
    from->saved = std::make_unique<PPCContext>();
    std::memcpy(static_cast<void*>(from->saved.get()), static_cast<const void*>(&ctx), sizeof(PPCContext));

    auto& t = g_fibers[target];
    if (!t) {
      t = new Fiber();
      fresh = true;
    }
    to = t;
    if (fresh) {
      auto* info = new StartInfo{&ctx, base, target, thread};
      to->host = rex::thread::Fiber::Create(kFiberStackBytes, FiberStart, info);
      if (!to->host)
        REX_FATAL("Fiber::Create failed");
    }
    if (++g_switches <= 20 || (g_switches % 10000) == 0)
      REXLOG_INFO("[fiber] switch {}: {:08X} -> {:08X}{}", g_switches, cur, target, fresh ? " (new)" : "");
  }

  StoreU32(base, thread + kThreadFiberOffset, target);  // stw r3,356(r4)
  rex::thread::Fiber::SwitchTo(to->host);

  // Back on this fiber: someone switched to `cur`. Its registers as they were at the switch.
  PPCContext* mine = from->saved.get();
  std::memcpy(static_cast<void*>(&ctx), static_cast<const void*>(mine), sizeof(PPCContext));
  LoadGuestContext(ctx, base, cur, thread);
}
