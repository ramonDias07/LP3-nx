/**
 * @file    gpu/render/occlusion.cpp
 */
#include "renut_engine/gpu/banjo_renut_record.h"  // the deko3d command stage: ReportCounter in stream order
#include "renut_engine/gpu/render/occlusion.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <string_view>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include <fmt/format.h>
#include <plume_render_interface.h>
#include <rex/cvar.h>

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/queued.h"
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/d3d/d3d.h"  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): stream 0's fetch constant
#include "renut_engine/gpu/guest/command_buffers.h"
#include "renut_engine/gpu/guest/guest_memory.h"
// lp3-nx (2026-11-27, t25-box-white.md 1.4, GuestBox): FindRecord, ShaderRecord, VertexDeclarationRecord, BoundDeclType
#include "renut_engine/gpu/guest/guest_records.h"
#include "renut_engine/gpu/guest/resources.h"
#include "renut_engine/gpu/render/vertex_format.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/draw.h"  // lp3-nx (2026-11-27, review t24 fix 2): GuestBytesReadable
#include "renut_engine/gpu/render/textures.h"  // TextureFrameLocked: the frame the draw log tests

// lp3-nx (2026-11-26, docs/diag/glow-silhouette-t16.md, Recipe A): the constant 1000 of AnswerOcclusionQuery as a key.
REXCVAR_DEFINE_INT32(lp3_renut_query_samples, 1000, "Banjo/Renut",
                     "lp3-nx: the samples passed that an occlusion query is answered with when it has no real count "
                     "(every query with lp3_renut_occlusion_real off). 1000 is the reference's answer. 1 is a test: "
                     "every lens flare and query-driven glow fades out while nothing is culled (the count is not 0). "
                     "Clamped to 1..100000: 0 would cull everything")
    .range(1, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-26, docs/diag/glow-silhouette-t16.md, Recipe B).
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_real, true, "Banjo/Renut",
                    "lp3-nx (deko3d): occlusion queries are counted by the GPU (its samples-passed counter reported at "
                    "D3DQuery_Issue's BEGIN and END, in draw order) and D3DQuery_GetData answers the count in guest "
                    "pixels, so the game culls what walls hide and its lens flares stop showing through them. A query "
                    "with no host draw, no result within the wait budget or no pool entry is answered "
                    "lp3_renut_query_samples. Off: every query is answered lp3_renut_query_samples, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-26, review H1): the first console build culls nothing on a real 0.
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_min, 0, "Banjo/Renut",
                     "lp3_renut_occlusion_real: the least a real count is answered as. 1: an occluded query answers 1 "
                     "pixel, so lens flares fade behind walls while the game culls no mesh (a wrong 0, from a query "
                     "tested against the wrong depth, would make meshes vanish). 0: the real count, the game culls")
    .range(0, 1000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// (review M1: 2 ms, not 50: results come with the previous frame's fence; a longer wait stalls the game's render thread.)
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_wait_us, 1000000, "Banjo/Renut",
                     "lp3_renut_occlusion_real: the most D3DQuery_GetData waits, in microseconds, for the GPU to reach "
                     "a query's result (the game asks for the frame before's results and the console's GetData waits "
                     "too). It is also the size of the wait allowance, which refills at lp3_renut_occlusion_budget_ms "
                     "a second: a result that is late past the allowance is answered lp3_renut_query_samples. 0: never "
                     "waits. Live")
    .range(0, 1000000);
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_budget_ms, 1000, "Banjo/Renut",
                     "lp3_renut_occlusion_real: the milliseconds a second D3DQuery_GetData may spend waiting for "
                     "results (the rate the allowance of lp3_renut_occlusion_wait_us refills at). Live")
    .range(0, 1000);
// lp3-nx (2026-11-28, bench): live mirrors of the two cvars above (no longer init-only), updated by change callbacks
// (which also fire when lp3.toml is applied at start). AllowanceLocked reads them on every call.
// lp3-nx (2026-12-03): each mirror starts at its cvar's default. A reset to the default fires no callback and a toml
// without the key never did: the game then ran on the mirror's old test value (2000 us / 400 ms / fuzzy 256).
std::atomic<int32_t> g_live_wait_us{1000000};
static const bool g_live_wait_us_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_wait_us", [](std::string_view, std::string_view v) {
    g_live_wait_us.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 1000000),
                         std::memory_order_relaxed);
  });
  return true;
}();
std::atomic<int32_t> g_live_budget_ms{1000};
static const bool g_live_budget_ms_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_budget_ms", [](std::string_view, std::string_view v) {
    g_live_budget_ms.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 1000),
                           std::memory_order_relaxed);
  });
  return true;
}();
// lp3-nx (2026-11-28, bench): the t28 guest-box path as a live switch.
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_guest_box, true, "Banjo/Renut",
                    "lp3-nx: occlusion boxes of vertex-buffer query draws read from guest memory (GuestBox, t28). Off: "
                    "such queries keep the object's count, as before t28. Live");
std::atomic<bool> g_live_guest_box{true};
static const bool g_live_guest_box_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_guest_box", [](std::string_view, std::string_view v) {
    g_live_guest_box.store(v == "true", std::memory_order_relaxed);
  });
  return true;
}();
// lp3-nx (2026-11-28, t42-early-occlusion.md): a live switch, as for guest_box.
// lp3-nx (2026-12-03): default true. The mirror below started true while the cvar said false, and no shipped toml has
// the key: early submit has been ON in every build since the mirror (t61 and v0.1 were measured with it). The cvar
// now says what runs.
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_early_submit, true, "Banjo/Renut",
                    "lp3_renut_occlusion_real (deko3d): after the game's occlusion query batch (the first draw, clear or "
                    "resolve outside a query after an END) the command list holding it goes to the GPU at once, as at a game "
                    "kick (its fills first), at most 3 times a frame; and a GetData that starts waiting for a count whose "
                    "list is not yet submitted sends it. The GPU then reaches the queries before the present, so the next "
                    "frame's GetData waits less. Same commands, same order, exact counts. Live");
std::atomic<bool> g_live_early_submit{true};
static const bool g_live_early_submit_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_early_submit", [](std::string_view, std::string_view v) {
    g_live_early_submit.store(v == "true", std::memory_order_relaxed);
  });
  return true;
}();
// lp3-nx (2026-11-26, docs/diag/stalls-t20.md 4.3 Option A, lights-t20.md Fix 2): test 20 waited 205 s in GetData
// (about 22.7 ms a frame) and 1341 waits ran the whole 50 ms only to answer the "fully visible" fallback. A late result
// repeats the object's last real count instead, one frame late like the console's buffered queries.
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_stale, false, "Banjo/Renut",
                    "lp3_renut_occlusion_real: a query whose result is not ready is answered the last real count of the "
                    "same query object, when that count is at most 2 frames old, with no wait; a wait that runs out "
                    "answers the last real count of any age, the fallback only when the object has none. Only an "
                    "object with no recent count waits (lp3_renut_occlusion_wait_us). UE3 pools its query objects, so "
                    "a count can be another primitive's for a frame (lp3_renut_occlusion_min 1 culls no mesh by it)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, docs/diag/visual-t22.md F1): a query the game queued no draw for counts 0 on the console.
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_empty_zero, false, "Banjo/Renut",
                    "lp3_renut_occlusion_real: a query for which the game queued no draw between D3DQuery_Issue's BEGIN "
                    "and END is answered occluded (lp3_renut_occlusion_min), as the console counts no pixel for it, "
                    "not lp3_renut_query_samples. A query whose draws the host dropped keeps the fallback. Draws through "
                    "an entry Renut does not hook (D3DDevice_BeginIndexedVertices) are not seen: with "
                    "lp3_renut_occlusion_min 0 such a query would cull. Off: the fallback, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, visual-t22.md F2): UE3 pools its query objects, so a count kept by the object's address can be
// another primitive's.
REXCVAR_DEFINE_BOOL(lp3_renut_occlusion_stale_by_box, true, "Banjo/Renut",
                    "lp3_renut_occlusion_stale: a late query is answered the last real count of the same occlusion box "
                    "(the extents of the first draw's stream-0 vertices, and a centre within the box's size), not of the "
                    "same query object, whose address UE3 hands to other primitives. A box with no count of its own "
                    "waits or gets the fallback, as an object with none. A query with no box (no Draw*UP or "
                    "Begin*Vertices draw) keeps the object's count. Off: by the object, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, visual-t22.md F3).
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_stale_max_frames, 4, "Banjo/Renut",
                     "lp3_renut_occlusion_stale: the oldest last real count, in frames, a late query is answered with; "
                     "an older one is not used and the query is answered occluded (lp3_renut_occlusion_min), so a source "
                     "that became covered loses its glow within that many frames. 0: any age, as before")
    .range(0, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, lp3_renut_occlusion_stale_min, docs/diag/popping-t23.md P1 / 2.1): with lp3_renut_occlusion_min 0
// test 23 popped: a stale count kept by the pooled address (often another primitive's 0) and every too-old answer (0)
// let UE3 cull visible meshes. Only the query's own fresh count may answer 0.
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_stale_min, 1, "Banjo/Renut",
                     "lp3_renut_occlusion_stale: the least a late answer is answered as, in guest pixels (as "
                     "lp3_renut_occlusion_min): a stale count (with no wait or after the wait ran out) and a count too "
                     "old (lp3_renut_occlusion_stale_max_frames). A query's own fresh count keeps "
                     "lp3_renut_occlusion_min. 1: no mesh is culled by a count that is not its own, a covered flare "
                     "stays dark (1 pixel). 0: as test 23")
    .range(0, 1000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, lp3_renut_occlusion_box_zero_frames, docs/diag/t24-light-fire.md L1 / 1.3 (a)): test 24's lights
// through bodies were late zeros lifted to stale_min (206 314 in the session). A count kept by the query's own occlusion
// box is its own primitive's (t23's popping came from another primitive's 0 on a pooled address), so a recent one is
// answered as it is.
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_zero_frames, 2, "Banjo/Renut",
                     "lp3_renut_occlusion_stale_by_box: a late query whose own occlusion box has a real count at most "
                     "this many frames old is answered that count as it is, 0 included (lp3_renut_occlusion_stale_min "
                     "does not lift it), so a covered lens flare stays dark. A count kept by the query object's address "
                     "and a count too old keep the stale_min floor. The boxes of vertex-buffer query draws (UE3's, "
                     "read from guest memory) are made only with this key above 0. At most 2 (the age a late query "
                     "is answered at once, with no wait); larger values are taken as 2. 0: no such boxes and every "
                     "late answer floored, as test 24")
    .range(0, 100)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-28, box lag): the GPU-bound console answered every hidden flare 1 pixel (a late own-box count was
// 3 or more frames old, so it fell back to the floored address count).
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_lag_frames, 30, "Banjo/Renut",
  "lp3_renut_occlusion_box_zero_frames: a late query whose own (vertex-buffer) box has a real count older than "
  "box_zero_frames but at most this many frames old is answered that count at once, unfloored, with no wait, when the "
  "box never counted more than lp3_renut_occlusion_box_lag_pixels (a flare source, not a mesh). 0: off, as test 30. Live")
  .range(0, 30);
std::atomic<int32_t> g_live_box_lag{30};  // t35: 30 (test 34, bench 10)
static const bool g_live_box_lag_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_box_lag_frames", [](std::string_view, std::string_view v) {
    g_live_box_lag.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 30), std::memory_order_relaxed);
  });
  return true;
}();
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_lag_pixels, 0, "Banjo/Renut",
  "lp3_renut_occlusion_box_lag_frames: the largest count (guest pixels) a box may ever have had to be answered a lagged "
  "count unfloored; bigger boxes (meshes) keep the stale_min floor. 0: any size. Live")
  .range(0, 1000000);
std::atomic<int32_t> g_live_box_lag_px{0};  // t35: any size (test 34, bench 10)
static const bool g_live_box_lag_px_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_box_lag_pixels", [](std::string_view, std::string_view v) {
    g_live_box_lag_px.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 1000000),
                            std::memory_order_relaxed);
  });
  return true;
}();
// lp3-nx (2026-11-28, t36-box-miss.md): lights still leaked up close: a late answer of a guest box with no (state 2) or an
// old (state 4) box count fell back to the address's count floored at stale_min 1, turning a hidden 0 into 1.
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_small_unfloor_pixels, 256, "Banjo/Renut",
  "lp3_renut_occlusion_stale_min: a late answer of a vertex-buffer box with no count (or only one older than "
  "box_lag_frames) falls back to its address's last real count; when that address never counted more than this many "
  "guest pixels (a flare source, not a mesh) the count is answered as it is, 0 included, without the stale_min floor. "
  "0: off (always floored). Live")
  .range(0, 1000000);
std::atomic<int32_t> g_live_small_unfloor_px{256};  // t36: 256 (bench 11)
static const bool g_live_small_unfloor_px_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_small_unfloor_pixels", [](std::string_view, std::string_view v) {
    g_live_small_unfloor_px.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 1000000),
                                  std::memory_order_relaxed);
  });
  return true;
}();
// lp3-nx (2026-11-28, t37-box-fuzzy.md): a light on a moving mesh changes its box's shape hash every frame, so its box never
// finds its count (state 2). On a miss, look for a recent small box of about the same size near the same place.
REXCVAR_DEFINE_INT32(lp3_renut_occlusion_box_fuzzy_pixels, 0, "Banjo/Renut",
  "lp3_renut_occlusion_box_lag_frames: a guest box with no count of its exact shape is answered, unfloored, the count of "
  "the nearest recent box (within box_lag_frames) of about the same size (reach 0.67..1.5x) and place that never counted "
  "more than this many guest pixels (a flare source, not a mesh). 0: off. Live")
  .range(0, 1000000);
