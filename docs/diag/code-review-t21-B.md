# Code review t21-B: draw.cpp + gpu_profile.cpp (uncommitted diff, 2026-11-26)

Scope: `git diff -- app/src/renut_engine/gpu/render/draw.cpp app/src/renut_engine/gpu/backend/gpu_profile.cpp`.
Read-only review; nothing was built. Line numbers are those of the working tree.

Verdict: no blockers found. The fmt argument counts all match, and nothing on the default path costs more than a byte
store or a static-bool test. The probe's GPU sync is sound: the slot fence signals with flush=true, and the buffers are per
slot and reused only after `WaitSlotLocked`. Change (1) is mostly an improvement. It does change the picture in a few
cases besides the false alarm, though, and it is not behind a cvar. Details below, most severe first.

---

## 1. SyncColorViewLocked: `alias->write_seq <= surface->write_seq` (draw.cpp:17023)

### 1.1 Where write_seq is stamped, and where it is not

Stamped (colour):
- draws, for the colours whose mask is non-zero: FastDrawLocked draw.cpp:12628, DrawStateLocked draw.cpp:14856.
- the colour clear's own targets (`flags` bit i): draw.cpp:16168.
- the 7e3 encode itself (the resolve source): draw.cpp:17154.
- EDRAM inheritance (blur_renut_edram_inherit): draw.cpp:2835.
- EDRAM carry (banjo_renut_edram_carry): draw.cpp:2987.
- the UI scale: ui_scale.cpp:198/277.

