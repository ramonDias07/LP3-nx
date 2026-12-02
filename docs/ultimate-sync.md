# Ultimate base sync

This port (lp3-nx, Lost Planet 3) started from renut_nx_ultimate_base at commit `55a432d3` (2026-11-23, port 263).

## Synced to port 393 (2026-11-29)

The base's ports 264-393 (base commit `b724b9f6`) came in on the branch `base-sync-393` with
`tools/ult_port_sync.py` (19 base commits), plus a hand pass. The profile folders `pgo-inplace/` and `pgo/` were
listed as hand files so the base's profiles (another game's) did not come in. Ports 345 and 346 (dmc_devil-nx's
stencil-KEEP and colour-mask hand-overs) were already in lp3-nx, with the same logic: one copy kept (lp3-nx's, with
its census counters).

| Item | Count |
|---|---|
| Base commits applied | 19 (ports 264-393) |
| Files with merge conflicts | 20 (79 blocks; draw.cpp 35 with git's histogram diff) |
| Hand files (per-XDK D3D layer) merged by hand | 7 (3 clean, 4 with conflicts) |

### How the conflicts were resolved

The incremental per-port merge leaves diff3 markers that later ports merge on top of, so the conflicted files were
merged again over the whole span (lp3-nx's file, the base at `55a432d3`, the base at `b724b9f6`) and every block was
resolved by hand: both sides kept, the base's change in, lp3-nx's own code paths and cvars (`lp3_*`) unchanged.

### Hand-ported (XDK 21250 files)

`hooks/device.cpp`, `hooks/draw.cpp`, `hooks/state.cpp`, `hooks/resource.cpp`, `hooks/shader.cpp`, `d3d_native.h`,
`d3d_native_state.cpp`: the base's changes were merged textually against lp3-nx's form; where the base now names a
field from `d3d.h` (`d3d::kDeviceOffsetViewport`, `kDeviceOffsetVertexShader`, `kDeviceOffsetBehaviorFlags`, ...) lp3-nx
uses the name too (its `d3d.h` holds the XDK 21250 values); the three new names the base added to `device.cpp`
(`kDeviceOffsetGammaRamp` 0x3C30, `kDeviceOffsetScalerParameters` 0x3730, `kDeviceOffsetGammaUpdateFlags` 0x42DC) carry
lp3-nx's values. The hook address tables are lp3-nx's own. `d3d.h` and `banjo_shared_hooks.h` did not change in the base.

### Not ported / left as lp3-nx's

- Base port 371's per-XDK signature tables (`tools/xdk_*_renut_sigs.json`, `tools/xdk_sigmatch*`): tools only, nothing in
  the build; lp3-nx's hook addresses stay as found for XDK 21250.
- Base port 388's `tags_narrow_map.h` (`ssasr_tags_narrow`, off by default; the map is per game and XDK): in, off, no map.
- `deadpool_begin_indexed_record` and the base's `BeginIndexedVertices` hook (an unbound placeholder): lp3-nx has its own
  hooked BeginIndexedVertices/EndIndexedVertices (t41).
- `dmc_renut_view_sync_write_seq` (default off) is not wired into lp3-nx's own `SyncColorViewHalo3Locked` loop (lp3-nx
  keeps its `lp3_renut_view_written_since` rule); the deadpool EDRAM inheritance calls (`EdramInheritViewSyncOn`) are.
- Katamari-only parts: `src/cpu/katamari_wmv_ffmpeg.cpp` and its CMake line; the Katamari DLC pack list and title gate;
  the Katamari MSAA default.
- asura-nx's stacked-resolve alias (`asura_renut_stacked_resolve_alias`, off) sits beside lp3-nx's own
  `lp3_renut_stacked_resolve_alias`: lp3-nx's goes first, asura's only where it found no source.

### Changes of lp3-nx's own to keep the base's forms working

- `sdk/src/ui/switch_code_blocks.cpp`: `REX_SWITCH_TOML_NAME` defaults to `lp3.toml` (the base's is `katamari.toml`).
- `shader_common.h`: `RENUT_VERTEX_INPUTS_POSITION5_7` is 1 here (the base's default is 0): lp3-nx's Position 5-7 rows
  (vs_0ff548d34e454b3d) come from the base's macro now.
- `queued.cpp`: ssasr-nx's `QueueWholeOrDelta` fast path takes the device and runs lp3-nx's occlusion notes too
  (`NoteOcclusionForCapture`).

### Build

Build folder `F:\ClaudeAUX\lp3\app-out\switch-sync` (`tools/lp3_build_sync.ps1`, through the queue): 1305 steps, no compile
error, 80 min with 3 jobs, NRO `lp3-nx_teste54_sync.nro` (232,339,653 bytes, SHA256
`2B15A285569325CC820C5E7361DE79373CB9CEFA9C54A6C07183E83351D9AC21`). One new warning in the base's code
(`queued.cpp` ShortChunkCopy, `-Wstringop-overflow`, a false positive of the 16-byte memcpy). The worktree needs the
ignored folders of the main tree: `app/generated` (copied), the junctions `app/assets` and `game` to `trabalho/game_root`,
`out/deko3d_tools`, `out/glslang`, `app/out/renut_switch` (the shader cache, copied: it was made before the sync, so a
console run that wants the base's shader changes needs the PC build and `tools/renut_switch_shader_cache.py` again) and
`app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/{bin,lib}`. `app/generated` is the old codegen's output: the base's
`post_codegen.py` and `localize_native.py` changes (module store cards, ssasr passes) apply only when the codegen is run again.

### Open doubts (not run on the console)

- draw.cpp: `SyncColorViewLocked` is now `SyncColorViewHalo3Locked` (the base dispatches to the 32bpp form with
  `asura_renut_view_sync_32bpp`, off) and carries lp3-nx's own rules; the base's `dmc_renut_view_sync_write_seq` (off) is
  not wired into it.
- draw.cpp: the clear through EDRAM aliases loop has lp3-nx's spared-7e3 alias and asura's 32bpp alias clear
  (`AsuraClearAliases32bppOn`, off) together; with the asura key on, lp3-nx's `alias_units` clear is not used.
- draw.cpp: per-shader profile labels now also when `diag_capture`; lp3-nx's variant-state argument kept.
- queued.cpp: a tile-twin pair (`banjo_renut_tile_twin_merge`, N&B's sea only) does not count for lp3-nx's occlusion notes.
- ssasr-nx's thread batch (`ssasr_renut_host50`, default on) changes the queue and render thread of every draw: the
  first thing to compare on the console against the t52 numbers.

### New defaults that change lp3-nx's behaviour (base defaults kept)

134 cvars are new, 49 of them boolean and on by default. They are the base's; none was changed for lp3-nx:

`asura_input_menu_combo_whole_hidden`, `asura_renut_spec_written_targets`, `banjo_deko3d_cache_index`, `banjo_display_sync_no_late_snap`, `banjo_renut_tile_screen_viewports`, `banjo_renut_tile_twin_merge`, `banjo_renut_ui_scale_handover`, `blur_content_atomic_rewrite`, `blur_content_backup_per_profile`, `blur_content_backup_saves_only`, `blur_xma_cache_governor`, `deadpool_capture_binding_reset`, `deadpool_clip_plane_skip`, `deadpool_content_robust_io`, `deadpool_delta_copies`, `deadpool_dlc_enabled`, `deadpool_fps_overlay_skip_empty`, `deadpool_host_path_device_no_throw`, `deadpool_listfiles_stat_type`, `deadpool_ntopenfile_share_access`, `deadpool_overlapped_result_last`, `deadpool_publish_all_direct`, `deadpool_push_constants_gpu_valid`, `deadpool_rs_id_4way`, `deadpool_rs_key_words`, `deadpool_up_min_vertex`, `deadpool_xfile_read_position`, `dmc_deko3d_blend_words_needed`, `dmc_deko3d_srgb_register_kept`, `dmc_end_vertices_flush`, `dmc_gpu_depth_resolve_float_only_fb`, `dmc_record_index_pending_count`, `dmc_static_modules`, `dmc_update_patch_module_path`, `ilomilo_renut_gs_no_clip`, `input_switch_player_numbers`, `pokersmash_profile_binary_limit`, `pokersmash_profile_save_no_throw`, `pokersmash_profile_settings_lock`, `s4ep2_bad_call_registers`, `sasrt_memory_cpu_governor`, `ssasr_code_blocks_data`, `ssasr_depth_slice_direct`, `ssasr_gpu_round_urgent`, `ssasr_renut_host50`, `ssasr_resolve_cleared_as_clear`, `ssasr_thread_start_names`, `ssasr_thread_tables_reparse`, `xam_own_gamer_picture`

Most are game-specific fixes or exact rewrites (deadpool_*, dmc_*, pokersmash_*, blur_*, asura_*); the ones that reach
every game's hot path are `ssasr_renut_host50`, `ssasr_gpu_round_urgent`, `deadpool_delta_copies`,
`banjo_deko3d_cache_index` (a `NAME.idx` file beside the shader cache), `ssasr_code_blocks_data` (2 MB blocks for the
data and bss), `deadpool_up_min_vertex`, `dmc_end_vertices_flush` and `ssasr_thread_start_names`.

Later base ports come in with `tools/ult_port_sync.py --range b724b9f6..<base commit>` (docs/building.md, section 7).