std::atomic<int32_t> g_live_box_fuzzy_px{0};  // t39: on again with the strict match (t37 loose: objects vanished); bench 12
static const bool g_live_box_fuzzy_px_reg = [] {
  rex::cvar::RegisterChangeCallback("lp3_renut_occlusion_box_fuzzy_pixels", [](std::string_view, std::string_view v) {
    g_live_box_fuzzy_px.store(std::clamp<int32_t>(std::atoi(std::string(v).c_str()), 0, 1000000),
                              std::memory_order_relaxed);
  });
  return true;
}();

namespace renut::gpu {
// render/draw.cpp (no header declares it; State().mutex held): whether the draw log takes the frame (its bursts).
bool DrawLogFrameLocked(uint64_t frame);
}  // namespace renut::gpu

namespace renut::gpu::occlusion {

std::atomic<bool> g_counting{false};
std::atomic<uint32_t> g_queued{0};
// lp3-nx (2026-11-28, t41-begin-indexed-vertices.md): the 10 s line's BeginIndexedVertices draws, all and inside a query.
std::atomic<uint64_t> g_begin_indexed_draws{0}, g_begin_indexed_in_query{0};
bool g_drawing = false;
// lp3-nx (2026-11-28, t42-early-occlusion.md): set by Issue(END) (marked), cleared by the first queued draw / clear / resolve outside a query.
std::atomic<bool> g_end_armed{false};

namespace {

using Clock = std::chrono::steady_clock;

constexpr u32 kPairs = 1024;       // queries a frame slot (about 25 a frame in the cave of test 15)
[[maybe_unused]] constexpr u32 kSamplesPassed = 2;  // DkCounter_SamplesPassed
constexpr size_t kMaxRecords = 16384;
constexpr u32 kDeadAfter = 256;  // queries whose lists ran with no report written, none ever written: the feature is off

// Why a query has no real answer (kReal: it has, or may still get, one).
// lp3-nx (2026-11-27, visual-t22.md F1, lp3_renut_occlusion_empty_zero): kGameNoDraw, the game queued no draw for it
// (answered occluded, not the fallback); kNoDraw stays the host's side (its draws were dropped).
// lp3-nx (2026-11-28, t41-begin-indexed-vertices.md): kGameQueuedNone, the game queued none (Issue END, g_queued == 0) with
// lp3_renut_occlusion_empty_zero off: told apart from kNoDraw, the host recorded none (EndMarkLocked, ended.draws == 0).
enum Why : uint8_t { kReal, kNoDraw, kNotReady, kNoSlot, kUnproven, kDisabled, kOther, kGameNoDraw, kGameQueuedNone, kWhyCount };
enum Phase : uint8_t { kIdle, kBegun, kEnded };

// lp3-nx (2026-11-27, visual-t22.md F2, lp3_renut_occlusion_stale_by_box): a query's occlusion box, from its first
// draw's vertices: 'shape' hashes the extents (each kept to 7 mantissa bits, under 1 % apart) and the vertex count,
// which stay while the primitive moves; two boxes of one shape are told apart by their centres (within 'reach', the
// box's largest extent).
struct Box {
  bool on = false;
  u32 shape = 0;
  float centre[3] = {};
  float reach = 0.0f;
  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): made from guest vertex buffers (GuestBox; t25-box-white.md 1.4: the
  // declaration's POSITION1/2 of UE3's box VS): a miss keeps the address's count, as test 24 answered these queries.
  bool guest = false;
};

// lp3-nx (2026-11-26, lp3_renut_occlusion_stale): an earlier issue of the object whose count is not in Record::prev_*
// yet: the game issued the object again before its result came. Its pool entry is read when the GPU has written it
// (HarvestLocked), until its frame slot is collected. Under g_mutex.
struct Pend {
  bool on = false;
  bool marked = false;  // the render thread recorded its END: slot .. host_samples are its
  uint64_t issue = 0;
  uint64_t frame = 0;  // g_frames at its Issue(BEGIN)
  u32 slot = 0, pair = 0;
  uint64_t epoch = 0;
  u32 numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1;
  Box box;  // lp3-nx (2026-11-27, lp3_renut_occlusion_stale_by_box): its issue's box
  // lp3-nx (2026-11-27, review t24 fix 1): carried over a record whose own count was newer (Record::counted): its count
  // is for its box only, never the object's prev_* (it is older than what they held).
  bool box_only = false;
};

// What is known of a guest query object's latest issue, by its address. Under g_mutex.
struct Record {
  uint64_t issue = 0;     // the serial of the game's latest Issue(BEGIN) on it
  Phase phase = kIdle;    // the game's side
  Why why = kReal;        // set: this issue is answered the fallback
  bool marked = false;    // the render thread recorded its END: slot .. host_samples are this issue's
  bool done = false;      // 'samples' is its count (CollectLocked)
  bool answered = false;  // GetData had 'answer' ('real')
  bool real = false;
  u32 slot = 0, pair = 0;
  uint64_t epoch = 0;
  uint64_t list_gen = 0;  // lp3-nx (2026-11-28, t42-early-occlusion.md): the generation of the list holding the END
  u32 draws = 0;
  u32 numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1;
  uint64_t samples = 0;  // host samples
  u32 answer = 0;
  // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): the object's last real count, carried across Issue(BEGIN)'s reset
  // (also kept with the key off: the 10 s line's address stability).
  uint64_t frame = 0;      // g_frames at this issue's BEGIN
  bool counted = false;    // this issue's own count is in prev_* (answered real, not stale)
  bool prev_valid = false;
  u32 prev_answer = 0;     // in guest pixels, as answered
  u32 peak = 0;            // lp3-nx (2026-11-28, t36-box-miss.md): the largest real count this address ever stored; never decays
  uint64_t prev_frame = 0;  // the frame of the issue it counted
  Pend pend;
  Box box;  // lp3-nx (2026-11-27, lp3_renut_occlusion_stale_by_box): this issue's box (Issue(END)), not carried over
};

// lp3-nx (2026-11-28, box lag): the box and scale of one pair's issue, kept so its count is stored at collection.
struct PairBox {
  bool on = false;
  Box box;
  uint64_t frame = 0;
  u32 numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1;
};

// A frame slot's pool: two 16-byte reports a query (the counter, then the GPU's time: 0 until written).
struct Slot {
  std::unique_ptr<plume::RenderQueryPool> pool;
  volatile uint64_t *words = nullptr;
  bool tried = false;
  u32 used = 0;        // pairs taken since the slot was collected (written under g_mutex)
  uint64_t epoch = 1;  // bumped when they are given up
  std::array<u32, kPairs> query{};
  std::array<uint64_t, kPairs> issue{};
  // lp3-nx (2026-11-28, box lag): the box of each pair's issue, stored at collection (declared in Slot: PairBox).
  std::array<PairBox, kPairs> boxes{};
};

// The query between its marks. State().mutex.
struct Open {
  bool on = false, valid = false;
  u32 query = 0;
  uint64_t issue = 0;
  u32 slot = 0, pair = 0;
  uint64_t epoch = 0;
  u32 draws = 0;
  u32 numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1;
};

std::mutex g_mutex;  // the records, the slots' entries, the game's side below; taken after State().mutex, never before
std::unordered_map<u32, Record> g_records;
Slot g_slots[kFramesInFlight];
Open g_open;
bool g_game_open = false;  // the game's side: the query between its Issue(BEGIN) and Issue(END)
u32 g_game_query = 0;
uint64_t g_game_issue = 0;
// lp3-nx (2026-11-27, lp3_renut_occlusion_stale_by_box): the open query's box (NoteQueuedBox), for g_game_box_issue.
Box g_game_box;
uint64_t g_game_box_issue = 0;
// The last real counts by box: kBoxSets sets of kBoxWays (a set by the shape), the oldest way of a full set replaced.
// 1024 entries of 32 bytes. Under g_mutex.
struct BoxCount {
  bool used = false;
  u32 shape = 0;
  float centre[3] = {};
  float reach = 0.0f;
  u32 answer = 0;       // in guest pixels, as answered
  uint64_t frame = 0;   // g_frames at the BEGIN of the issue it counted
  u32 peak = 0;         // lp3-nx (2026-11-28, box lag): the largest count this box ever had (a flare's is small)
};
// lp3-nx (2026-11-28, box lag): 512 x 8 (was 256 x 4), fewer misses from same-shape boxes evicting each other.
constexpr u32 kBoxSets = 512, kBoxWays = 8;
BoxCount g_box_counts[kBoxSets][kBoxWays];
uint64_t g_issue = 0;
double g_allowance_us = -1.0;  // the wait allowance (a bucket: lp3_renut_occlusion_wait_us deep)
Clock::time_point g_allowance_at;

std::atomic<bool> g_proven{false};  // the counter gave a count above 0
// The GPU writes no report at all (kDeadAfter): every query is answered the fallback for the rest of the run, with no
// marks and no waits (each answer would wait its whole allowance for nothing).
std::atomic<bool> g_dead{false};
std::atomic<bool> g_report_seen{false};
u32 g_reports_missing = 0;  // State().mutex
// The 10 s line's.
std::atomic<uint64_t> g_issued{0}, g_real{0}, g_occluded{0}, g_fallback[kWhyCount], g_waited_us{0}, g_waits{0},
    g_longest_us{0};
// lp3-nx (2026-11-26, docs/diag/stalls-t20.md 5.1): the 10 s line's wait histogram (<1, 1-4, 4-8, 8-16, 16-33, 33 ms
// and over, ran out), the waits whose END mark the render thread had / had not recorded when they began ([1]: those that
// ran out), the stale answers (lp3_renut_occlusion_stale: with no wait / after a wait ran out), the late counts kept for
// them, and the consecutive real answers of one address (pairs; within 2x of each other).
constexpr u32 kWaitBuckets = 7;
constexpr uint64_t kStaleFrames = 2;  // the oldest count a not-ready query is answered with, in frames, before it waits
std::atomic<uint64_t> g_wait_hist[kWaitBuckets], g_wait_marked[2], g_wait_unmarked[2], g_stale{0}, g_stale_late{0},
    g_harvested{0}, g_pairs{0}, g_pairs_close{0};
// lp3-nx (2026-11-27, visual-t22.md F1-F3): the 10 s line's empty queries answered occluded, the late answers whose box
// had a count / had none, the late queries with no box, and the counts too old to answer with.
std::atomic<uint64_t> g_empty{0}, g_box_hits{0}, g_box_misses{0}, g_box_none{0}, g_stale_old{0};
// lp3-nx (2026-11-27, popping-t23.md 2.1): the 10 s line's late answers (stale or too old) raised to
// lp3_renut_occlusion_stale_min.
std::atomic<uint64_t> g_stale_lifted{0};
// lp3-nx (2026-11-28, t36-box-miss.md): the 10 s line's late answers left unfloored (small address peak) / of them 0, and
// the ones still lifted by box state (2 miss, 4 too old, other: no box).
std::atomic<uint64_t> g_small_unfloored{0}, g_small_unfloored_zero{0}, g_lift_miss{0}, g_lift_old{0}, g_lift_nobox{0};
// lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): the 10 s line's boxes made (the query's first draw: from its Draw*UP /
// Begin*Vertices copy, from its stream-0 vertex buffer in guest memory, none: not readable or not positions), and the
// box hits answered their own count unfloored (lp3_renut_occlusion_box_zero_frames) / of them below stale_min.
std::atomic<uint64_t> g_boxes_up{0}, g_boxes_guest{0}, g_boxes_none{0}, g_box_own{0}, g_box_own_zero{0};
// lp3-nx (2026-11-28, box lag): the 10 s box lag line's: lagged own-box answers (of them 0), lagged but too big (floored),
// counts stored at collection, and the box count's age at lookup (0..7, 8 and over).
std::atomic<uint64_t> g_box_lag{0}, g_box_lag_zero{0}, g_box_lag_big{0}, g_box_slot_stored{0}, g_box_age_hist[9];
// lp3-nx (2026-11-28, box lag): the too big (floored) answers by the box's peak: <=128, <=256, <=1024, <=4096, <=16384, more.
std::atomic<uint64_t> g_box_lag_big_peak[6];
// lp3-nx (2026-11-28, t37-box-fuzzy.md): the 10 s box lag line's fuzzy lookups tried (misses with the cvar on), found, and
// of them answered 0.
std::atomic<uint64_t> g_fuzzy_tried{0}, g_fuzzy_found{0}, g_fuzzy_zero{0};
// lp3-nx (2026-11-28, t40-fuzzy-medium.md): why a fuzzy try found nothing: none even loose, nearest loose fails peak / age /
// ratio / distance (first failing test in that order).
enum FuzzyReject : u32 { kFuzzyNone, kFuzzyPeak, kFuzzyAge, kFuzzyRatio, kFuzzyDistance, kFuzzyRejectCount };
std::atomic<uint64_t> g_fuzzy_reject[kFuzzyRejectCount];
// lp3-nx (2026-11-27, docs/diag/t25-box-white.md 1.4): the 10 s boxes line's reasons a vertex-buffer query draw made no
// box (GuestBox; each also counted in g_boxes_none): not UE3's box VS, vertex count / start not whole boxes (36 each, 1-8
// boxes), no declaration record bound, no POSITION1 / POSITION2 element (or its stream out of range), not FLOAT3/FLOAT4
// with xyz in order, stride / range (0 stride, element past it, past the fetch constant's size or physical memory),
// uncommitted pages, a value not finite (or the box at 1e7 or more).
enum BoxWhy : u32 {
  kBoxNotUe3,
  kBoxCount,
  kBoxNoDecl,
  kBoxNoElement,
  kBoxNotFloat3,
  kBoxRange,
  kBoxUnreadable,
  kBoxNotFinite,
  kBoxWhyCount
};
std::atomic<uint64_t> g_box_why[kBoxWhyCount];
// Frames (CollectLocked runs once a Swap), the age of a count. Read by the game threads.
std::atomic<uint64_t> g_frames{1};
// lp3-nx (2026-11-28, t42-early-occlusion.md): early submits: at most kEarlyPerFrame a frame (g_early_frame: the frame g_early_in_frame counts), the 10 s line's
// requests (0 after a batch, 1 by a wait), capped ones, results of KickLocked, waits whose END list was not yet
// submitted, and the waits by mode (0 early submit off, 1 on): microseconds and count.
constexpr u32 kEarlyPerFrame = 3;
std::atomic<uint64_t> g_early_frame{0};
std::atomic<u32> g_early_in_frame{0};
std::atomic<uint64_t> g_early_req[2], g_early_capped{0}, g_early_result[kEarlyResultCount], g_wait_unsub{0},
    g_wait_by_mode_us[2], g_waits_by_mode[2];
// lp3-nx (2026-11-26, lights-t20.md I3): the draw log takes the render thread's frame (render/draw.cpp's bursts): every
// answer gets a line, up to kBurstLines a burst. Set by the marks (State().mutex), read by Answer.
constexpr uint32_t kBurstLines = 1024;
std::atomic<bool> g_burst{false};
std::atomic<uint32_t> g_burst_lines{0};

bool RealOn() {
#if defined(PLUME_DEKO3D)
  static const bool on = REXCVAR_GET(lp3_renut_occlusion_real) && IsDeko3D();
  return on;
#else
  return false;  // no samples-passed report on the other back ends: the fallback, as before
#endif
}

u32 Be32(const u8 *p) { return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | u32(p[3]); }

// g_mutex held.
void FailLocked(u32 query, uint64_t issue, Why why) {
  const auto it = g_records.find(query);
  if (it != g_records.end() && it->second.issue == issue && it->second.why == kReal)
    it->second.why = why;
}

bool StaleOn() {
  static const bool on = REXCVAR_GET(lp3_renut_occlusion_stale);
  return on;
}

// Host samples to guest pixels: the game compares the count with its own 1280x720 view. Rounded up, so a visible pixel
// never becomes 0; at least lp3_renut_occlusion_min.
u32 GuestPixels(uint64_t host, u32 numerator, u32 denominator, u32 guest_samples, u32 host_samples) {
  const uint64_t n = host * denominator * denominator * guest_samples;
  const uint64_t d = uint64_t(numerator) * numerator * host_samples;
  static const u32 least = u32(REXCVAR_GET(lp3_renut_occlusion_min));
  return std::max(u32(std::min<uint64_t>((n + d - 1) / d, 0x7FFFFFFFu)), least);
}

// lp3-nx (2026-11-27, visual-t22.md F1/F3): the answer of an occluded query, lp3_renut_occlusion_min.
u32 OccludedAnswer() { return GuestPixels(0, 1, 1, 1, 1); }

// lp3-nx (2026-11-27, popping-t23.md 2.1): the least a late answer (stale, too old) is, in guest pixels: applied to
// the answer as GuestPixels applies lp3_renut_occlusion_min, after the host-to-guest scaling.
u32 StaleMin() {
  static const u32 least = u32(std::clamp<int32_t>(REXCVAR_GET(lp3_renut_occlusion_stale_min), 0, 1000));
  return least;
}

bool EmptyZeroOn() {
  static const bool on = REXCVAR_GET(lp3_renut_occlusion_empty_zero);
  return on;
}

// lp3-nx (2026-11-27, visual-t22.md F2): by box only with the stale answers on (it changes only them).
bool StaleByBoxOn() {
  static const bool on = REXCVAR_GET(lp3_renut_occlusion_stale_by_box) && StaleOn();
  return on;
}

// lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): 0, none answered unfloored. (review t24 fix 4) At most kStaleFrames:
// an older box count would only be answered after a wait ran out, a wait test 24 did not have for these queries.
uint64_t BoxZeroFrames() {
  static const uint64_t frames = uint64_t(
      std::clamp<int32_t>(REXCVAR_GET(lp3_renut_occlusion_box_zero_frames), 0, int32_t(kStaleFrames)));
  return frames;
}

// lp3-nx (2026-11-28, box lag): live, 0..8; 0 off.
uint64_t BoxLagFrames() {
  return uint64_t(std::clamp<int32_t>(g_live_box_lag.load(std::memory_order_relaxed), 0, 30));
}

// lp3-nx (2026-11-28, box lag): 0, any size.
u32 BoxLagPixels() {
  return u32(std::clamp<int32_t>(g_live_box_lag_px.load(std::memory_order_relaxed), 0, 1000000));
}
// lp3-nx (2026-11-28, t36-box-miss.md): 0 off, else the largest address peak (guest pixels) that is not floored.
u32 SmallUnfloorPixels() {
  return u32(std::clamp<int32_t>(g_live_small_unfloor_px.load(std::memory_order_relaxed), 0, 1000000));
}
// lp3-nx (2026-11-28, t37-box-fuzzy.md): 0 off, else the largest box peak (guest pixels) a fuzzy match may have.
u32 BoxFuzzyPixels() {
  return u32(std::clamp<int32_t>(g_live_box_fuzzy_px.load(std::memory_order_relaxed), 0, 1000000));
}

// lp3-nx (2026-11-27, visual-t22.md F3): 0, any age.
uint64_t StaleMaxFrames() {
  static const uint64_t frames =
      uint64_t(std::clamp<int32_t>(REXCVAR_GET(lp3_renut_occlusion_stale_max_frames), 0, 100000));
  return frames;
}

// lp3-nx (2026-11-27, visual-t22.md F2): the box of 'bytes' of big-endian vertices, 'stride' apart, the first three
// floats of each its position (up to 256 vertices: the first box of a batch and more). None for a stride under 12 bytes,
// fewer than 3 vertices, or a value that is not a finite float under 1e7 (not a position: another layout).
Box MakeBox(const u8 *vertices, size_t bytes, u32 stride) {
  Box box;
  if (!vertices || stride < 12)
    return box;
  const size_t count = std::min<size_t>(bytes / stride, 256);
  if (count < 3)
    return box;
  float lo[3] = {}, hi[3] = {};
  for (size_t i = 0; i < count; ++i) {
    const u8 *p = vertices + i * stride;
    for (u32 c = 0; c < 3; ++c) {
      const float v = std::bit_cast<float>(Be32(p + 4 * c));
      if (!std::isfinite(v) || std::fabs(v) >= 1e7f)
        return box;
      lo[c] = i ? std::min(lo[c], v) : v;
      hi[c] = i ? std::max(hi[c], v) : v;
    }
  }
  uint32_t h = 2166136261u;  // FNV-1a over the extents' top 16 bits and the count
  auto mix = [&h](u32 w) {
    for (u32 b = 0; b < 4; ++b) {
      h ^= (w >> (8 * b)) & 0xFFu;
      h *= 16777619u;
    }
  };
  float reach = 0.0f;
  for (u32 c = 0; c < 3; ++c) {
    const float extent = hi[c] - lo[c];
    mix(std::bit_cast<u32>(extent) >> 16);
    box.centre[c] = 0.5f * (lo[c] + hi[c]);
    reach = std::max(reach, extent);
  }
  mix(u32(count));
  box.on = true;
  box.shape = h;
  box.reach = std::max(reach, 1e-3f);
  return box;
}

// lp3-nx (2026-11-27, docs/diag/t25-box-white.md 1.4): test 25's GuestBox read 36 "positions" of stream 0 and never
// made a box (545 974 query draws, none). UE3 draws its occlusion query boxes in batches with VS 75B5565FBC0392F8: its
// literal c254.y = 1/36 gives box b = floor(vertex / 36) (the guest vertex index: gl_VertexID + the draw's first vertex),
// and every input is a bound fetch (the declaration's element: stream, offset, type; render/draw.cpp
// DescribeBoundFetches). Its GLSL (glsl_opt and the pak, the same): position.xyz = POSITION0 (a FLOAT3 corner table,
// picked through POSITION3's UBYTE4 index table) * POSITION2[b] + POSITION1[b], w = 1. The corner table's range ([-1, 1]
// or [0, 1]) is in a static buffer, not in the shader: the box is taken as POSITION1 +- |POSITION2|, which holds the
// primitive's box either way. It is only a key (BoxFindLocked: the same primitive, the same box frame to frame), never
// drawn.
constexpr uint64_t kUe3BoxVs = 0x75B5565FBC0392F8ull;
constexpr u32 kUe3BoxVertices = 36;
// One query, one draw, its boxes all: in test 25's drawlog this VS drew 4208 draws of 36 vertices and 61 of 72-288 (2-8
// boxes, none above 288), and every query had 0 or 1 draw (its bursts). So a draw of k boxes is one query (UE3's batched
// queries of small primitives) and its count is of the union of the k boxes: the box is that union (MakeBox's extents
// over all of them). More than 8 boxes, or a draw that is not whole boxes: no box (kBoxCount).
constexpr u32 kUe3MaxBoxes = 8;
constexpr u8 kDeclUsagePosition = 0;  // D3DDECLUSAGE_POSITION

// The first three words of element 'e' of vertex 'index' of its stream, swapped as the GPU's vfetch would into floats.
// As render/draw.cpp GetStreamSource / DescribeBoundFetches take a bound element: the stream's fetch constant
// VertexFetch[d3d::StreamFetchIndex(stream)] in the device's _D3DConstants (word 0 the GPU (physical) address, word 1
// bits 2-25 the size in bytes and bits 0-1 the endian swap: 0 none, 1 8in16, 2 8in32, 3 16in32), the stride from
// kDeviceOffsetStreamStrides (a byte, stride / 4: a device declaration has no shader strides), the element's offset in
// dwords; read through the vertex buffer's CPU address when the stream's buffer header holds the fetch constant's
// address (where the game wrote it), as GetStreamSource reads it. False ('why' set) for a stream out of range, a stride
// of 0 or under the element's end, a range past the fetch constant's size or physical memory (512 MB), uncommitted
// pages, a value that is not a finite float under 1e7.
bool ReadFloat3(const u8 *device, const GuestVertexElement &e, u32 index, float out[3], u32 &why,
                const u32 (&bind_strides)[d3d::kMaxStreams]) {
  const u32 stream = u32(e.Stream);
  if (stream >= d3d::kMaxStreams) {
    why = kBoxNoElement;
    return false;
  }
  const u32 fetch = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexFetch)) +
                    u32(sizeof(d3d::VertexFetchConstant)) * d3d::StreamFetchIndex(stream);
  static_assert(d3d::kDeviceOffsetStreamStrides + d3d::kMaxStreams <= d3d::kDeviceSnapshotSize &&
                d3d::kDeviceOffsetStreamSources + 4 * d3d::kMaxStreams <= d3d::kDeviceSnapshotSize);
  const u32 w0 = Be32(device + fetch), w1 = Be32(device + fetch + 4);
  // lp3-nx (t28): under a Bind its stride first, the device's only when it has none (draw.cpp GetStreamSource with
  // shader_strides = bound_strides: the GPU uses the bound strides whatever SetStreamSource was given).
  u32 stride = bind_strides[stream];
  if (!stride)
    stride = u32(device[d3d::kDeviceOffsetStreamStrides + stream]) * 4u;
  const u32 offset = u32(e.Offset) & ~3u;
  const u32 base = w0 & ~3u, size = w1 & 0x3FFFFFCu, endian = w1 & 3u;
  const uint64_t begin = uint64_t(index) * stride + offset;
  if (!base || !stride || offset + 12 > stride || begin + 12 > size ||
      uint64_t(base & 0x1FFFFFFFu) + begin + 12 > 0x20000000ull) {
    why = kBoxRange;
    return false;
  }
  const u8 *data = GuestPhysicalPtr<const u8>(base);
  const auto *vb = GuestPtr<const d3d::VertexBuffer>(Be32(device + d3d::kDeviceOffsetStreamSources + 4 * stream));
  if (vb && GuestBytesReadable(reinterpret_cast<const u8 *>(vb), sizeof(d3d::VertexBuffer))) {
    const u32 cpu_base = u32(vb->Format.dword[0]) & ~3u;
    const u32 gpu_base = d3d::CpuToGpuAddress(cpu_base);
    if (cpu_base >= 0x20000000u && base >= gpu_base && base - gpu_base < (u32(vb->Format.dword[1]) & 0x3FFFFFCu) &&
        uint64_t(cpu_base) + (base - gpu_base) + begin + 12 <= 0x100000000ull)
      data = GuestPtr<const u8>(cpu_base + (base - gpu_base));
  }
  const u8 *src = data + begin;
  // (review t24 fix 2: committed memory only, render/draw.cpp's page-table check.)
  if (!GuestBytesReadable(src, 12)) {
    why = kBoxUnreadable;
    return false;
  }
  for (u32 c = 0; c < 3; ++c) {
    u32 raw;
    std::memcpy(&raw, src + 4 * c, 4);  // the bytes in memory order (little-endian load)
    const u32 v = endian == 2   ? __builtin_bswap32(raw)
                  : endian == 1 ? ((raw & 0x00FF00FFu) << 8) | ((raw >> 8) & 0x00FF00FFu)
                  : endian == 3 ? (raw << 16) | (raw >> 16)
                                : raw;
    const float f = std::bit_cast<float>(v);
    if (!std::isfinite(f) || std::fabs(f) >= 1e7f) {
      why = kBoxNotFinite;
      return false;
    }
    out[c] = f;
  }
  return true;
}