Not stamped (they bump `writes` and, for the first one, `bound_serial`):
- **Alias clears in ClearTargets** (draw.cpp:16262): every other view of the cleared EDRAM is bound (`BindTargets(a)`, so
  `bound_serial` goes up), cleared and `++writes`, but `write_seq` stays as it was. The new comment ("colour clears
  (only the cleared colours)") does not say that a view cleared through another view's clear now looks *older* to
  SyncColorViewLocked.
- SMAA (smaa.cpp:671): `++surface->writes` only.
- `DepthHandOverBeforeBindLocked` writes the image back, but that restores old content, so this one is fine.

### 1.2 Visible behaviour changes. Only the 3F to 0x36 encode draws pixels, so only cases that change whether it runs matter

The function only draws in one case: `latest` is a single-sample 3F view, the surface is a 0x36 view, and the encode PS
exists. Every other outcome is a census counter, the "not carried" warning, or a `lp3_renut_diag_drawlog_on_stale`
burst.

| # | Sequence (bind order / write order) | Before | After | Per Xenos |
|---|---|---|---|---|
| a | 3F drawn; later 06 bound by a depth/stencil-only clear (no colour write); 3F *not* bound after 0x36; resolve via 0x36 | latest=06, NOT carried + warning + stale burst; no encode | 06 filtered, latest=null, census[0] (or the spared path); no encode | Same pixels. Only the false alarm and its burst go away (the intended fix) |
| b | 3F drawn (seq 10); 0x36 written **whole** (UE3 restore pass, seq 20); 3F bound again without a write (depth-only clear, or a colour-mask-0 pass through a 3F MRT); resolve via 0x36 | latest_fp10=3F; `synced_writes != 3F->writes` (3F written since the last sync), so the encode **overwrites the restore with stale 7e3** | 3F filtered, no encode, the restore is kept | After is correct: the 0x36 write is the newest EDRAM content |
| c | As b, but the 0x36 write is **partial** (a small draw or a rect clear stamped through 0x36) | the encode brings in the 3F scene and loses the partial write | no encode. 0x36 holds only its own partial write over whatever it had before (possibly **no scene: black/stale**) | Neither is right: the EDRAM holds the scene with the partial write over it. Before is closer to Xenos. This is the one regression risk (see 1.3) |
| d | 3F drawn; encode (0x36 seq 11); then a **real** 06 draw (seq 12); resolve via 0x36, prefer_7e3 on | latest=06, latest_fp10=3F (its bound_serial is still > 0x36's: the encode does not bump the surface's bound_serial). Prefer 3F, "in sync", no encode | 3F filtered (10 <= 11), latest=06, NOT carried + warning + **stale burst** | Same pixels (the 06 write is still not carried). The warning is now a true positive. The burst costs frames only with the burst cvar on |
| e | 3F written after 0x36's last write; 06 written after both; prefer_7e3 on | encode 3F (ignores the newer 06) | same | Unchanged (an existing hack) |
| f | prefer_7e3 **off**: 3F written after 0x36; 06 bound later but not written | latest=06, NOT carried, no encode | 06 filtered, latest=3F, **encode** | After is correct |
| g | 0x36 holds only a spared clear (lp3_renut_clear_spares_7e3_alias through 06); 3F bound again after it without a write | latest_fp10=3F, regular path. The synced check said "in sync" (3F unchanged since the last encode), so **0x36 kept the white clear** (white cave) | 3F filtered, `!latest_fp10`, so the spared path runs, the synced check is skipped, and the encode runs **once** (`++writes` then ends the spared state) | After is correct (it fixes a remaining white-cave hole) |
| h | Clear through 06 with spares **off**: 3F and 0x36 both alias-cleared (no stamp); resolve via 0x36 | 3F bound later, so encode the clear colour (0x36 holds that clear anyway) | depends on stale seqs: either encode or skip | Same pixels: both views hold the same clear. Edge: if 0x36's `alias_rect` was empty or its `BindTargets` failed, 0x36 is not cleared and now keeps its old picture |
| i | the edram_wiped clear in ResolveTargetsLocked (draw.cpp:~17570) stamps the 0x36 surface just before SyncColorViewLocked | aliases cleared after it bound later, so 06 gives NOT carried and 3F gives encode of the clear | the alias stamps are missing, so they are filtered | Same pixels (all hold the wipe colour) |

Side effect on the resolve skip: when the encode is suppressed, the surface's `writes` does not change, so
`banjo_renut_resolve_skip` may now skip a resolve that ran before. That is consistent with the filter. It only matters
if the filter is wrong (case c).

Census: after an encode, a later resolve with nothing new now counts as "no other format drawn since" (n[0]) rather
than "already in sync" (n[1]). Old and new 10-second census lines are not comparable.

### 1.3 Findings

- **should-fix: draw.cpp:17023, the correctness change is not behind a cvar.** Every other LP3 view heuristic
  (`lp3_renut_view_prefer_7e3`, `lp3_renut_view_spared_7e3`, `lp3_renut_clear_spares_7e3_alias`) can be A/B'd. This one
  cannot, and case c can change the picture (a partial 0x36 write after the 3F scene, then a bind-only of 3F). Suggested:
  `lp3_renut_view_written_since` (default on, kInitOnly), read once into a static bool and tested before the compare.
- **should-fix (comment/accuracy): draw.cpp:17019-17022.** The list of stamping sites leaves out alias clears
  (draw.cpp:16262) and SMAA (smaa.cpp:671), which bump `writes` and, for alias clears, `bound_serial`, but not
  `write_seq`. Either say so in the comment, or stamp them. Stamping alias clears also moves the EDRAM depth restore's
  and blur inherit's ordering (surfaces.cpp:1288/1321/1753), so that is a separate, tested change. For case c, a cheap
  guard: keep the old behaviour (do not filter) when the 3F alias holds writes the surface has never taken
  (`surface->synced_view != alias || surface->synced_writes != alias->writes`) **and** the surface's own write since
  then was not a whole-surface write. That needs a "last write was whole" bit. If that is too much, at least log
  (once) when the new filter is what suppresses an encode, so case c shows up in logs.
- nit: case d now starts `lp3_renut_diag_drawlog_on_stale` bursts on real (true-positive) 06-over-7e3 resolves, which
  before were hidden as "in sync". With the probe on, each one also adds a probed frame. Expect more bursts in tests
  that run with the burst cvar.

---

## 2. Cost / behaviour with profile, drawlog and probe OFF

All fine:
- FastDrawLocked: two `bool` stores (draw.cpp:12435, 12463), only inside the `key_inputs` block (not per draw).
  FastState: `lp3_generic_pipeline` + `lp3_variant_state` fall into the 7-byte padding after `profile_label_shaders`
  (draw.cpp:10967-10971; `export_none` is 8-aligned, then pad, u32, bool, pad to 8). Size and the hot layout stay the same.
- The `Lp3ProfileVariantStateLocked` calls are inside `gpu_profile::Timed()` plus `by_shader` (draw.cpp:12610-12622) and
  `DiagGpuShadersOn()` (draw.cpp:14836).
- DrawLog: the extra `&ps_constants` argument is free. The new lines are after `DrawLogFrameLocked`. The resolve
  drawlog lines are inside the existing `DrawLogFrameLocked` test (draw.cpp:17585).
- `Lp3ValueProbeOn()`: a guarded static bool (no lock under -fno-threadsafe-statics), tested once per colour resolve
  (draw.cpp:17951) and per slot completion (draw.cpp:15329). Nothing is allocated while it is off.
- gpu_profile.cpp: everything new is under `CountersOn()` / `slot.frag_pool` / `slot.passed_pool`.
- SyncColorViewLocked: one extra compare per alias.

nit: `Lp3ProfileVariantStateLocked` adds an atomic load plus an `unordered_map` find to every timed draw once `seen` is
non-empty (draw.cpp:2549-2551). That is render-thread CPU in the 1-in-8 sampled frames. It is profile-only, but it
inflates the CPU side of exactly the frames being measured. A cheaper gate: skip the find when `logged >= kMaxLogged`
and every entry is `done` (keep a counter of open entries).

---

## 3. Value probe: GPU sync and correctness

Sync checked, OK:
- The copies use plume's image-to-buffer path (plume_deko3d_commands.cpp:~1716), which puts a full barrier before the
  copy and a full barrier with L2 invalidate after it. The slot fence is `dkQueueSignalFence(..., true)` (flush,
  plume_deko3d_commands.cpp:2399). `Lp3CompleteProbesLocked` runs from `CompleteMemExportsLocked` after
  `WaitSlotLocked` (video.cpp:1032, 1142, draw.cpp:9565). `map` with a range drops the CPU-cached lines. This is the same
  contract as the existing `QueueResolveReadbackLocked` copy path.
- Per-slot buffer, list and `used` (`g_lp3_probe_*[s.frame]`). `used` is reset only when that slot's list is consumed.
  Mid-frame `SubmitAndWaitLocked` (WaitForExportsLocked) submits before it completes, so the copies recorded so far have
  run. WaitAllSubmitted skips the current slot when it is not submitted. No read-before-finish path found.
- The copy reads the dest after `TransitionTextureLocked(dest, SHADER_READ)` from the resolve, and the transition to
  COPY_SOURCE adds the barrier. Handed-over destinations (`handed_from` / `held_current`) are skipped. The mips are not
  touched.

Findings:
- **should-fix (diagnostic accuracy): draw.cpp:15216-15241.** The probe samples whole rows of the **whole
  allocation** (`alloc_width`, rows spread over `alloc_height`), not the region this resolve wrote (`dest_x/dest_y` plus
  the clamped `src` rect, scaled). Resolves into a part of a larger destination are common: quarter-size downsamples
  into a corner, Blur's 1x1 into a 640x360. For those, the max/mean/>1/>31 counts mix in texels from other resolves or
  stale ones, and the line looks like a measurement of this resolve. Pass `host_x, host_y` and `rect` (host pixels; they
  are in scope at the call site) and limit x to `[host_x, host_x + rect.w)` and the rows to `[host_y, host_y + rect.h)`.
  The copy can then also be narrower.
- nit: draw.cpp:15257, `raw_7e3` only when the dest host format is `R10G10B10A2_UNORM`. With
  `renut_format_10bit_exact` off, the 2_10_10_10 formats use `R16G16B16A16_UNORM` (format.cpp:76-90). A 0x36 resolve
  then decodes as 0..1 UNORM16 and is not flagged. Either decode 7e3 from `round(v*1023)` for that host format too, or
  log "(10-bit words in UNORM16, not decoded as 7e3)".
- nit: draw.cpp:15282, `map` / cache-invalidate of the full 4 MiB per completion. Mapping `[0, max(offset + rows*row_bytes))`
  is enough. Probe-only.
- nit: 16 rows x 2 full barriers per resolve (about 32 full barriers per resolve, so hundreds to about 2000 in the probed
  frame). This is already documented. A single `copyTextureRegion` of a 16-row strip (rows y0..y0+15, contiguous) would
  cost 2 barriers, at the price of less even sampling.
- nit: `g_lp3_probe_buffer` is released only at exit and never retired via `Video::RetireLocked`. That is fine because
  the cvar is kInitOnly, but device teardown (BeginShutdown, then destroying the device) may free the device under a
  live raw `RenderBuffer*`. Check that the leaked buffer outlives nothing that asserts.

---

## 4. Profile tags, variants log, samples-passed pool

- nit: draw.cpp:2525, `static std::unordered_map seen` grows by one entry for every PS ever seen on a generic
  pipeline or variant while `logged < 64`. PSes that never get their own pipeline never complete, so `logged` may never
  reach 64 and the map is bounded only by the shader count. That is harmless (some thousands of entries), but the
  per-draw find (section 2) applies.
- nit: semantics of the `[lp3 variants]` line. The pair (first generic, first specialised) is keyed by PS hash only.
  A PS used with two pipeline keys, one already built and one pending, logs the "replacement" at its first draw on the
  built key, which is not the moment its pending variant arrived. Keying by `(ps->hash, pipeline)` or by the
  FastPipeline entry would match the stated intent. This is acceptable for a rough log.
- nit: draw.cpp:12477-12500, the `banjo_renut_fast_draw_verify` branch replaces `f.pipeline` without refreshing
  `f.lp3_generic_pipeline`. With verify on, the tag may describe the old answer. Verify-only.
- nit: the `[generic pipeline]` tag in DrawStateLocked uses `LastPipelineProvisionalLocked()`. The chain-reuse path
  (draw.cpp:14632) needs `preuse.lookups == PipelineLookupsLocked()`, so the last lookup is the previous draw's with the
  same key, and the comment's claim holds. OK.
- gpu_profile.cpp: the pool is created only when frag and zcull succeeded. Counter 2 = `DkCounter_SamplesPassed`, the
  same constant as occlusion.cpp:91, and nothing resets the counter. Index `slot.count`, the pool `kMaxMarks`, and the
  `count + 2 < kMaxMarks` guard are the same as for frag. 16-byte entries read as `p[i*2]` match `f[i*2]`. The format
  string has 10 placeholders and 10 arguments. OK.
- nit: gpu_profile.cpp:66-67, `g_passed_on` turns on when **any** slot made its pool. If only one of the two slots got
  one (an allocation failure), "M samples passed depth" is accumulated from half the frames but divided by `g_frames`
  and printed as a per-frame value. Either require every active slot to have it, or count frames that had the pool.

---

## 5. fmt / bounds / init / compile

- fmt: every new format string was counted against its arguments, and all match. `[probe]` result: 37 and 37. Not
  probed: 8 and 8. Targets: 7 and 7. Additive constants: 5 per register. Tex slot: 16 and 16. Resolve detail: 11 and 11
  (plus 6 and 6 inside `dest_desc`). Variants: 4 and 4. Profile report: 10 and 10.
- Bit fields checked against texture_layout.h and xenos: signs `dword0 >> 2 & 0xFF`, num format `dword3 & 1`, exp
  adjust 13-18, mip filter 23-24, mip min and max `dword4` 2-5 / 6-9. RB_COLOR_INFO format 16-19, bias 20-25 via
  `int32_t(x << 6) >> 26`. Resolve bias `int32_t(flags) >> 26`. Blend ONE/ADD: destblend 8-12 = 1, comb 5-7 = 0. All
  correct.
- Decoders: half, 11/10-bit unsigned floats (bias 15, denormal `m * 2^(-14-mbits)`) and 7e3 (denormal `m/512`, max
  31.875) are correct. B8G8R8A8 swap is correct.
- The probe offsets: `row_bytes` is a multiple of 256 and `bpp` is a power of two, so `row_bytes / bpp` is exact. The
  bound check is in 64-bit. The decode reads `x * bpp < row_bytes`. In bounds.
- The pixel constants are read through `FloatConstants::Register` (guest big-endian device state), so the
  `__builtin_bswap32` is right.
- nit: DrawLog targets (draw.cpp:10433) dereferences `targets.colors[i]` without a null check.
  `InheritEdramBeforeDrawLocked` guards `!target`. Add `if (!c) continue;` to match.
- nit: the additive-constants cap (draw.cpp:10445) keys on `g_lp3_burst_from`. For `banjo_renut_diag_draw_log_s`
  windows (no LP3 burst) it stays 0, so the cap is 128 for the whole run.
- Static init: `kVariantTags` uses constant init. The function statics (`seen`, `logged`, `on`, `probe_frame`/`index`,
  `burst`/`n`) are touched only under the video lock (render thread / Locked callers), so -fno-threadsafe-statics
  is fine. `std::vector g_lp3_probes[2]` uses constant init (C++20 constexpr ctor). The `detail::` globals have external
  linkage like their neighbours.
- Compile: `plume_deko3d.h` is included (draw.cpp:78). `Deko3DPipeline::Type` and `Deko3DGraphicsPipeline::provisional`
  (atomic<bool>) exist (plume_deko3d.h:343-382). `g_lp3_burst_from/to` are in `renut::gpu` (draw.cpp:10348) and visible
  from `detail`. `pipeline` and `ps` are in scope at both call sites. `seen.contains` (C++20) is already used in the file.
  No compile problem found.
