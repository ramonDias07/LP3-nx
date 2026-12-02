/**
 * @file    gpu/render/occlusion.h
 * @brief   lp3-nx (2026-11-26, docs/diag/glow-silhouette-t16.md): occlusion queries counted by the host GPU.
 *
 * Renut runs no GPU packets, so D3DQuery_GetData had no counts to give and every query was answered "1000 samples
 * passed" (d3d/hooks/state.cpp AnswerOcclusionQuery): Unreal Engine 3 never culled anything by occlusion, and its lens
 * flares, drawn with the depth test off and hidden only by their query's coverage, showed through walls. With
 * lp3_renut_occlusion_real (deko3d) D3DQuery_Issue's BEGIN and END become marks in the render thread's queue, between
 * the draws the game issued around them; each mark reports the GPU's samples-passed counter into a query pool, the
 * query's draws are drawn (they are colour-masked and write no depth: "inert" otherwise), and GetData answers
 * end - begin in guest pixels.
 *
 * A query answers the fallback (lp3_renut_query_samples, 1000) when no host draw was recorded between its marks (the
 * shadow-frustum queries draw through D3DDevice_BeginIndexedVertices, which is not hooked: a count of 0 would remove
 * their shadows), when its result is not there within the wait budget, when no pool entry is left, and until the
 * counter has given one count above 0 (a counter that does not count would cull everything).
 * lp3-nx (2026-11-27, docs/diag/visual-t22.md F1-F3): with lp3_renut_occlusion_empty_zero a query the game queued no
 * draw for is answered occluded instead; with lp3_renut_occlusion_stale_by_box late answers take the last count of the
 * same occlusion box (NoteQueuedBox), not of the pooled query object; lp3_renut_occlusion_stale_max_frames caps its age.
 * lp3-nx (2026-11-27, docs/diag/t24-light-fire.md 1.3 (a)): the boxes of vertex-buffer draws too (NoteQueuedBoxGuest);
 * with lp3_renut_occlusion_box_zero_frames a recent count of the query's own box answers as it is, 0 included (not
 * floored by lp3_renut_occlusion_stale_min).
 *
 * Threads: Issue and Answer run on the game's threads without State().mutex; the marks, NoteDrawLocked and
 * CollectLocked run with State().mutex held (the render thread). Guest memory is written only by the caller of Answer,
 * for the query the game itself passed to GetData: a released query is never written.
 */
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <rex/types.h>

namespace renut::gpu::occlusion {

// lp3_renut_query_samples (1..100000): the answer of a query that has no real count.
u32 FallbackSamples();

// A game thread, after the game's own D3DQuery_Issue(query, flags) ran: BEGIN (2) and END (1) of an occlusion query
// (type 9) are queued as marks for the render thread. Nothing with lp3_renut_occlusion_real off.
void Issue(u32 query_va, u32 flags);

// A game thread, D3DQuery_GetData of an issued occlusion query: its samples passed in guest pixels ('real' true), or
// the fallback. Waits for a result that is not there yet, within the budget (lp3_renut_occlusion_wait_us,
// lp3_renut_occlusion_budget_ms); never longer. lp3-nx (2026-11-26, lp3_renut_occlusion_stale): or answers the object's
// last real count ('real' true) instead of waiting, and instead of the fallback when the wait runs out.
u32 Answer(u32 query_va, bool &real);

// The draws queued while a query is open on the game's side (backend/queued.cpp): one with none is answered the
// fallback at once, without waiting for the render thread.
extern std::atomic<bool> g_counting;
extern std::atomic<uint32_t> g_queued;
inline void NoteQueuedDraw() {
  if (g_counting.load(std::memory_order_relaxed)) [[unlikely]]
    g_queued.fetch_add(1, std::memory_order_relaxed);
}
// lp3-nx (2026-11-28, docs/diag/t41-begin-indexed-vertices.md): a game thread, a D3DDevice_BeginIndexedVertices draw about
// to be queued (d3d/hooks/draw.cpp): counted for the 10 s line, and as inside a query when one is open on the game's side.
extern std::atomic<uint64_t> g_begin_indexed_draws, g_begin_indexed_in_query;
inline void NoteBeginIndexedDraw() {
  g_begin_indexed_draws.fetch_add(1, std::memory_order_relaxed);
  if (g_counting.load(std::memory_order_relaxed)) [[unlikely]]
    g_begin_indexed_in_query.fetch_add(1, std::memory_order_relaxed);
}
// lp3-nx (2026-11-28, t42-early-occlusion.md): a game thread, at the start of a queued draw / clear / resolve
// (backend/queued.cpp, after FlushDeferredVertices): the first one outside a query after an END asks the render
// thread to send the list holding the batch to the GPU now (lp3_renut_occlusion_early_submit).
extern std::atomic<bool> g_end_armed;
void EarlySubmitAfterBatch();
inline void NoteQueueOutsideQuery() {
  if (g_end_armed.load(std::memory_order_relaxed) && !g_counting.load(std::memory_order_relaxed)) [[unlikely]]
    EarlySubmitAfterBatch();
}
// lp3-nx (2026-11-27, docs/diag/visual-t22.md F2, lp3_renut_occlusion_stale_by_box): a game thread, for a draw queued
// while a query is open on the game's side, with its stream-0 vertices (Draw*UP / Begin*Vertices; big-endian guest
// bytes, 'stride' a vertex): the first such draw of the query gives its box (the extents and centre of the first three
// floats of each vertex), which its stale counts are kept and looked up by. Takes the occlusion lock; nothing with the
// key off, with no vertices or a stride under 12 bytes.
void NoteQueuedBox(const u8 *vertices, size_t bytes, u32 stride);
// lp3-nx (2026-11-27, docs/diag/t24-light-fire.md 1.3 (a), lp3_renut_occlusion_stale_by_box): the same for a draw of
// vertices 'first_vertex' .. + 'vertex_count' of the device's vertex buffers (DrawVertices, no Draw*UP copy): UE3's
// query boxes (VS 75B5565F, 36 vertices) are such draws. lp3-nx (2026-11-27, docs/diag/t25-box-white.md 1.4): only that
// vertex shader's draws get a box: box b = vertex / 36, its origin POSITION1[b] and size POSITION2[b] (FLOAT3) read from
// guest memory here, on the game thread, through the device's declaration (each element's stream fetch constant: base,
// size, endian; the device's stride; the element's offset), inside the fetch constant's buffer and physical memory, on
// committed pages (else no box, counted by reason in the 10 s boxes line). Nothing with
// lp3_renut_occlusion_box_zero_frames 0 (or the by-box key off).
void NoteQueuedBoxGuest(u32 device_va, u32 first_vertex, u32 vertex_count);

// State().mutex held. True between the marks of a query that has a pool entry: its draws are not skipped as inert
// (render/draw.cpp), and each one recorded calls NoteDrawLocked with the scale (host pixels per guest pixel on an axis,
// numerator / denominator) and the sample counts (the console's, the host target's) of the target it is drawn into.
extern bool g_drawing;
void NoteDrawLocked(u32 scale_numerator, u32 scale_denominator, u32 guest_samples, u32 host_samples);

// State().mutex held, when frame slot 'slot' is about to record again (its earlier lists have run on the GPU): the
// results of its queries are kept and its pool entries are free.
void CollectLocked(u32 slot);

// The 10 s report's line (banjo_renut_tuning.cpp); nothing with lp3_renut_occlusion_real off or with no query.
void LogCensus();

}  // namespace renut::gpu::occlusion