// The box of a vertex-buffer query draw (DrawVertices: vertices first_vertex .. + vertex_count), or none with 'why'
// (BoxWhy) set. Only UE3's box VS (above) is read; its declaration is the device's (SetVertexDeclaration, a record of
// ours) or, when the device's declaration word is 0, the shader's last D3DVertexShader_Bind (t28, as draw.cpp).
Box GuestBox(u32 device_va, u32 first_vertex, u32 vertex_count, u32 &why) {
  why = kBoxNotUe3;
  const u8 *device = GuestPtr<const u8>(device_va);
  if (!device)
    return {};
  static_assert(d3d::kDeviceOffsetVertexShader + 4 <= d3d::kDeviceSnapshotSize &&
                d3d::kDeviceOffsetVertexDeclaration + 4 <= d3d::kDeviceSnapshotSize);
  // (ShaderRecord::hash is set when the record is made, on the game thread, and never changes.) lp3-nx (2026-11-27,
  // t27): LP3's vertex shaders are in-place objects (XGRegisterVertexShader), never records: t26 found none here and
  // counted every query draw "not the box VS". The in-place map (game-thread safe) gives their container hash.
  const u32 vs_va = Be32(device + d3d::kDeviceOffsetVertexShader);
  uint64_t vs_hash = 0;
  if (const auto *vs = FindRecord<ShaderRecord>(vs_va, RecordKind::VertexShader))
    vs_hash = vs->hash;
  else if (!InPlaceShaderHash(vs_va, RecordKind::VertexShader, &vs_hash))
    return {};
  if (vs_hash != kUe3BoxVs)
    return {};
  const u32 boxes = vertex_count / kUe3BoxVertices;
  if (vertex_count % kUe3BoxVertices || first_vertex % kUe3BoxVertices || !boxes || boxes > kUe3MaxBoxes) {
    why = kBoxCount;
    return {};
  }
  const u32 decl_va = Be32(device + d3d::kDeviceOffsetVertexDeclaration);
  const VertexDeclarationRecord *decl = FindRecord<VertexDeclarationRecord>(decl_va, RecordKind::VertexDeclaration);
  // lp3-nx (2026-11-27, t28): test 27 found the VS and then "no declaration" for all its draws (4.7-8.7k per 10 s). As
  // draw.cpp picks it: no device declaration (word 0) -> the shader's D3DVertexShader_Bind declaration (its last, as the
  // draw's capture takes it: backend/queued.cpp LastBindingOf) with that bind's strides (ReadFloat3: before the
  // device's). Any other word that is not a record of ours (the device's own SetFVF block): still no box (kBoxNoDecl;
  // t28's census then tells which case LP3 is).
  u32 bind_strides[d3d::kMaxStreams] = {};
  if (!decl && !decl_va)
    decl = BindingDeclaration(LastBindingOf(vs_va), bind_strides);
  if (!decl) {
    why = kBoxNoDecl;
    return {};
  }
  // The first element of each usage, as DescribeBoundFetches takes it (VS inputs 0 and 1: POSITION1, POSITION2).
  const GuestVertexElement *origin = nullptr, *extent = nullptr;
  for (const GuestVertexElement &e : decl->elements) {
    if (e.Usage != kDeclUsagePosition)
      continue;
    if (e.UsageIndex == 1 && !origin)
      origin = &e;
    else if (e.UsageIndex == 2 && !extent)
      extent = &e;
  }
  if (!origin || !extent) {
    why = kBoxNoElement;
    return {};
  }
  // FLOAT3 (format 57, k32_32_32_Float) or FLOAT4 (38) as bound, its first three components x, y, z in order (bound
  // swizzles at bits 10-18).
  auto xyz_float = [](const GuestVertexElement &e) {
    const u32 type = BoundDeclType(u32(e.Type));
    const u32 format = type & 0x3Fu;
    return (format == 57 || format == 38) && ((type >> 10) & 0x1FFu) == (0u | 1u << 3 | 2u << 6);
  };
  if (!xyz_float(*origin) || !xyz_float(*extent)) {
    why = kBoxNotFloat3;
    return {};
  }
  // Per box: origin - |size|, origin + |size| and origin (MakeBox takes 3 vertices at least), as big-endian floats.
  u8 words[kUe3MaxBoxes * 3 * 12];
  size_t n = 0;
  const u32 first_box = first_vertex / kUe3BoxVertices;
  for (u32 b = first_box; b < first_box + boxes; ++b) {
    float o[3], s[3];
    if (!ReadFloat3(device, *origin, b, o, why, bind_strides) || !ReadFloat3(device, *extent, b, s, why, bind_strides))
      return {};
    for (u32 k = 0; k < 3; ++k, ++n) {
      for (u32 c = 0; c < 3; ++c) {
        const float reach = std::fabs(s[c]);
        const float v = k == 0 ? o[c] - reach : k == 1 ? o[c] + reach : o[c];
        if (!(std::fabs(v) < 1e7f)) {  // MakeBox's limit
          why = kBoxNotFinite;
          return {};
        }
        const u32 w = std::bit_cast<u32>(v);
        u8 *dst = words + 12 * n + 4 * c;
        dst[0] = u8(w >> 24);
        dst[1] = u8(w >> 16);
        dst[2] = u8(w >> 8);
        dst[3] = u8(w);
      }
    }
  }
  Box box = MakeBox(words, n * 12, 12);
  if (!box.on) {  // (every value was checked above)
    why = kBoxNotFinite;
    return {};
  }
  box.guest = true;
  return box;
}

