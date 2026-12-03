# v0.1 review, second round: the gap files (shader hooks, draw.h, menu text, foreign default-true keys)

Repo `trabalho/lp3-nx`, branch `renut-wip`, HEAD `0fd0917a`, base `bac0436f`. This was a read-only review: nothing was built or run.
It does not repeat `review-v01-render.md`. Line numbers are HEAD's. Paths are relative to `app/src/renut_engine/gpu/` unless marked otherwise.

## Table 1: defects

| ID | Severity | file:line | What is wrong | Concrete failure scenario | Proposed fix | Confidence | How to confirm |
|---|---|---|---|---|---|---|---|
| G1 (= D1, Q2) | Medium-High (picture) | render/textures.cpp:2653, with 2584-2590 and 2687 / 2718-2722 | A stacked texture filled by the LP3 alias (`stack_src`, a GPU copy from the 16x512 resolve) is published with `fx->slot_texture = !depth_source && !stacked_source`, so the flag is true. Two things leave it that way: `CopyStackedFromResolveLocked` never sets `gpu_written`, and `content_hash` stays 0 (textures.h:103). | Frame N does a full bind: copy, `uploaded = true`, `checked_frame = N`. On frame N+1 the texture memo (draw.cpp:6273) or object (draw.cpp:5686) holds, because the fetch words and page epoch are unchanged (see G2), so `RefreshBindingLocked` runs. It passes the `slot_texture` / `gpu_written` / `checked_frame` gates, `CheckedHash` hashes guest memory, the result is not 0, and the guest bytes are uploaded over the copied LUT. That memory is zero or stale: the commit text for `lp3_renut_stacked_resolve_alias` says it gave a black grade. `checked_frame` is now N+1, so no full bind repairs it that frame. | `fx->slot_texture = !depth_source && !stacked_source && !stack_src;`. This is safe: `RefreshBindingLocked` then returns true at 2687, before any hash or upload, and keeps the copied image. It is not sufficient alone; see G2. | High that the path exists. Medium that it fires in play: that depends on `FineTextureEpochs()` being on and the memo or object holding across frames. | Run with `g_ab_off_plain = 32`, which turns off the refresh path, and compare the grade against the normal run. Or add a one-shot log in `RefreshBindingLocked` when `t->depth > 1 && !t->gpu_written` reaches `Upload`. |
| G2 | Medium (picture: stale grade) | render/draw.cpp:22643-22658; render/textures.cpp:~2480 | The only page-epoch bump on a colour resolve made for a stacked alias needs both `asura_renut_stacked_resolve_alias` (default **false**, textures.cpp:861) and `dest->has_stacked_alias`. Only the asura path sets that flag; the LP3 `stack_src` path never does. | UE3 re-resolves the grading LUT when the grade changes (fades, menus, area changes, damage tint). The 16x512 strip is updated on the GPU, but nothing bumps the stacked texture's page bucket. The memo and object paths keep answering through `RefreshBindingLocked`, and the "once a frame" re-copy at 2584-2590 only runs on a full bind. With G1 fixed, the stacked LUT keeps its first copy until some unrelated epoch change. Without the G1 fix, it gets guest memory instead. | In `BindTextureLocked`, set `stack_src->has_stacked_alias = true` next to the `stacked_source` one. In draw.cpp, move the `if (dest->has_stacked_alias) { ++g_texture_epoch; BumpTexturePage(dest->base_page); }` bump out from under `stacked_alias_on` (it is cheap: one flag test per colour resolve). | Medium. I did not check that the game re-resolves the LUT during play rather than once per level. | Fade into a menu or pause with tinting and back: the grade should follow. Or log `CopyStackedFromResolveLocked` calls per frame against the strip's resolve count. |
| G3 (= D3, Q3) | Low (hitch only) | render/pipeline.cpp:1426; pipeline.h:115 | `Specialised()` loops `i < 20`, but `sasrt_words` has 24 words. Words 20-23 (fetch constants 8-15's conversion words, spec constants 978+, pipeline.cpp:617-623) are not tested. | Take a key whose only non-zero specialisation is in words 20-23: no `bool_mask`, `fetch_types`, `alpha_func`, `tess_kind`, `fetch_pad`, or words 0-19. `Specialised` returns false, so pipeline.cpp:1642 skips the "generic now, own variant on the prebuild worker" path. The exact key is then built synchronously on the render thread: one compile stall the first time. Pixels are correct, because the key keeps words 20-23. In practice it is rare: a shader with conversion words on slots 8-15 nearly always has `fetch_types` or bools set as well. `RoundSpecialised` (875) loops over all 24 words, so the urgent flag is right. | `for (uint32_t i = 0; i < std::size(key.sasrt_words); ++i)` | High (verified) | Count synchronous builds whose key has words 20-23 non-zero and words 0-19 zero (one log in `GetPipelineLocked` after the `Specialised` branch). |
| G4 | Info (latent) | app/src/game_menu_text.h, `H_MSAA` in 11 of 12 languages | The `H_MSAA` help text has a literal `%` ("about 9 % lower" and its translations; FR reads as `% d`, IT as `% i`). It is safe today, because `Tr(H_MSAA)` is drawn with `AddText` and never used as a format (game_menu.cpp:545). | If someone later wraps it in `TrS`, `TrD` or `TrDD`, it becomes a format with a conversion and no argument, which is undefined behaviour or a crash in those languages. | Optional: write `%%` and switch to `TrD`, or leave it and add a comment. | High that it is not a defect today | none needed |
| G5 | Info | d3d/hooks/shader.cpp:502-551 | `DeclarationWithShaderInputsLocked` keeps a static `std::map` that only grows, keyed by declaration pointer, VS pointer and hash. | It is off by default (`s4ep2_merge_shader_inputs = false`, gated at draw.cpp:13317 / 16896). If turned on, it grows with every new declaration and shader pair, and a reused pointer after a declaration is freed is a key alias. | None while the key is off. | High | none needed |

Candidates checked and refuted (no row):
- **shader.cpp**
  - `BindingDeclaration` (730): ids are 1-based, the deque never shrinks, the `strides` memcpy size is `u32[16]` on both sides, and the declaration's `shared_ptr` is never replaced.
  - `InPlaceShaderHash` (377): takes a shared lock and is used only by the occlusion box.
  - `g_last_binding_gen` (622): bumped on every change.
  - The LP3 hook addresses are remapped consistently.
- **draw.h**
  - `FieldOfOffset`: every boundary matches d3d.h:270-318. It covers the 26 texture slots (0x3278-0x32E0), the snapshot at 0x3320, and the device declaration at 0x3118, which equals `kDeviceDeclarationOffset` at draw.cpp:11222.
  - 0x2A70-0x2AA4 (MaxAnisotropy and ZFilter) is classed private, but only `d3d_native_state.cpp` reads it, on the game thread, and folds it into the fetch words. `kFieldPrivate` only feeds a counter (draw.cpp:14924).
- **shader_library.cpp / lp3_shader_pak.cpp**
  - The arrays are reserved before append, so entry pointers stay valid.
  - The `AdoptPak` destructor runs after the merged arrays are assigned.
  - A miss goes to the `absent` set under `map_mutex`.
- **vertex_format.cpp**: `location_mask` and `guest_vertex_bytes` are left out of the layout hash on purpose, and they are derived from fields that are hashed.
- **graphics_options.cpp / surfaces.cpp**
  - The live dynamic low/high values rebuild the steps only when `lo < hi`, capped at `kMaxDynamicSteps` = 10.
  - `DynamicHeight` / `DynamicGpuMs` read cvars on every call. That is a cost note, not a defect; the call rate was not measured.
- **ui_scale.cpp**
  - The `lp3_renut_scene_end` callback also fires at LoadConfig (`SetFlagFromSource`), so its initial value is right.
  - `SceneEndPs` uses `strtoull` on an init-only string.
- **d3d/tags_narrow_map.h**
  - Numbers are at most 10 digits and at most 0xFFFFFFFF.
  - The offset+size sum is done in 64 bits against `limit`.
  - The tag is checked to be 63 or less before the shift.
  - It is off by default (`ssasr_tags_narrow = false`, map "").
- **game_menu_text.h vs game_menu.cpp**
  - I parsed all 76 x 12 strings with a script.
  - Specifiers match in every language for `T_TAB_CONTROLS` (%d), `H_MENUBUTTONS` (%s), `C_DEFAULT_OF` (%s), `H_CONTROL` (%s %d, same order in all), `H_RESET` (%d), `A_UNLOCKED_OF` (%d %d), and `H_DYN_HANDHELD` / `H_DYN_DOCKED` (%d %d).
  - Each use site passes matching types: `TrS(const char*)`, `TrD(int)`, `TrSD(const char*, int)` where `XboxButtonName` returns `const char*`, and `TrDD(int, int)`. See game_menu.cpp:127-145, 535, 542, 557, 729, 736, 774, 1434 and 1553.
  - There are no positional (`%1$`) specifiers and no stray `%` in any format string.
  - The 640-byte buffers truncate safely.
  - `RowOfXLanguage` is bounds-checked.

## Table 2: default-true keys from other ports (render/ and d3d/)

There are 68 default-true keys in render/ and d3d/ whose names do not start with `lp3_` or `renut_`. **52 of them were already default-true in the base `bac0436f`**, which was tested as a whole before LP3 took it. They are summarised at the end and not listed one by one. The 16 below were added or turned on after the base, by merges from other ports.

| Key | file:line | What it does | Affects LP3? (picture / per-draw time) | Recommendation |
|---|---|---|---|---|
| deadpool_up_min_vertex | d3d/hooks/draw.cpp:62 | DrawIndexedVerticesUP copies vertices from MinVertexIndex only, and drops an empty draw. | Exact for legal indices. A game passing an illegal MinVertexIndex would lose vertices. Saves a copy per UP draw. | Keep |
| dmc_end_vertices_flush | d3d/hooks/state.cpp:41 | Queues a Begin*Vertices draw at End rather than at the next hook. | Active: LP3 binds End (t41). Same bytes, earlier queue. | Keep |
| banjo_renut_tile_screen_viewports | render/draw.cpp:301 | A predicated one-tile draw whose viewport overlaps its tile keeps its screen coordinates. | Matters only if LP3 uses predicated tiling. The Katamari case was a wrong offset; this is the hardware's behaviour. | Keep |
| deadpool_push_constants_gpu_valid | render/draw.cpp:328 | Tracks which pushed-constant registers the GPU still holds; compares instead of pushing; NEON group compare. | Saves time per draw. Picture risk only if `gpu_valid` is wrong; `banjo_deko3d_push_constants_verify` can check it. | Keep (run verify once) |
| deadpool_rs_key_words | render/draw.cpp:352 | The fast-draw render-state tag is built only from the bits `MakeKey` reads. | **Picture risk** if any LP3 or merged change makes `MakeKey` read a render-state bit not in this list: the draw would keep a stale pipeline. See also first-round D12. Saves MakeKey work per draw. | Keep, but A/B it once and audit the bit list against `MakeKey` whenever a key field is added |
| deadpool_rs_id_4way | render/draw.cpp:386 | A 4-way table of 4,096 render-state ids instead of 256 direct-mapped slots. | Only fewer misses; 576 KB of heap. No picture effect. | Keep |
| deadpool_clip_plane_skip | render/draw.cpp:424 | Leaves zero clip-plane words alone when they are already zero. | Exact; saves a little per draw. | Keep |
| dmc_renut_stencil_keep_readonly | render/draw.cpp:2804 | A stencil test with all ops KEEP does not count as writing the depth target, so the hand-over is kept. | Same pixels if the KEEP decoding is right. It interacts with LP3's depth hand-over and materialise keys; saves resolve draws. | Keep; include it in any depth-artefact A/B |
| dmc_renut_color_handover_readonly | render/draw.cpp:2824 | A bound colour target with write mask 0 keeps its resolve in its image (not drawn out). | Same pixels by construction. It interacts with LP3's hand-over and materialise accounting (Lp3Rc counters). | Keep; include it in any hand-over A/B |
| asura_renut_spec_written_targets | render/draw.cpp:9320 | Per-target spec constants (7e3 clamp, gamma, bias) only for the targets the colour mask writes. | Fewer pipeline variants. No picture change for unwritten targets. | Keep |
| banjo_renut_tile_twin_merge | render/draw.cpp:15697 | Merges a tessellated draw repeated for the next predicated tile into one draw. | Inert unless LP3 draws tessellated and predicated; the `[renut] tile twins merged` log line shows the count. Costs one check per draw. | Keep; turn off if the log shows 0 merges and you want the check gone |
| dmc_gpu_depth_resolve_float_only_fb | render/draw.cpp:20134 | A depth resolve without words binds only the float target. | Same pixels; a smaller framebuffer per depth resolve. | Keep |
| ssasr_depth_slice_direct | render/draw.cpp:20302 | A depth resolve into stacked slice 1 or more is drawn straight into that layer (no scratch image and copy). | LP3's shadow cascades may take this path. Same floats (A/B 301 in ssasr). | Keep |
| ssasr_resolve_cleared_as_clear | render/draw.cpp:21163 | A colour resolve of a target untouched since its last whole 0/1 clear becomes a clear of the destination rect. | **Picture risk** if LP3's clear tracking is off, for example after `lp3_renut_clear_spares_7e3_alias` (first-round D2) or a clear the port skips: the destination would get a clear instead of the real content. Saves a copy draw. | Keep, but this is the first key to flip when chasing a flat or black resolve |
| banjo_renut_ui_scale_handover | render/draw.cpp:21637 | Before the UI scale pass overwrites the front buffer, a resolve left in it is taken first. | Needed for correctness with the UI scale pass. | Keep |
| ssasr_gpu_round_urgent | render/pipeline.cpp:869 | A specialised pipeline a draw asked for compiles its variants at once on the prebuild worker. | Same pixels; shortens how long draws stay on generic variants. Costs worker CPU, not draw time. | Keep |

Base keys, 52 of them, in short:
- These all came with the base, so none needs an LP3 A/B unless a symptom points at it:
  - `banjo_renut_*` and `banjo_deko3d_*` render-thread and caching paths.
  - `blur_renut_*`: lock-free binds, in-place memo, texture pool.
  - `vivapinata_*`: resolve from sibling, shader round, early kill.
  - `sasrt_*`: stream cache drain, memory emergency, retire stale sets, dynamic CPU-aware, up-one-step, up-memory, GPU words probe.
  - `banjo_deko3d_native_16bit`.
- One base key worth knowing about: `sasrt_smaa_replaces_fxaa` (pipeline.cpp:33).
  - It only acts on pixel shader hash `0x6C215354C35798B8`, which is SASRT's FXAA, and only with `banjo_renut_smaa` on.
  - In LP3 it is inert apart from a hash compare per pipeline build. Turning it off is harmless.

## Q2 answer (textures.cpp:2653)

**Verified.**
- The LP3 stacked LUT copied from the resolve (`stack_src`, 2584-2590) is published with `slot_texture = true`, because 2653 excludes only `depth_source` and `stacked_source`.
- `RefreshBindingLocked` (2680) re-uploads it from guest memory once its gates pass:
  - `CopyStackedFromResolveLocked` (1142) never sets `gpu_written`.
  - `content_hash` stays at its default of 0, so the first fast re-bind on a later frame finds `hash != content_hash` and calls `Upload` from guest memory (2718-2722).

Whether that happens in play depends on the memo or object entry holding across frames. It does hold here, because a colour resolve bumps the page epoch for a stacked alias only under the asura key (off) — see G2.

**Is `&& !stack_src` a safe one-line fix?**
- **Yes, it is safe.** It only makes `RefreshBindingLocked` return true early at 2687 (keep the binding), and that is exactly what it does for every other alias.
- **It is not complete.** With it, the fast path never re-copies, so a re-resolved LUT stays stale until an unrelated epoch change. Pair it with G2: mark `stack_src->has_stacked_alias`, and make the draw.cpp page bump independent of the asura key.
- The first round's other suggestion, refusing in `RefreshBindingLocked` (returning false for a stacked alias so the full bind runs), also works. It costs a full `BindTextureLocked` per frame for that one texture, which is cheap, and it needs no epoch change.
- Either of these two is acceptable:
  - `!stack_src` at 2653 together with the G2 bump.
  - Carrying a `stack_alias` flag in `BindEffects` and returning false for it in `RefreshBindingLocked`.

## Q3 answer (pipeline.cpp:1426)

**Verified.**
- `Specialised()` loops `i < 20`, but `PipelineKey::sasrt_words` has 24 words (pipeline.h:115). The list version 8 static_assert and the comment at pipeline.cpp:750 confirm that words 20-23 were added by LP3 on 2026-11-25.
- Cost of a wrong answer: only a key whose sole specialisation is in words 20-23 is affected. It skips the generic-plus-prebuild path at pipeline.cpp:1642 and is compiled synchronously on the render thread, giving one stall the first time each such pipeline is used.
- Pixels are unaffected (the exact key is built), and so is the urgent compile flag (`RoundSpecialised` loops over all 24 words).
- It is likely rare, because such shaders usually also set `fetch_types` or bools.
- Fix: `i < std::size(key.sasrt_words)`.

## Not done

- I did not audit the bit list in `deadpool_rs_key_words` against every field `MakeKey` reads now, including LP3 and asura additions. That is the highest-value follow-up in Table 2.
- I did not check whether `QueueResolveReadbackLocked` (draw.cpp:18356) ever writes the LUT strip back to guest memory. If it did, the G1 upload would bring back 360-layout bytes with the copy's red/blue swap flag: orange snow (test 11) rather than a black grade.
- I did not check whether UE3 in LP3 re-resolves the LUT every frame or only on grade changes; that decides how visible G2 is.
- The 52 base keys were not judged one by one; they are grouped above.
- Per-draw cost was not measured for any key; all cost statements come from the code.
- `DynamicHeight` / `DynamicGpuMs` call frequency (cvar reads per call) was not checked.
- Nothing was confirmed on the console or the PC bench.