// g_mutex held. The way of the box's set holding its count (same shape, the nearest centre within its reach), or null.
BoxCount *BoxFindLocked(const Box &box) {
  BoxCount *found = nullptr;
  float best = box.reach * box.reach;
  for (BoxCount &e : g_box_counts[box.shape & (kBoxSets - 1)]) {
    if (!e.used || e.shape != box.shape)
      continue;
    float d2 = 0.0f;
    for (u32 c = 0; c < 3; ++c) {
      const float d = e.centre[c] - box.centre[c];
      d2 += d * d;
    }
    if (d2 <= best) {
      best = d2;
      found = &e;
    }
  }
  return found;
}

// lp3-nx (2026-11-28, t37-box-fuzzy.md; t40-fuzzy-medium.md): g_mutex held. When the exact shape has no count: any set's
// used entry at most min(max_age, 8) frames old, of about the same size (reach 0.8..1.25x), within half the larger reach of
// the box's centre, whose peak is at most max_peak (a flare, not a mesh); the newest, then the nearest centre, or null.
// The same loop also finds the nearest centre under LOOSE limits (age <= 30, reach 0.5..2x, within the whole reach, any
// peak) and, when nothing passed, counts which test that candidate fails first (peak, age, ratio, distance).
BoxCount *BoxFindFuzzyLocked(const Box &box, uint64_t max_age, u32 max_peak) {
  if (!(box.reach > 0.0f))
    return nullptr;
  const uint64_t now_frames = g_frames.load(std::memory_order_relaxed);
  const uint64_t med_age = std::min<uint64_t>(max_age, 8);
  BoxCount *found = nullptr;
  BoxCount *loose = nullptr;
  float best = 0.0f, loose_best = 0.0f;
  for (auto &set : g_box_counts) {
    for (BoxCount &e : set) {
      if (!e.used || !(e.reach > 0.0f))
        continue;
      const uint64_t age = now_frames > e.frame ? now_frames - e.frame : 0;
      const float ratio = e.reach / box.reach;
      float d2 = 0.0f;
      for (u32 c = 0; c < 3; ++c) {
        const float d = e.centre[c] - box.centre[c];
        d2 += d * d;
      }
      const float reach = std::max(e.reach, box.reach);
      if (age > 30 || ratio < 0.5f || ratio > 2.0f || d2 > reach * reach)  // the census' loose limits
        continue;
      if (!loose || d2 < loose_best) {
        loose = &e;
        loose_best = d2;
      }
      if (e.peak > max_peak || age > med_age)
        continue;
      if (ratio < 0.8f || ratio > 1.25f)  // t40: about the same size (t39 0.9..1.11, t37 0.67..1.5)
        continue;
      if (d2 > 0.25f * reach * reach)  // t40: half the reach (t39 a quarter, t37 the whole)
        continue;
      // review t37: the newest count first (a light that just went behind something), then the nearest centre.
      if (found && (e.frame < found->frame || (e.frame == found->frame && d2 >= best)))
        continue;
      best = d2;
      found = &e;
    }
  }
  if (!found) {
    FuzzyReject why = kFuzzyNone;
    if (loose) {
      const uint64_t age = now_frames > loose->frame ? now_frames - loose->frame : 0;
      const float ratio = loose->reach / box.reach;
      if (loose->peak > max_peak)
        why = kFuzzyPeak;
      else if (age > med_age)
        why = kFuzzyAge;
      else if (ratio < 0.8f || ratio > 1.25f)
        why = kFuzzyRatio;
      else
        why = kFuzzyDistance;
    }
    g_fuzzy_reject[why].fetch_add(1, std::memory_order_relaxed);
  }
  return found;
}

// g_mutex held. The box's real count 'answer' of the issue begun in 'frame': its way, unless it holds a newer count;
// else a free way or the oldest one of the set.
void BoxStoreLocked(const Box &box, u32 answer, uint64_t frame) {
  if (!box.on)
    return;
  BoxCount *e = BoxFindLocked(box);
  if (e && e->frame > frame) {
    e->peak = std::max(e->peak, answer);  // lp3-nx (2026-11-28, box lag): an older count still raises the peak
    return;
  }
  const bool isNew = !e;
  if (!e) {
    BoxCount *set = g_box_counts[box.shape & (kBoxSets - 1)];
    e = &set[0];
    for (u32 w = 0; w < kBoxWays; ++w) {
      if (!set[w].used) {
        e = &set[w];
        break;
      }
      if (set[w].frame < e->frame)
        e = &set[w];
    }
  }
  e->used = true;
  e->shape = box.shape;
  for (u32 c = 0; c < 3; ++c)
    e->centre[c] = box.centre[c];
  e->reach = box.reach;
  e->answer = answer;
  e->frame = frame;
  e->peak = isNew ? answer : std::max(e->peak, answer);  // lp3-nx (2026-11-28, box lag)
}

// g_mutex held. The count of frame slot 'index''s entry 'pair', taken in its 'epoch', when the GPU has written its END
// report; 'why' becomes kOther when it never will (the slot was collected since, or the report is not a count).
bool ReportCountLocked(u32 index, u32 pair, uint64_t epoch, uint64_t &host, Why &why) {
  const Slot &slot = g_slots[index];
  if (slot.epoch != epoch) {
    why = kOther;  // (collected with no result: CollectLocked says so itself)
    return false;
  }
  if (slot.words[4 * pair + 3] == 0)  // the END report's time: 0 until the GPU has written it
    return false;
  // (The counter only grows: an END count below the BEGIN's is a report still being written, or the counter's wrap;
  // waited for like one not written, and answered the fallback at the deadline.)
  const uint64_t begin = slot.words[4 * pair], end = slot.words[4 * pair + 2];
  g_report_seen.store(true, std::memory_order_relaxed);
  if (end < begin)
    return false;
  host = end - begin;
  // (review M2) More samples than 64 full 4x screens: not a count (another report layout); the fallback.
  if (host > 0x10000000ull) {
    why = kOther;
    return false;
  }
  return true;
}

// g_mutex held. This issue's host count when it is there; 'why' set when it never will be.
bool HostCountLocked(const Record &r, uint64_t &host, Why &why) {
  if (r.why != kReal) {
    why = r.why;
    return false;
  }
  if (r.done) {
    host = r.samples;
    return true;
  }
  if (!r.marked)
    return false;  // the render thread has not recorded its END
  return ReportCountLocked(r.slot, r.pair, r.epoch, host, why);
}

// g_mutex held (lp3_renut_occlusion_stale): the pending earlier issue's count into prev_*, once the GPU has written it.
void HarvestLocked(Record &r) {
  Pend &p = r.pend;
  if (!p.on || !p.marked)
    return;
  // lp3-nx (2026-11-27, lp3_renut_occlusion_stale_by_box): a later issue's count in prev_* can be another box's, so a
  // pending count with a box is still read, for its box.
  const bool to_box = p.box.on && StaleByBoxOn();
  // (review t24 fix 1: or was, in a record before: box_only)
  if ((r.counted || p.box_only) && !to_box) {  // a later issue's own count is there already
    p.on = false;
    return;
  }
  uint64_t host = 0;
  Why why = kReal;
  if (!ReportCountLocked(p.slot, p.pair, p.epoch, host, why)) {
    if (why != kReal)
      p.on = false;  // its slot was collected: lost
    return;
  }
  p.on = false;
  if (host)
    g_proven.store(true, std::memory_order_relaxed);
  else if (!g_proven.load(std::memory_order_relaxed))
    return;  // (a counter that stays at 0 would cull everything)
  const u32 answer = GuestPixels(host, p.numerator, p.denominator, p.guest_samples, p.host_samples);
  if (to_box)
    BoxStoreLocked(p.box, answer, p.frame);
  if (r.counted || p.box_only)  // lp3-nx (2026-11-27, review t24 fix 1): an older count than prev_*'s
    return;
  r.prev_valid = true;
  r.prev_answer = answer;
  r.peak = std::max(r.peak, answer);  // lp3-nx (2026-11-28, t36-box-miss.md)
  r.prev_frame = p.frame;
  g_harvested.fetch_add(1, std::memory_order_relaxed);
}

// lp3-nx (2026-11-26, lights-t20.md I3): State().mutex held, at each BEGIN mark. Whether the draw log takes the render
// thread's frame; a new burst starts its line count again.
[[maybe_unused]] void NoteBurstLocked() {  // (the marks are deko3d's only)
  const bool on = DrawLogFrameLocked(TextureFrameLocked());
  if (on && !g_burst.load(std::memory_order_relaxed))
    g_burst_lines.store(0, std::memory_order_relaxed);
  g_burst.store(on, std::memory_order_relaxed);
}

// The render thread (State().mutex held), in the queue's order: the draws the game issued before Issue(BEGIN) are
// recorded, those it issues before Issue(END) are not yet.
void BeginMarkLocked(u32 query, uint64_t issue) {
#if defined(PLUME_DEKO3D)
  if (g_dead.load(std::memory_order_relaxed))
    return;
  NoteBurstLocked();  // lp3-nx (2026-11-26, lights-t20.md I3)
  if (g_open.on) {  // a query begun inside another: the outer one is not counted
    std::lock_guard lock(g_mutex);
    FailLocked(g_open.query, g_open.issue, kOther);
  }
  g_open = Open{};
  g_open.on = true;
  g_open.query = query;
  g_open.issue = issue;
  g_drawing = false;
  auto &s = State();
  Slot *slot = nullptr;
  u32 pair = 0;
  Why why = kReal;
  if (!Video::EnsureCommandListLocked()) {
    why = kOther;
  } else {
    slot = &g_slots[s.frame];
    if (!slot->tried) {
      slot->tried = true;
      slot->pool = s.device->createQueryPool(2 * kPairs);
      slot->words = slot->pool ? const_cast<volatile uint64_t *>(plume::Deko3DQueryPoolWords(slot->pool.get())) : nullptr;
    }
  }
  {
    std::lock_guard lock(g_mutex);
    if (why == kReal) {
      if (!slot->words) {
        why = kDisabled;
      } else if (slot->used >= kPairs) {
        why = kNoSlot;
      } else {
        // The entries' last reports were written before the slot was collected: zeroed here, a time above 0 is this
        // query's.
        pair = slot->used++;
        slot->boxes[pair].on = false;  // lp3-nx (2026-11-28, box lag)
        slot->query[pair] = query;
        slot->issue[pair] = issue;
        for (u32 w = 0; w < 4; ++w)
          slot->words[4 * pair + w] = 0;
      }
    }
    if (why != kReal)
      FailLocked(query, issue, why);
  }
  if (why != kReal)
    return;
  banjo::renut_gpu::record::ReportCounter(s.command_list, slot->pool.get(), 2 * pair, kSamplesPassed);
  g_open.valid = true;
  g_open.slot = s.frame;
  g_open.pair = pair;
  g_open.epoch = slot->epoch;
  g_drawing = true;
#else
  (void)query;
  (void)issue;
#endif
}

void EndMarkLocked(u32 query, uint64_t issue) {
#if defined(PLUME_DEKO3D)
  if (!g_open.on || g_open.query != query || g_open.issue != issue)
    return;  // a later BEGIN took its place (and failed it)
  const Open ended = g_open;
  g_open = Open{};
  g_drawing = false;
  if (!ended.valid)
    return;  // failed at its BEGIN
  auto &s = State();
  Slot &slot = g_slots[ended.slot];
  // Both reports in one frame slot: a Swap or a long frame's split between the marks leaves the query uncounted.
  const bool same = ended.slot == s.frame && slot.epoch == ended.epoch && Video::EnsureCommandListLocked();
  if (same)
    banjo::renut_gpu::record::ReportCounter(s.command_list, slot.pool.get(), 2 * ended.pair + 1, kSamplesPassed);
  std::lock_guard lock(g_mutex);
  const auto it = g_records.find(query);
  if (it == g_records.end())
    return;
  Record &r = it->second;
  // lp3-nx (2026-11-28, box lag): keep this issue's box with its pair, so CollectLocked stores its count whatever
  // happens to the record's one pending issue.
  if (same && ended.draws && StaleByBoxOn()) {
    const Box *b = nullptr;
    uint64_t f = 0;
    if (r.issue == issue) {
      b = &r.box;
      f = r.frame;
    } else if (r.pend.on && r.pend.issue == issue) {
      b = &r.pend.box;
      f = r.pend.frame;
    }
    if (b && b->on && b->guest) {
      PairBox &pb = slot.boxes[ended.pair];
      pb.on = true;
      pb.box = *b;
      pb.frame = f;
      pb.numerator = ended.numerator;
      pb.denominator = ended.denominator;
      pb.guest_samples = ended.guest_samples;
      pb.host_samples = ended.host_samples;
    }
  }
  if (r.issue != issue) {
    // The game issued the query again since. lp3-nx (2026-11-26, lp3_renut_occlusion_stale): this issue's count can
    // still become the object's last real count (Record::pend, taken at that BEGIN).
    Pend &p = r.pend;
    if (p.on && !p.marked && p.issue == issue) {
      if (same && ended.draws) {
        p.marked = true;
        p.slot = ended.slot;
        p.pair = ended.pair;
        p.epoch = ended.epoch;
        p.numerator = ended.numerator;
        p.denominator = ended.denominator;
        p.guest_samples = ended.guest_samples;
        p.host_samples = ended.host_samples;
      } else {
        p.on = false;
      }
    }
    return;
  }
  if (!same) {
    if (r.why == kReal)
      r.why = kOther;
    return;
  }
  r.slot = ended.slot;
  r.pair = ended.pair;
  r.epoch = ended.epoch;
  r.draws = ended.draws;
  r.numerator = ended.numerator;
  r.denominator = ended.denominator;
  r.guest_samples = ended.guest_samples;
  r.host_samples = ended.host_samples;
  // The safety rule: nothing was drawn for it here (its draws went through an entry Renut does not hook, or were
  // dropped), so the GPU's count of 0 says nothing.
  if (!ended.draws && r.why == kReal)
    r.why = kNoDraw;
  r.marked = true;
  r.list_gen = State().list_generation;  // lp3-nx (2026-11-28, t42-early-occlusion.md): the open list holds the END (same is true)
#else
  (void)query;
  (void)issue;
#endif
}

// g_mutex held. The wait allowance now, in microseconds.
double AllowanceLocked(Clock::time_point now) {
  // lp3-nx (2026-11-28, bench): per-call reads of the live mirrors (were static const).
  const double depth = double(std::clamp<int32_t>(g_live_wait_us.load(std::memory_order_relaxed), 0, 1000000));
  const double rate = double(std::clamp<int32_t>(g_live_budget_ms.load(std::memory_order_relaxed), 0, 1000)) / 1000.0;
  if (g_allowance_us < 0.0)
    g_allowance_us = depth;
  else
    g_allowance_us = std::min(
        depth, g_allowance_us + rate * std::chrono::duration<double, std::micro>(now - g_allowance_at).count());
  g_allowance_at = now;
  return g_allowance_us;
}

}  // namespace

u32 FallbackSamples() {
  static const u32 samples = u32(std::clamp<int32_t>(REXCVAR_GET(lp3_renut_query_samples), 1, 100000));
  return samples;
}

// lp3-nx (2026-11-27, visual-t22.md F2): the box made outside the lock; kept for the open query's first draw only.
void NoteQueuedBox(const u8 *vertices, size_t bytes, u32 stride) {
  if (!RealOn() || !StaleByBoxOn() || g_dead.load(std::memory_order_relaxed))
    return;
  const Box box = MakeBox(vertices, bytes, stride);
  std::lock_guard lock(g_mutex);
  if (!g_game_open || g_game_box_issue == g_game_issue)
    return;  // no query open, or its first draw gave its box already
  g_game_box_issue = g_game_issue;
  g_game_box = box;  // (none when the vertices are not positions: the query keeps the object's counts)
  (box.on ? g_boxes_up : g_boxes_none).fetch_add(1, std::memory_order_relaxed);  // lp3-nx (2026-11-27, t24 1.3 (a))
}

// lp3-nx (2026-11-27, docs/diag/t24-light-fire.md 1.3 (a)): as NoteQueuedBox, from guest vertex buffers (GuestBox;
// t25-box-white.md 1.4: UE3's box VS, its declaration's POSITION1/2). Only the open query's first draw reads guest
// memory, outside the lock (taken before and after; a box made for an issue that ended or was given a box meanwhile is
// dropped, its reason not counted).
void NoteQueuedBoxGuest(u32 device_va, u32 first_vertex, u32 vertex_count) {
  if (!g_live_guest_box.load(std::memory_order_relaxed))  // lp3-nx (2026-11-28, bench): live switch
    return;
  // (With lp3_renut_occlusion_box_zero_frames 0 these queries keep no box, as in test 24: the key is the whole A/B.)
  if (!RealOn() || !StaleByBoxOn() || !BoxZeroFrames() || g_dead.load(std::memory_order_relaxed))
    return;
  uint64_t issue = 0;
  {
    std::lock_guard lock(g_mutex);
    if (!g_game_open || g_game_box_issue == g_game_issue)
      return;
    issue = g_game_issue;
  }
  u32 why = kBoxNotUe3;
  const Box box = GuestBox(device_va, first_vertex, vertex_count, why);
  std::lock_guard lock(g_mutex);
  if (!g_game_open || g_game_issue != issue || g_game_box_issue == issue)
    return;
  g_game_box_issue = issue;
  g_game_box = box;
  (box.on ? g_boxes_guest : g_boxes_none).fetch_add(1, std::memory_order_relaxed);
  if (!box.on && why < kBoxWhyCount)  // lp3-nx (2026-11-27, t25-box-white.md 1.4)
    g_box_why[why].fetch_add(1, std::memory_order_relaxed);
}

void Issue(u32 query, u32 flags) {
  if (!RealOn() || !(flags & 3) || g_dead.load(std::memory_order_relaxed))
    return;
  const u8 *q = GuestPtr<const u8>(query);
  if (!q || Be32(q + 4) != 9)  // D3DQUERYTYPE_OCCLUSION
    return;
  const u32 device = Be32(q);
  // As every hook does first: the device's Begin*Vertices draw is queued before this mark.
  FlushDeferredVertices(device);
  const bool recording = IsRecordingCommandBuffer(device);  // (Lost Planet 3 records none) no mark in a recording
  const bool begin = (flags & 2) != 0;  // D3DISSUE_BEGIN, which the game's Issue tests first; else D3DISSUE_END (1)
  uint64_t issue = 0;
  bool mark = false;
  {
    std::lock_guard lock(g_mutex);
    if (begin) {
      if (g_game_open)
        FailLocked(g_game_query, g_game_issue, kOther);  // begun inside another
      else if (g_records.size() >= kMaxRecords && g_records.find(query) == g_records.end())
        g_records.clear();  // (addresses of released queries pile up: their pending answers become the fallback)
      Record &r = g_records[query];
      // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): the object's last real count outlives the reset; so does the
      // earlier issue's, when the GPU gives it after this BEGIN (its pool entry becomes 'pend').
      Record next;
      next.prev_valid = r.prev_valid;
      next.prev_answer = r.prev_answer;
      next.prev_frame = r.prev_frame;
      next.peak = r.peak;  // lp3-nx (2026-11-28, t36-box-miss.md): outlives the reset
      if (StaleOn()) {
        HarvestLocked(r);
        next.prev_valid = r.prev_valid;
        next.prev_answer = r.prev_answer;
        next.prev_frame = r.prev_frame;
        next.peak = r.peak;
        next.pend = r.pend;
        // lp3-nx (2026-11-27, review t24 fix 1): a pending count kept alive for its box past this record's own (newer)
        // count: the next record has counted = false, so it would take it as the object's last real count.
        if (r.counted && next.pend.on)
          next.pend.box_only = true;
        if (r.phase == kEnded && r.why == kReal && !r.counted) {  // answered stale or the fallback, or not asked
          uint64_t host = 0;
          Why why = kReal;
          if (HostCountLocked(r, host, why)) {
            next.pend = Pend{};
            if (host)
              g_proven.store(true, std::memory_order_relaxed);
            if (host || g_proven.load(std::memory_order_relaxed)) {
              next.prev_valid = true;
              next.prev_answer = GuestPixels(host, r.numerator, r.denominator, r.guest_samples, r.host_samples);
              next.prev_frame = r.frame;
              next.peak = std::max(next.peak, next.prev_answer);  // lp3-nx (2026-11-28, t36-box-miss.md)
              g_harvested.fetch_add(1, std::memory_order_relaxed);
              if (StaleByBoxOn())  // lp3-nx (2026-11-27, visual-t22.md F2)
                BoxStoreLocked(r.box, next.prev_answer, r.frame);
            }
          } else if (why == kReal) {  // still on its way
            Pend &p = next.pend;
            p = Pend{};
            p.on = true;
            p.marked = r.marked;  // else EndMarkLocked fills it in
            p.issue = r.issue;
            p.frame = r.frame;
            p.slot = r.slot;
            p.pair = r.pair;
            p.epoch = r.epoch;
            p.numerator = r.numerator;
            p.denominator = r.denominator;
            p.guest_samples = r.guest_samples;
            p.host_samples = r.host_samples;
            p.box = r.box;  // lp3-nx (2026-11-27, visual-t22.md F2)
          }
        }
      }
      r = next;
      r.frame = g_frames.load(std::memory_order_relaxed);
      r.issue = issue = ++g_issue;
      r.phase = kBegun;
      mark = !recording;
      if (!mark)
        r.why = kDisabled;
      g_game_open = true;
      g_game_query = query;
      g_game_issue = issue;
      g_queued.store(0, std::memory_order_relaxed);
      g_counting.store(true, std::memory_order_relaxed);
    } else {
      const auto it = g_records.find(query);
      if (it == g_records.end() || it->second.phase != kBegun)
        return;  // an END with no BEGIN seen
      Record &r = it->second;
      issue = r.issue;
      r.phase = kEnded;
      if (!g_game_open || g_game_query != query || g_game_issue != issue) {
        if (r.why == kReal)
          r.why = kOther;  // another query began before this one ended
        return;
      }
      g_game_open = false;
      g_counting.store(false, std::memory_order_relaxed);
      mark = r.why != kDisabled;
      // lp3-nx (2026-11-27, visual-t22.md F2): the box its first draw gave (NoteQueuedBox, before this END: Issue
      // flushed the device's Begin*Vertices draw above).
      if (g_game_box_issue == issue)
        r.box = g_game_box;
      // The safety rule, known here already: the game queued no draw for it (a shadow-frustum query).
      // lp3-nx (2026-11-27, visual-t22.md F1, lp3_renut_occlusion_empty_zero): it counts 0 on the console: answered
      // occluded (kGameNoDraw) rather than the fallback.
      if (r.why == kReal && g_queued.load(std::memory_order_relaxed) == 0)
        r.why = EmptyZeroOn() ? kGameNoDraw : kGameQueuedNone;  // lp3-nx (2026-11-28, t41): not kNoDraw (the host's side)
    }
  }
  if (begin)
    g_issued.fetch_add(1, std::memory_order_relaxed);
  if (!mark)
    return;
  // Outside g_mutex: a stopped render thread runs the work here.
  if (begin)
    render_thread::Queue([query, issue] { BeginMarkLocked(query, issue); });
  else
  {
    render_thread::Queue([query, issue] { EndMarkLocked(query, issue); });
    // lp3-nx (2026-11-28, t42-early-occlusion.md): the next queued draw / clear / resolve outside a query ends the batch.
    if (g_live_early_submit.load(std::memory_order_relaxed))
      g_end_armed.store(true, std::memory_order_relaxed);
  }
}

namespace {
// lp3-nx (2026-11-28, t42-early-occlusion.md): game thread, never under g_mutex (a stopped render thread runs the lambda
// inline, and EndMarkLocked takes g_mutex). source 0: after the batch, 1: a wait. 'through' is a list generation
// (UINT64_MAX: the open list). The fills are the ones a game kick runs (banjo_renut_checks.cpp).
void RequestEarlySubmit(uint64_t through, u32 source) {
  g_early_req[source].fetch_add(1, std::memory_order_relaxed);
  render_thread::Queue([through] {
    FlushVertexFillsLocked();
    FlushTextureFillsLocked();
    const int r = Video::KickLocked(through);
    if (r > 0 && r < kEarlyResultCount)
      g_early_result[r].fetch_add(1, std::memory_order_relaxed);
  });
}
}  // namespace

void EarlySubmitAfterBatch() {
  g_end_armed.store(false, std::memory_order_relaxed);
  if (!g_live_early_submit.load(std::memory_order_relaxed) || !RealOn() || g_dead.load(std::memory_order_relaxed))
    return;
  const uint64_t f = g_frames.load(std::memory_order_relaxed);
  if (g_early_frame.exchange(f, std::memory_order_relaxed) != f)
    g_early_in_frame.store(0, std::memory_order_relaxed);
  if (g_early_in_frame.fetch_add(1, std::memory_order_relaxed) >= kEarlyPerFrame) {
    g_early_capped.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  RequestEarlySubmit(UINT64_MAX, 0);
}

void NoteDrawLocked(u32 scale_numerator, u32 scale_denominator, u32 guest_samples, u32 host_samples) {
  ++g_open.draws;
  g_open.numerator = std::max<u32>(scale_numerator, 1);
  g_open.denominator = std::max<u32>(scale_denominator, 1);
  g_open.guest_samples = std::max<u32>(guest_samples, 1);
  g_open.host_samples = std::max<u32>(host_samples, 1);
}

void CollectLocked(u32 index) {
  g_frames.fetch_add(1, std::memory_order_relaxed);  // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): once a Swap
  Slot &slot = g_slots[index];
  if (!slot.used)
    return;
  // Every pair taken had its BEGIN report recorded in a list that has run: its time is there, or the GPU writes none.
  for (u32 pair = 0; pair < slot.used; ++pair) {
    if (slot.words[4 * pair + 1] != 0)
      g_report_seen.store(true, std::memory_order_relaxed);
    else
      ++g_reports_missing;
  }
  if (!g_report_seen.load(std::memory_order_relaxed) && g_reports_missing >= kDeadAfter &&
      !g_dead.exchange(true, std::memory_order_relaxed)) {
    g_open = Open{};
    g_drawing = false;
    g_counting.store(false, std::memory_order_relaxed);
    RGPU_INFO("[LP3 occlusion] the GPU wrote no report for {} queries: real results are off for this run, every query "
              "is answered {} samples (lp3_renut_query_samples)", g_reports_missing, FallbackSamples());
  }
  std::lock_guard lock(g_mutex);
  for (u32 pair = 0; pair < slot.used; ++pair) {
    // lp3-nx (2026-11-28, box lag): every issue's count goes to its box at collection, not only the pending one's.
    PairBox &pb = slot.boxes[pair];
    if (pb.on) {
      pb.on = false;
      const uint64_t b0 = slot.words[4 * pair], b1 = slot.words[4 * pair + 2];
      if (slot.words[4 * pair + 3] != 0 && b1 >= b0 && b1 - b0 <= 0x10000000ull) {
        const uint64_t host = b1 - b0;
        if (host)
          g_proven.store(true, std::memory_order_relaxed);
        if (host || g_proven.load(std::memory_order_relaxed)) {
          BoxStoreLocked(pb.box,
                         GuestPixels(host, pb.numerator, pb.denominator, pb.guest_samples, pb.host_samples), pb.frame);
          g_box_slot_stored.fetch_add(1, std::memory_order_relaxed);
        }
      }
    }
    const auto it = g_records.find(slot.query[pair]);
    if (it == g_records.end())
      continue;
    Record &r = it->second;
    // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): an earlier issue's entry, pending for the object's last real
    // count: read now or never (the entry is free after this).
    Pend &p = r.pend;
    if (r.issue != slot.issue[pair] && p.on && p.marked && p.issue == slot.issue[pair] && p.slot == index &&
        p.pair == pair && p.epoch == slot.epoch) {
      HarvestLocked(r);
      p.on = false;
      continue;
    }
    if (r.issue != slot.issue[pair] || !r.marked || r.done || r.slot != index || r.pair != pair || r.epoch != slot.epoch)
      continue;
    const uint64_t begin = slot.words[4 * pair], end = slot.words[4 * pair + 2];
    if (slot.words[4 * pair + 3] != 0 && end >= begin) {
      r.samples = end - begin;
      r.done = true;
      // lp3-nx (2026-11-27, visual-t22.md F2): a count not answered yet (late: answered stale or the fallback) is its
      // box's latest at once, not when the game issues its object again. (No more than 64 full 4x screens: a count.)
      if (StaleByBoxOn() && r.box.on && !r.counted && r.why == kReal && r.samples <= 0x10000000ull &&
          (r.samples || g_proven.load(std::memory_order_relaxed)))
        BoxStoreLocked(r.box, GuestPixels(r.samples, r.numerator, r.denominator, r.guest_samples, r.host_samples),
                       r.frame);
    } else if (r.why == kReal) {
      r.why = kOther;  // its lists have run and the report is not there
    }
  }
  slot.used = 0;
  ++slot.epoch;
}

u32 Answer(u32 query, bool &real) {
  real = false;
  const u32 fallback = FallbackSamples();
  const bool on = RealOn();
  const bool stale_on = StaleOn();
  static std::atomic<bool> noted{false};
  if (!noted.exchange(true, std::memory_order_relaxed)) {
    if (on)
      RGPU_INFO("[LP3 occlusion] queries are counted by the GPU (lp3_renut_occlusion_real); one with no result is "
                "answered {} samples (lp3_renut_query_samples){}{}{}{}; one the game drew nothing for is answered {} "
                "(lp3_renut_occlusion_empty_zero)",
                fallback, stale_on ? "; a late one the object's last real count (lp3_renut_occlusion_stale)" : "",
                StaleByBoxOn() ? ", kept by the occlusion box (lp3_renut_occlusion_stale_by_box)" : "",
                stale_on && StaleMaxFrames() ? fmt::format(", up to {} frames old (lp3_renut_occlusion_stale_max_frames)",
                                                           StaleMaxFrames())
                                             : std::string(),
                // lp3-nx (2026-11-27, popping-t23.md 2.1)
                stale_on ? fmt::format(", a late or too-old answer at least {} (lp3_renut_occlusion_stale_min)",
                                       StaleMin())
                         : std::string(),
                EmptyZeroOn() ? "occluded" : "the fallback");
    else
      RGPU_INFO("[LP3 occlusion] every query answered with {} samples (lp3_renut_query_samples)", fallback);
  }
  if (!on)
    return fallback;
  if (g_dead.load(std::memory_order_relaxed)) {
    g_fallback[kDisabled].fetch_add(1, std::memory_order_relaxed);
    return fallback;
  }

  Why why = kReal;
  uint64_t host = 0;
  u32 answer = fallback, draws = 0, numerator = 1, denominator = 1, guest_samples = 1, host_samples = 1;
  bool waiting = false, timed_out = false, marked_at_start = false;
  bool early_mode = false;      // // lp3-nx (2026-11-28, t42-early-occlusion.md): lp3_renut_occlusion_early_submit at the wait's start
  uint64_t submit_through = 0;  // // lp3-nx (2026-11-28, t42-early-occlusion.md): the END's list, sent once when the wait starts with it unsubmitted
  // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): 1 answered the object's last real count with no wait, 2 after the
  // wait ran out.
  u32 stale = 0;
  bool had_prev = false;  // the address had a real count before this real answer (the 10 s line's stability)
  u32 prev = 0;
  // lp3-nx (2026-11-27, visual-t22.md F1-F3): answered occluded as the game drew nothing (empty) / as the last count was
  // older than lp3_renut_occlusion_stale_max_frames (too_old); the late answer's box lookup (0 none made, 1 the box had
  // a count, 2 it had none, 3 the query has no box) and the age in frames of the count it found.
  bool empty = false, too_old = false;
  bool lifted = false;  // lp3-nx (2026-11-27, popping-t23.md 2.1): a late answer raised to lp3_renut_occlusion_stale_min
  bool box_own = false;  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): answered its own box's count, unfloored
  bool small_unfloor = false;  // lp3-nx (2026-11-28, t36-box-miss.md): answered the address's count unfloored (small peak)
  // lp3-nx (2026-11-28, box lag): answered a lagged count / a lagged box too big (floored) / the box count's age.
  bool box_lagged = false, lag_big = false;
  u32 lag_big_bucket = 0;  // the too big box's peak bucket (see g_box_lag_big_peak)
  uint64_t box_age_seen = ~0ull;
  u32 box_state = 0;
  uint64_t age = 0;
  Clock::time_point start, deadline;
  double waited_us = 0.0;
  {
    std::unique_lock lock(g_mutex);
    for (;;) {
      const auto it = g_records.find(query);
      if (it == g_records.end() || it->second.phase != kEnded) {
        why = kOther;  // issued before the marks existed, or its record was dropped
        break;
      }
      Record &r = it->second;
      if (r.answered) {  // the game asks again: the same answer, counted once
        real = r.real;
        return r.answer;
      }
      const bool ready = HostCountLocked(r, host, why);
      if (ready) {
        // Zeros are believed once the counter has counted something: a counter that stays at 0 would cull everything.
        if (host)
          g_proven.store(true, std::memory_order_relaxed);
        else if (!g_proven.load(std::memory_order_relaxed))
          why = kUnproven;
      }
      if (ready || why != kReal) {
        if (why == kGameNoDraw) {
          // lp3-nx (2026-11-27, visual-t22.md F1): no pixel can pass, as a real 0; not kept as a last real count.
          answer = OccludedAnswer();
          real = true;
          empty = true;
        } else if (why == kReal) {
          answer = GuestPixels(host, r.numerator, r.denominator, r.guest_samples, r.host_samples);
          real = true;
          had_prev = r.prev_valid;
          prev = r.prev_answer;
          r.prev_valid = true;
          r.prev_answer = answer;
          r.peak = std::max(r.peak, answer);  // lp3-nx (2026-11-28, t36-box-miss.md)
          r.prev_frame = r.frame;
          r.counted = true;
          // lp3-nx (2026-11-27, visual-t22.md F2): the box's latest count; a pending earlier issue with a box of its
          // own is still read for that box (HarvestLocked).
          const bool by_box = StaleByBoxOn();
          if (by_box)
            BoxStoreLocked(r.box, answer, r.frame);
          if (!by_box || !r.pend.box.on)
            r.pend.on = false;  // older than this count
        }
        draws = r.draws;
        numerator = r.numerator;
        denominator = r.denominator;
        guest_samples = r.guest_samples;
        host_samples = r.host_samples;
        r.answered = true;
        r.real = real;
        r.answer = answer;
        break;
      }
      // Not there yet: the render thread has not recorded its END, or the GPU has not reached it.
      if (stale_on)
        HarvestLocked(r);  // the issue before may have its count by now
      // lp3-nx (2026-11-27, visual-t22.md F2, lp3_renut_occlusion_stale_by_box): the last real count of the query's
      // box; the object's when the query has no box (or the key is off).
      bool have = r.prev_valid;
      u32 last = r.prev_answer;
      uint64_t last_frame = r.prev_frame;
      bool box_lag = false;  // lp3-nx (2026-11-28, box lag)
      if (stale_on && StaleByBoxOn()) {
        if (!r.box.on) {
          box_state = 3;
        } else if (const BoxCount *e = BoxFindLocked(r.box)) {
          box_state = 1;
          // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): a vertex-buffer box's hit is used only within
          // lp3_renut_occlusion_box_zero_frames (answered unfloored below); an older one keeps the address's count,
          // as in test 24 (still counted a hit).
          // lp3-nx (2026-11-28, box lag): or within box_lag_frames when the box never counted more than box_lag_pixels.
          const uint64_t now_frames = g_frames.load(std::memory_order_relaxed);
          const uint64_t box_age = now_frames > e->frame ? now_frames - e->frame : 0;
          box_age_seen = box_age;
          const bool recent = BoxZeroFrames() && box_age <= BoxZeroFrames();
          const uint64_t lag = uint64_t(BoxLagFrames());
          const u32 px = BoxLagPixels();
          const bool lagged = r.box.guest && BoxZeroFrames() && !recent && lag && box_age <= lag && (!px || e->peak <= px);
          if (r.box.guest && !recent && lag && box_age <= lag && !lagged)
          {
            lag_big = true;  // too big: floored
            lag_big_bucket = e->peak <= 128 ? 0 : e->peak <= 256 ? 1 : e->peak <= 1024 ? 2 : e->peak <= 4096 ? 3
                             : e->peak <= 16384 ? 4 : 5;
          }
          if (!r.box.guest || recent || lagged) {
            have = true;  // review t23: a box hit is a previous count even when this address has none
            last = e->answer;
            last_frame = e->frame;
            box_lag = r.box.guest && (recent || lagged);
            box_lagged = lagged;
          } else {
            box_state = 4;  // (counted a hit; the address's count, floored)
          }
        } else {
          box_state = 2;
          // lp3-nx (2026-11-28, t37-box-fuzzy.md): a guest box with no count of its exact shape (a moving mesh changes
          // it every frame): the nearest recent small box of about the same size and place answers like a lagged hit.
          const u32 fuzzy_px = BoxFuzzyPixels();
          if (r.box.guest && fuzzy_px) {
            g_fuzzy_tried.fetch_add(1, std::memory_order_relaxed);
            if (const BoxCount *f = BoxFindFuzzyLocked(r.box, BoxLagFrames(), fuzzy_px)) {
              g_fuzzy_found.fetch_add(1, std::memory_order_relaxed);
              box_state = 5;  // fuzzy hit (counted a box hit; unfloored like a lagged own-box count)
              have = true;
              last = f->answer;
              last_frame = f->frame;
              box_lag = true;
            }
          }
          // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): a vertex-buffer box with no count yet keeps the address's
          // count (floored at stale_min below), as in test 24: no wait and no fallback added. Draw*UP boxes as before.
          if (!r.box.guest)
            have = false;
        }
      }
      // lp3-nx (2026-11-27, visual-t22.md F3, lp3_renut_occlusion_stale_max_frames): a count older than that is not used.
      const uint64_t frames_now = g_frames.load(std::memory_order_relaxed);
      age = have && frames_now > last_frame ? frames_now - last_frame : 0;
      const uint64_t max_frames = StaleMaxFrames();
      const bool young = !max_frames || age <= max_frames;
      const Clock::time_point now = Clock::now();
      if (!waiting) {
        // lp3-nx (2026-11-26, lp3_renut_occlusion_stale): a recent real count of the object answers at once.
        // lp3-nx (2026-11-28, box lag): a lagged own-box count (box_lag) answers at once too, up to its lag frames.
        if (stale_on && have && (young || box_lag) && (age <= kStaleFrames || box_lag)) {
          stale = 1;
        } else {
          waiting = true;
          marked_at_start = r.marked;
          // lp3-nx (2026-11-28, t42-early-occlusion.md): the END is marked but its list is not yet on the GPU.
          early_mode = g_live_early_submit.load(std::memory_order_relaxed);
          const bool unsub = r.marked && r.list_gen > Video::SubmittedGeneration();
          if (unsub)
            g_wait_unsub.fetch_add(1, std::memory_order_relaxed);
          submit_through = early_mode && unsub ? r.list_gen : 0;
          start = now;
          deadline = now + std::chrono::microseconds(int64_t(AllowanceLocked(now)));
        }
      }
      if (!stale && now >= deadline) {
        timed_out = true;
        if (stale_on && have) {
          if (young || box_lag)  // lp3-nx (2026-11-28, box lag)
            stale = 2;  // a count of any age is nearer than "fully visible"
          else
            too_old = true;  // lp3-nx (2026-11-27, F3): the source may be covered since: occluded
        }
      }
      // lp3-nx (2026-11-27, lp3_renut_occlusion_stale_min, popping-t23.md 2.1): a late answer is not the query's own
      // fresh count (the address's can be another primitive's): never below the floor, so it culls no mesh.
      if (stale) {
        // lp3-nx (2026-11-27, lp3_renut_occlusion_box_zero_frames, t24-light-fire.md 1.3 (a)): a recent count of the
        // query's own box is its own primitive's: as it is, 0 included. The address's count keeps the floor.
        // (review t24 fix 3: vertex-buffer boxes only; a Draw*UP box's hit stays floored, as in test 24.)
        // lp3-nx (2026-11-28, box lag): box_lag also covers a lagged own-box count (recent or lagged).
        // lp3-nx (2026-11-28, t37-box-fuzzy.md): a fuzzy hit (5) is unfloored like a lagged hit.
        box_own = (box_state == 1 || box_state == 5) && box_lag;
        // lp3-nx (2026-11-28, t36-box-miss.md): a guest box with no count (2) or an old one (4) that falls back to the
        // address's count: not floored when the address never counted more than small_unfloor_pixels (a flare, not a
        // mesh), so a hidden 0 stays 0. Meshes (bigger peak) keep the floor.
        const u32 unfloor_px = SmallUnfloorPixels();
        small_unfloor = !box_own && r.box.guest && (box_state == 2 || box_state == 4) && have && unfloor_px &&
                        r.peak <= unfloor_px;
        answer = box_own || small_unfloor ? last : std::max(last, StaleMin());
        lifted = answer != last;
        real = true;
        draws = r.draws;
        r.answered = true;
        r.real = true;
        r.answer = answer;
        break;
      }
      if (too_old) {
        const u32 occluded = OccludedAnswer();
        answer = std::max(occluded, StaleMin());
        lifted = answer != occluded;
        real = true;
        draws = r.draws;
        r.answered = true;
        r.real = true;
        r.answer = answer;
        break;
      }
      if (timed_out) {
        why = kNotReady;
        r.answered = true;
        r.real = false;
        r.answer = fallback;
        break;
      }
      lock.unlock();
      if (submit_through) {  // lp3-nx (2026-11-28, t42-early-occlusion.md): once a wait, outside g_mutex
        RequestEarlySubmit(submit_through, 1);
        submit_through = 0;
      }
      std::this_thread::sleep_for(std::chrono::microseconds(100));
      lock.lock();
    }
    if (waiting) {
      waited_us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
      g_allowance_us = std::max(0.0, g_allowance_us - waited_us);
    }
  }
  if (waiting) {
    const uint64_t us = uint64_t(waited_us);
    g_waited_us.fetch_add(us, std::memory_order_relaxed);
    g_waits.fetch_add(1, std::memory_order_relaxed);
    g_wait_by_mode_us[early_mode ? 1 : 0].fetch_add(us, std::memory_order_relaxed);  // lp3-nx (2026-11-28, t42-early-occlusion.md)
    g_waits_by_mode[early_mode ? 1 : 0].fetch_add(1, std::memory_order_relaxed);
    uint64_t longest = g_longest_us.load(std::memory_order_relaxed);
    while (us > longest && !g_longest_us.compare_exchange_weak(longest, us, std::memory_order_relaxed)) {
    }
    // lp3-nx (2026-11-26, docs/diag/stalls-t20.md 5.1): render-thread queue lag (END not marked yet) against the GPU
    // one frame behind (marked).
    const u32 bucket = timed_out ? kWaitBuckets - 1
                       : us < 1000  ? 0
                       : us < 4000  ? 1
                       : us < 8000  ? 2
                       : us < 16000 ? 3
                       : us < 33000 ? 4
                                    : 5;
    g_wait_hist[bucket].fetch_add(1, std::memory_order_relaxed);
    (marked_at_start ? g_wait_marked : g_wait_unmarked)[timed_out ? 1 : 0].fetch_add(1, std::memory_order_relaxed);
  }
  // lp3-nx (2026-11-26, lights-t20.md I3): every answer while the draw log takes the frame, read with its flare draws.
  if (g_burst.load(std::memory_order_relaxed) &&
      g_burst_lines.fetch_add(1, std::memory_order_relaxed) < kBurstLines) [[unlikely]] {
    static constexpr const char *kWhyName[kWhyCount] = {"real", "no host draw", "not ready", "no pool entry",
                                                        "0 before the counter counted", "disabled", "other",
                                                        "the game queued no draw", "game queued none"};
    // lp3-nx (2026-11-27, t24 1.3 (a)): 4, a vertex-buffer box's count too old for box_zero_frames (the address's used).
    // lp3-nx (2026-11-28, t37-box-fuzzy.md): 5, no count of its shape, a nearby box of about its size counted.
    static constexpr const char *kBoxName[6] = {"-", "its count", "no count", "none", "its count too old", "fuzzy count"};
    const char *kind = empty     ? "empty, answered occluded"
                       : too_old ? "stale too old, answered occluded"
                       : stale == 1 ? "stale"
                       : stale == 2 ? "stale after the wait ran out"
                       : real       ? "real"
                                    : "fallback";
    // lp3-nx (2026-11-27, visual-t22.md I1/I3): the age of the count a late answer found and the box lookup, at the end.
    // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): "; own, not floored" after a box hit answered as it is.
    RGPU_INFO("[LP3 occlusion] burst: query {:08X} {} (why {}), {} draw(s), {} host samples -> {}, waited {:.2f} ms "
              "(END marked at the start {}), count age {} frame(s), box {}{}", query, kind, kWhyName[why], draws,
              stale ? 0 : host, answer, waited_us / 1000.0, marked_at_start, age, kBoxName[box_state],
              box_own ? "; own, not floored" : "");
  }
  // lp3-nx (2026-11-27, visual-t22.md F1-F3): the 10 s line's.
  if (box_state)
    (box_state == 1 || box_state == 4 || box_state == 5 ? g_box_hits : box_state == 2 ? g_box_misses : g_box_none)
        .fetch_add(1, std::memory_order_relaxed);
  if (lifted) {
    g_stale_lifted.fetch_add(1, std::memory_order_relaxed);
    (box_state == 2 ? g_lift_miss : box_state == 4 ? g_lift_old : g_lift_nobox).fetch_add(1, std::memory_order_relaxed);
  }
  if (small_unfloor) {  // lp3-nx (2026-11-28, t36-box-miss.md)
    g_small_unfloored.fetch_add(1, std::memory_order_relaxed);
    if (answer == 0)
      g_small_unfloored_zero.fetch_add(1, std::memory_order_relaxed);
  }
  if (box_own) {  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a))
    g_box_own.fetch_add(1, std::memory_order_relaxed);
    if (answer < StaleMin())
      g_box_own_zero.fetch_add(1, std::memory_order_relaxed);
  }
  // lp3-nx (2026-11-28, box lag): the box count age at lookup and the lagged answers.
  if (box_state == 1 || box_state == 4)
    g_box_age_hist[std::min<uint64_t>(box_age_seen, 8)].fetch_add(1, std::memory_order_relaxed);
  if (box_state == 5 && answer == 0)  // lp3-nx (2026-11-28, t37-box-fuzzy.md)
    g_fuzzy_zero.fetch_add(1, std::memory_order_relaxed);
  if (box_own && box_lagged) {
    g_box_lag.fetch_add(1, std::memory_order_relaxed);
    if (answer == 0)
      g_box_lag_zero.fetch_add(1, std::memory_order_relaxed);
  }
  if (lag_big && !box_own) {
    g_box_lag_big.fetch_add(1, std::memory_order_relaxed);
    g_box_lag_big_peak[lag_big_bucket].fetch_add(1, std::memory_order_relaxed);
  }
  if (empty) {
    g_empty.fetch_add(1, std::memory_order_relaxed);
    return answer;
  }
  if (too_old) {
    g_stale_old.fetch_add(1, std::memory_order_relaxed);
    return answer;
  }
  if (stale) {
    (stale == 1 ? g_stale : g_stale_late).fetch_add(1, std::memory_order_relaxed);
    return answer;
  }
  if (!real) {
    g_fallback[why].fetch_add(1, std::memory_order_relaxed);
    return fallback;
  }
  g_real.fetch_add(1, std::memory_order_relaxed);
  // (stalls-t20.md 2.6: the count was taken on the answer after the clamp to lp3_renut_occlusion_min, always 0.)
  if (!host)
    g_occluded.fetch_add(1, std::memory_order_relaxed);
  if (had_prev) {
    g_pairs.fetch_add(1, std::memory_order_relaxed);
    if (std::max(answer, prev) <= 2ull * std::min(answer, prev))
      g_pairs_close.fetch_add(1, std::memory_order_relaxed);
  }
  static std::atomic<uint32_t> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 4)
    RGPU_INFO("[LP3 occlusion] real answer: query {:08X}, {} host samples in {} draw(s) = {} guest pixels (scale {}/{}, "
              "samples guest {} host {}), waited {:.2f} ms", query, host, draws, answer, numerator, denominator,
              guest_samples, host_samples, waited_us / 1000.0);
  return answer;
}

void LogCensus() {
  if (!RealOn())
    return;
  const uint64_t issued = g_issued.exchange(0, std::memory_order_relaxed);
  const uint64_t real = g_real.exchange(0, std::memory_order_relaxed);
  const uint64_t occluded = g_occluded.exchange(0, std::memory_order_relaxed);
  const uint64_t stale = g_stale.exchange(0, std::memory_order_relaxed);
  const uint64_t stale_late = g_stale_late.exchange(0, std::memory_order_relaxed);
  uint64_t why[kWhyCount] = {}, fallback = 0;
  for (u32 i = 0; i < kWhyCount; ++i) {
    why[i] = g_fallback[i].exchange(0, std::memory_order_relaxed);
    fallback += why[i];
  }
  const uint64_t waits = g_waits.exchange(0, std::memory_order_relaxed);
  const double waited_ms = double(g_waited_us.exchange(0, std::memory_order_relaxed)) / 1000.0;
  const double longest_ms = double(g_longest_us.exchange(0, std::memory_order_relaxed)) / 1000.0;
  uint64_t hist[kWaitBuckets];
  for (u32 i = 0; i < kWaitBuckets; ++i)
    hist[i] = g_wait_hist[i].exchange(0, std::memory_order_relaxed);
  uint64_t marked[2], unmarked[2];
  for (u32 i = 0; i < 2; ++i) {
    marked[i] = g_wait_marked[i].exchange(0, std::memory_order_relaxed);
    unmarked[i] = g_wait_unmarked[i].exchange(0, std::memory_order_relaxed);
  }
  const uint64_t harvested = g_harvested.exchange(0, std::memory_order_relaxed);
  const uint64_t pairs = g_pairs.exchange(0, std::memory_order_relaxed);
  const uint64_t close = g_pairs_close.exchange(0, std::memory_order_relaxed);
  // lp3-nx (2026-11-27, visual-t22.md F1-F3).
  const uint64_t empty = g_empty.exchange(0, std::memory_order_relaxed);
  const uint64_t box_hits = g_box_hits.exchange(0, std::memory_order_relaxed);
  const uint64_t box_misses = g_box_misses.exchange(0, std::memory_order_relaxed);
  const uint64_t box_none = g_box_none.exchange(0, std::memory_order_relaxed);
  const uint64_t stale_old = g_stale_old.exchange(0, std::memory_order_relaxed);
  const uint64_t lifted = g_stale_lifted.exchange(0, std::memory_order_relaxed);  // lp3-nx (2026-11-27, t23 2.1)
  // lp3-nx (2026-11-28, t36-box-miss.md): exchanged even when the early return below skips the line.
  const uint64_t small_unf = g_small_unfloored.exchange(0, std::memory_order_relaxed);
  const uint64_t small_unf_zero = g_small_unfloored_zero.exchange(0, std::memory_order_relaxed);
  const uint64_t lift_miss = g_lift_miss.exchange(0, std::memory_order_relaxed);
  const uint64_t lift_old = g_lift_old.exchange(0, std::memory_order_relaxed);
  const uint64_t lift_nobox = g_lift_nobox.exchange(0, std::memory_order_relaxed);
  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)).
  const uint64_t boxes_up = g_boxes_up.exchange(0, std::memory_order_relaxed);
  const uint64_t boxes_guest = g_boxes_guest.exchange(0, std::memory_order_relaxed);
  const uint64_t boxes_none = g_boxes_none.exchange(0, std::memory_order_relaxed);
  const uint64_t box_own = g_box_own.exchange(0, std::memory_order_relaxed);
  const uint64_t box_own_zero = g_box_own_zero.exchange(0, std::memory_order_relaxed);
  // lp3-nx (2026-11-28, box lag): exchanged even when the early return below skips the lines.
  const uint64_t slot_stored = g_box_slot_stored.exchange(0, std::memory_order_relaxed);
  const uint64_t lag_n = g_box_lag.exchange(0, std::memory_order_relaxed);
  const uint64_t lag_zero = g_box_lag_zero.exchange(0, std::memory_order_relaxed);
  const uint64_t lag_big = g_box_lag_big.exchange(0, std::memory_order_relaxed);
  const uint64_t fuzzy_tried = g_fuzzy_tried.exchange(0, std::memory_order_relaxed);  // lp3-nx (2026-11-28, t37-box-fuzzy.md)
  const uint64_t fuzzy_found = g_fuzzy_found.exchange(0, std::memory_order_relaxed);
  const uint64_t fuzzy_zero = g_fuzzy_zero.exchange(0, std::memory_order_relaxed);
  uint64_t fuzzy_rej[kFuzzyRejectCount];  // lp3-nx (2026-11-28, t40-fuzzy-medium.md)
  for (u32 i = 0; i < kFuzzyRejectCount; ++i)
    fuzzy_rej[i] = g_fuzzy_reject[i].exchange(0, std::memory_order_relaxed);
  uint64_t age_hist[9];
  for (u32 i = 0; i < 9; ++i)
    age_hist[i] = g_box_age_hist[i].exchange(0, std::memory_order_relaxed);
  uint64_t lag_big_peak[6];
  for (u32 i = 0; i < 6; ++i)
    lag_big_peak[i] = g_box_lag_big_peak[i].exchange(0, std::memory_order_relaxed);
  uint64_t box_why[kBoxWhyCount];  // lp3-nx (2026-11-27, t25-box-white.md 1.4)
  for (u32 i = 0; i < kBoxWhyCount; ++i)
    box_why[i] = g_box_why[i].exchange(0, std::memory_order_relaxed);
  // lp3-nx (2026-11-28, t41-begin-indexed-vertices.md): exchanged even when the early return below skips the line.
  const uint64_t bi_draws = g_begin_indexed_draws.exchange(0, std::memory_order_relaxed);
  const uint64_t bi_in_query = g_begin_indexed_in_query.exchange(0, std::memory_order_relaxed);
  // lp3-nx (2026-11-28, t42-early-occlusion.md): exchanged even when the early return below skips the line.
  const uint64_t early_req0 = g_early_req[0].exchange(0, std::memory_order_relaxed);
  const uint64_t early_req1 = g_early_req[1].exchange(0, std::memory_order_relaxed);
  const uint64_t early_capped = g_early_capped.exchange(0, std::memory_order_relaxed);
  uint64_t early_res[kEarlyResultCount];
  for (u32 i = 0; i < kEarlyResultCount; ++i)
    early_res[i] = g_early_result[i].exchange(0, std::memory_order_relaxed);
  const uint64_t wait_unsub = g_wait_unsub.exchange(0, std::memory_order_relaxed);
  const uint64_t mode_us0 = g_wait_by_mode_us[0].exchange(0, std::memory_order_relaxed);
  const uint64_t mode_us1 = g_wait_by_mode_us[1].exchange(0, std::memory_order_relaxed);
  const uint64_t mode_n0 = g_waits_by_mode[0].exchange(0, std::memory_order_relaxed);
  const uint64_t mode_n1 = g_waits_by_mode[1].exchange(0, std::memory_order_relaxed);
  if (!(issued | real | stale | stale_late | fallback | empty | stale_old))
    return;
  RGPU_INFO("[LP3 occlusion] 10 s: {} queries issued, {} answered real ({} of them 0 host samples = occluded), {} stale "
            "(the object's last real count: {} with no wait, {} after the wait ran out), {} by the fallback: "
            "game queued none {}, host drew none {}, not ready within the budget {}, no pool entry {}, 0 before the counter counted anything "
            "{}, disabled {}, other {}; waited {:.1f} ms in {} answers (longest {:.1f} ms); empty queries answered "
            "occluded {}; late answers by box: the box had a count {}, had none {}, no box {}; stale too old, answered "
            "occluded {}; late answers lifted by stale_min {} {}; small unfloored (address peak <= {} px) {}, of them 0 "
            "{}; still lifted: box miss {}, box too old {}, no box {}",
            issued, real, occluded, stale + stale_late, stale, stale_late, fallback, why[kGameQueuedNone], why[kNoDraw], why[kNotReady],
            why[kNoSlot], why[kUnproven], why[kDisabled], why[kOther], waited_ms, waits, longest_ms, empty, box_hits,
            box_misses, box_none, stale_old, StaleMin(), lifted, SmallUnfloorPixels(), small_unf, small_unf_zero,
            lift_miss, lift_old, lift_nobox);
  // lp3-nx (2026-11-28, t41-begin-indexed-vertices.md): a line of its own (the line above keeps its form for the parsers).
  RGPU_INFO("[LP3 occlusion] 10 s BeginIndexedVertices: {} draws queued, {} of them inside an open query",
            bi_draws, bi_in_query);
  // lp3-nx (2026-11-27, t24-light-fire.md 1.3 (a)): a line of its own (the line above keeps its form for the parsers).
  // lp3-nx (2026-11-27, t25-box-white.md 1.4): the vertex-buffer boxes come from UE3's box VS through the declaration;
  // why the rest made none, at the end.
  if (StaleByBoxOn())
    RGPU_INFO("[LP3 occlusion] 10 s boxes: made from Draw*UP / Begin*Vertices copies {}, from the declaration (UE3 box "
              "VS) {}, none (unreadable or not positions) {}; box hits {}, misses {}; answered their own box's count "
              "unfloored (lp3_renut_occlusion_box_zero_frames {}) {}, of them below stale_min {}; vertex-buffer draws "
              "with no box: not the box VS {}, not whole 36-vertex boxes (1-8) {}, no declaration {}, no POSITION1/2 {}, "
              "not FLOAT3 {}, stride or range {}, unreadable {}, not finite {}",
              boxes_up, boxes_guest, boxes_none, box_hits, box_misses, BoxZeroFrames(), box_own, box_own_zero,
              box_why[kBoxNotUe3], box_why[kBoxCount], box_why[kBoxNoDecl], box_why[kBoxNoElement],
              box_why[kBoxNotFloat3], box_why[kBoxRange], box_why[kBoxUnreadable], box_why[kBoxNotFinite]);
  // lp3-nx (2026-11-28, box lag): a line of its own (the lines above keep their form for the parsers).
  if (StaleByBoxOn())
    RGPU_INFO("[LP3 occlusion] 10 s box lag: box counts stored at collection {}; box count age at lookup 0..7,8+: {} {} {} {} {} {} {} {} {}; "
              "answered a lagged own-box count at once (lp3_renut_occlusion_box_lag_frames {}, peak <= {} px) {}, of them 0 {}; "
              "lagged but too big, floored {}; floored peaks <=128 {}, <=256 {}, <=1024 {}, <=4096 {}, <=16384 {}, more {}; "
              "fuzzy (lp3_renut_occlusion_box_fuzzy_pixels {}) tried {}, found {}, of them 0 {}; "
              "fuzzy rejects: none loose {}, peak {}, age {}, ratio {}, distance {}", slot_stored, age_hist[0], age_hist[1], age_hist[2], age_hist[3],
              age_hist[4], age_hist[5], age_hist[6], age_hist[7], age_hist[8], BoxLagFrames(), BoxLagPixels(), lag_n,
              lag_zero, lag_big, lag_big_peak[0], lag_big_peak[1], lag_big_peak[2], lag_big_peak[3], lag_big_peak[4],
              lag_big_peak[5], BoxFuzzyPixels(), fuzzy_tried, fuzzy_found, fuzzy_zero, fuzzy_rej[kFuzzyNone],
              fuzzy_rej[kFuzzyPeak], fuzzy_rej[kFuzzyAge], fuzzy_rej[kFuzzyRatio], fuzzy_rej[kFuzzyDistance]);
  // lp3-nx (2026-11-26, docs/diag/stalls-t20.md 5.1).
  RGPU_INFO("[LP3 occlusion] 10 s waits: <1 ms {}, 1-4 {}, 4-8 {}, 8-16 {}, 16-33 {}, 33+ {}, ran out {}; END marked "
            "by the render thread when the wait began {} ({} ran out), not yet marked {} ({} ran out); late counts kept "
            "for stale answers {}; consecutive real answers of one address within 2x: {} of {} ({:.0f} %)",
            hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], marked[0] + marked[1], marked[1],
            unmarked[0] + unmarked[1], unmarked[1], harvested, close, pairs,
            pairs ? 100.0 * double(close) / double(pairs) : 0.0);
  // lp3-nx (2026-11-28, t42-early-occlusion.md): a line of its own.
  RGPU_INFO("[LP3 occlusion] 10 s early submit (lp3_renut_occlusion_early_submit {}): asked after a batch {} (capped {}), "
            "by a wait {}; lists sent early {}, already sent {}, list empty {}, no kick list left {}, off/closed {}; waits "
            "whose END list was not yet submitted {}; waits with early submit on {} in {:.1f} ms ({:.2f} ms each), off {} in "
            "{:.1f} ms ({:.2f} ms each)",
            g_live_early_submit.load(std::memory_order_relaxed) ? "on" : "off", early_req0, early_capped, early_req1,
            early_res[kEarlySubmitted], early_res[kEarlyCovered], early_res[kEarlyEmpty], early_res[kEarlyNoList],
            early_res[kEarlyOff], wait_unsub, mode_n1, double(mode_us1) / 1000.0,
            mode_n1 ? double(mode_us1) / 1000.0 / double(mode_n1) : 0.0, mode_n0, double(mode_us0) / 1000.0,
            mode_n0 ? double(mode_us0) / 1000.0 / double(mode_n0) : 0.0);
}

}  // namespace renut::gpu::occlusion
