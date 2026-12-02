# LP3: PC bench, emulator or richer console tests? (assessment, after test 15)

Read-only study. Nothing built, run or downloaded. R = trabalho\lp3-nx. M = measured or read in the tree, G = estimate.

## 0. Facts that change the question

1. **A reference picture already exists on the PC.** `app/out/pc/renut.exe` (RENUT=OFF, the SDK's emulated Xenos GPU,
   `rexgpu-xenos.dll`, built 24/11 02:52) reached the title screen on 23/11. `out/pc_runs/boot5/captura_004_0060s.png`
   shows the **full title screen: background art, the LOST PLANET 3 logo and the START button icon**. On the Switch
   (reNut/deko3d) the same screen has only "START" and the copyright line (menu-bg-icons-t14b.md:75;
   `diagnostico/logs-teste14b-2026-11-25/quadros_png/folha.png`). (M) So the missing images do not come from the game's
   CPU code or the data. They appear only when reNut's D3D hooks replace the XDK's D3D. The likely place is one of the
   96 remapped hooks, for example the resource getters in `d3d/hooks/resource.cpp:1717-1748` (menu-bg-icons-t14b.md:96),
   or one of the 38 left unmapped (`tools/renut_hook_map_lp3.txt`: 134 lines, 38 with `-`). (G, but well supported)
2. **The renut hooks are already remapped for both platforms.** `cmake/banjo_renut_gpu.cmake:153-160`:
   `KATAMARI_RENUT_HOOKS` defaults to ON and is not Switch-only. The tree also has `app/out/pc-renut/CMakeCache.txt`:
   BANJO_RENUT_RENDERER=ON, KATAMARI_RENUT_HOOKS=ON, D3D12+Vulkan. The comment in `tools/build_pc.bat:5-6` ("off in
   lp3-nx until remapped") is stale. Only its default `RENUT=OFF` (line 11) remains. (M)
3. **The PC renut exe was never linked.** `out/build_pc_renut3.log:71-144`: ninja re-ran codegen + post_codegen
   inside the build, and `dead_ctx_defs.py` failed ("renut_recomp.0.cpp still has the macros of this step after
   restore()"). After that, only XenosRecomp was built in pc-renut (`build_pc_renut4.log`), for `switch_shaders.ps1`.
   The Switch cross build has no generator target (`app/CMakeLists.txt:174-183`), so it never meets this. Today
   `app/generated/codegen.build.stamp` (24/11 04:25) is newer than every depfile input (`codegen.d`: xex, manifest
   02:52, renut_funcs, renut_hooks, overrides, renut_config). Both PC dirs have a log entry for the stamp. The edge
   *may* be clean now, but this is unverified. (M/G)
4. `input_script` (scripted pad, `sdk/src/input/input_system.cpp:46-58`, applied at :285 with no platform guard) and
   `lp3_diag_after_s` (`app/src/lp3_diag.h:52-56`, the worker at :292-303) both work **on the console** as well. (M)

## A. Native Windows build, reNut on a PC backend

**Backends:** D3D12 (default, `renut_gpu_backend = "d3d12"`, `backend/backend.cpp:32,61-63`) and Vulkan
(`plume_vulkan.cpp`). Selection on Windows: `backend.cpp:62-63`. The Switch defaults (`app/katamari_switch_defaults.toml:134-135`,
`banjo_renderer = "renut"`, `renut_gpu_backend = "deko3d"`) are not used on the PC. The default there is
`banjo_renderer = "native"` (`banjo_renut_select.cpp:9`), so a PC run needs `--banjo_renderer=renut
--renut_gpu_backend=vulkan` (or d3d12), plus the same LP3 keys as the SD's lp3.toml for parity.

**What blocks it today (no code blocker found):**
- The codegen edge in pc-renut (fact 3). A dry run settles it. If it is dirty, the build costs one full codegen +
  post_codegen (~50 min) and risks the dead_ctx_defs failure again.
- The PC shader cache is rebuilt from `out/renut_shader_dump` (514 shaders) by XenosRecomp at build time (HLSL→DXIL/SPIR-V).
  The deko3d GLSL path (`deko3d_glsl_opt.py`, DKSH cache) is not used.
- Config parity: the PC reads no `katamari_switch_defaults.toml` built-ins. Pass the same keys.
- Unknown: reNut-on-PC has never run LP3. PC-only breakage (D3D12 descriptor limits, DXIL compile failures) is
  possible. The CPU-side hooks are the same code and the same addresses.

**Which open bugs reproduce on the PC (from the guards around each fix):**

| Bug / fix | Code | deko3d-only? | Reproduces on PC? |
|---|---|---|---|
| GFx images (menu bg, button icons) | CPU side, `d3d/hooks/resource.cpp` (no IsDeko3D/PLUME_DEKO3D in the file) | no | **Yes (G, high)**, and the xenos exe gives the correct picture to compare |
| White cave / EDRAM view aliasing (`lp3_renut_clear_spares_7e3_alias`, `_view_prefer_7e3`, `_view_spared_7e3`) | draw.cpp:15728-15766, 16504-16546: no guard in the 80 lines before | no | Yes, logic shared. But the colour **hand-over** that replaces resolve copies is deko3d-only (draw.cpp:16028 `IsDeko3D() && kind_on ...`), so resolve timing differs. The cave's trigger (missing shaders → restore BC4654D7 dropped, cave-white-t14b.md) reproduces wherever the shader is missing |
| Stacked LUT from resolve (`lp3_renut_stacked_resolve_alias`) | textures.cpp:1014-1068, 2186, 2282: no guard | no | Yes. `volume_as_array` (textures.cpp:849) is deko3d-only, but the LUT is a 2D stacked fetch (textures.cpp:846) |
| Internal-resolution LUT scaling (`lp3_renut_scale_skips_strips`) | graphics_options.cpp:224 `skip_strips && IsDeko3D()`; resolution latch differs under `#if defined(PLUME_DEKO3D)` (surfaces.cpp:399-779: codes 4/6, dynamic steps, 540p) | **yes** | Partly. The PC scale codes differ and the fix is off there. A D3D12 debug layer would flag the out-of-bounds copy. Not a good bench for this class |
| Shader translation / GLSL optimiser bugs (slots 8-15, 978-985) | tools/deko3d_glsl_opt.py, uam | yes | No. The PC is the control: same picture on PC = GLSL/uam bug |
| deko3d-only behaviour (barriers textures.cpp:1996-2027, surfaces.cpp:1874-1967; MS bind draw.cpp:15837-15846; `blur_renut_edram_inherit` strip "PC (D3D12) shows none", banjo_renut_tuning.cpp:798-801) | | yes | No |
| fps / GPU ms, uam/DKSH hitches, memory limits, CPU cost on A57 | | | No |

**What it adds:** RenderDoc per draw (`tools/rdc_run.ps1` + 25 `rdc_*.py`; capture via `banjo_renderdoc_game_s` /
`banjo_renderdoc_capture_s`, porting-a-360-game-prompt.md:265-271; RenderDoc 1.46 is in
`usogeral\ferramentas\RenderDoc_1.46_64` and must be set as `RENDERDOC_DIR`, because the script default is a D: path
that no longer exists). It also adds a debugger, iterations of seconds to minutes (an incremental renderer change
relinks the exe; full PC builds took 4-15 min, `out/build_pc1.time`, `build_pc2.time`), unattended runs with
`input_script` + `nfsmw_captura_cada_s` (`run_pc.ps1`), harvesting of missing shaders without the user, and the
xenos exe as a pixel reference.

**Effort (G):** 1 session to build and boot to the title (if the codegen edge is clean; +1 h if not; +1 session if
dead_ctx_defs fails again). 1-2 sessions to reach gameplay parity (a save, an input route, PC-only fixes). Real
uncertainty: PC-only renderer breakage, unbounded but usually small in this base (Katamari ran PC Vulkan and Ryujinx
side by side, katamari-notes.md:246-262, 396).

**Risks:** a 50-min codegen in the build (fila, `-Limite`). Two PC build trees (pc, pc-renut), ~15 min each. It
could drift into fixing PC-only bugs that do not matter for the Switch. Rule: fix only what also shows on the console.

## B. The Switch NRO in an emulator

**Available:** `usogeral\ferramentas\Ryujinx-1.3.3\publish` (stock), `usogeral\Emuladores\Eden-emu\0.2.1`,
`ferramentas\eden`, `Emuladores\Citron-neo\ci-2026-10-25`. The scripts (`run_ryujinx.ps1:9-12`,
`run_ryujinx_rdc.ps1:12-14`, `run_emulator_test.bat`, `gate_ryujinx.ps1`) all point at `D:\New folder\Ryubing-src\...`
(the base author's **patched** Ryubing) and Katamari's SD folder. None of these exist on this machine. (M)
**Track record:** the base's deko3d NRO ran in that patched Ryubing (katamari-notes.md:246-262: Katamari, "every capture
drawn as on the PC"). The patch matters: it ignores Z in volumes (ultimate-fixes.md:115) and could not follow a bindless
MS fetch (katamari-notes.md:387). **LP3 has never been run in an emulator, and no stock Ryujinx/Eden/Citron run of a
reNut deko3d NRO is recorded in the tree.** (M)
**Setup cost (G):** 1 session. Data folder, keys/firmware if the emulator demands them (unknown for NRO-only),
an SD folder with a junction to `trabalho\game_root` (do not copy 7.1 GB), toml, and repointed scripts. Success
chance is moderate.
**Good for:** smoke and regression (boots, menus, colours roughly right), and **RenderDoc of the deko3d path**
(`run_ryujinx_rdc.ps1`), which is the only way to inspect deko3d-only bugs per draw. The emulator's own shader translation
is in that picture (porting guide :273-275).
**Useless for:** performance (building.md:199 "not measurements"), uam timing, memory limits.
**Risks:** emulator bugs that look like port bugs. The user's rule is that the emulator is optional (memory
"emulador-opcional"). It needs 8-12 GB of free commit, which competes with the fila.

## C. Richer physical tests

| Idea | Exists? | Effort (G) | Speeds up |
|---|---|---|---|
| Scripted route: `input_script` from a save near the target (cave, menu, prompt) so captures and drawlog land at known seconds | yes, toml only | 0 code. Route timing needs one learning run | cave, icons, perf repeatability |
| Save near the cave kept on the PC, restored before each test (FTP `lp3_switch.py get/put`) | tools yes, save path on SD to be found (app name "renut", lp3-notes.md:263) | 1 h | cave, perf |
| Several timed captures: `lp3_diag_after_s` → a list ("60,120,180") | one-shot only (lp3_diag.h:292-303) | <1 h, header-only (no CMake change) | all picture bugs |
| Drawlog armed by a chord (L3+R3 also logs the next N frames) instead of fixed seconds | no (draw.cpp:105-116 time windows only) | 1-2 h | cave, icons |
| GFx log hook at the format string 0x8229A540 (menu-bg-icons-t14b.md:124-129) | no | 0.5-1 session. If it goes through renut_hooks.toml (codegen input) it costs a 50-min codegen. A function hook via renut_gpu_funcs.toml + post_codegen avoids it | icons, menu bg |
| In-run A/B for perf: `banjo_renut_ab_targets` (banjo_renut_tuning.cpp:700-723) | yes, unused in LP3 tomls | toml only | fps (halves the rounds) |
| sys-botbase + `tools/switch_remote.py` (shot/click; porting guide :218-259) | the script yes, sysmodule not installed (no out/switch_host.txt) | user installs once | fewer user minutes per round. Needs the user's OK |

Feasible now, no new infrastructure. It cannot give per-draw inspection or a debugger.

## Recommendation

- **Now: C-lite (toml only) in the next round + A, starting from its cheapest step.** The xenos title capture already
  shows that a PC reference pays off. A gives RenderDoc and fast iteration for the GFx images and the EDRAM/cave logic,
  which are backend-independent and are 2 of the 4 open problems.
- **Later (only for a bug that is deko3d-only and survives a PC comparison): B**, with a stock Ryujinx/Eden, as a
  RenderDoc source for the deko3d path.
- **Never:** perf in an emulator or on the PC. Keep fps / GPU ms / hitches on the console (A/B targets, same NRO).

### First steps for A (in order; every build or run through the fila)
1. Dry check, seconds, no build:
   `ninja -C app\out\pc-renut -n -d explain renut 2>&1 | findstr /i "codegen.build.stamp"`.
   If the codegen edge shows as dirty, decide between a 50-min codegen in the fila and clearing that one edge's dirty
   state (needs a careful plan). Do not touch the stamp casually (ESTADO_LP3.txt:127).
2. Build pc-renut (configured already): `set BUILD_DIR=...\app\out\pc-renut& set RENUT=ON& tools\build_pc.bat -j %FILA_JOBS%`
   through `fila.ps1 -Comando "& '<script>.ps1'"` (build_pc.bat:24 has `-j 14`. Pass the fila's jobs in a wrapper and
   do not edit it). Fix the stale comment at build_pc.bat:5-6 later.
3. Rebuild `app\out\pc` (RENUT=OFF, xenos) too. It must contain eb5eb8d4 (the Wwise notify fix) to pass START.
4. Runs: `tools\run_pc.ps1 -Seconds 150 -Name renut1 -Every 15 -Extra "--banjo_renderer=renut --renut_gpu_backend=vulkan
   --input_script=<START + menu route> --lp3_diag_after_s=90 ..."` and the same with `-Name xenos1 -Extra "--gpu_plugin=xenos ..."`.
   Note that `run_pc.ps1:12` always uses `app\out\pc`: a `-Build` parameter (or a copy) is needed for pc-renut.
5. Compare the title screen. If reNut-PC lacks the logo too, RenderDoc it (`$env:RENDERDOC_DIR=usogeral\ferramentas\RenderDoc_1.46_64`,
   `--banjo_renderdoc_capture_s=N`, `tools\rdc_run.ps1 -Script rdc_draws.py ...`) and bisect the 38 unmapped / resource hooks
   against the xenos reference.
6. With a save + input route: the cave on PC (drawlog + RenderDoc), and shader harvest of the cave/gameplay shaders.

## Other ways that could help (ranked by expected value)
1. **UE3 material shaders from the .xxx packages** (mk9-nx `ue3_shader_scan.cpp`, Deadpool `lzx_tool.c`, already in
   `tools/lzx_tool.c`; levers-from-other-ports.md:66-68, 98-103). The cave white's trigger is missing shaders
   (cave-white-t14b.md: drops 4 → 3655 per 10 s, restore BC4654D7 dropped). This removes the whole "DRAWS NOT DRAWN" class at once.
2. **Real occlusion queries** (dishonored-nx `occlusion.cpp`). Today every query answers "1000 passed"
   (`blur_renut_occlusion_queries` true, banjo_renut_tuning.cpp:741) → UE3 culls nothing (3-6 k draws/frame, GPU 40-137 ms).
   This is the biggest perf lever not yet touched.
3. **EDRAM inherit fallback** (Deadpool f33b6316 `InheritEdramSurfaceLocked` when "NOT carried"). LP3 has only the
   per-draw `blur_renut_edram_inherit` (false, banjo_renut_tuning.cpp:802; deko3d top-strip garbage noted at :798-801).
   This targets the cave/aliasing class. Try the key as a toml A/B first, then port the fallback.
4. **Deadpool's UE3 safety keys**, all still default ON in LP3 with no toml setting:
   `banjo_deko3d_native_16bit` (format.cpp:16), `banjo_renut_dynamic_texture_rows` (textures.cpp:152),
   `banjo_renut_keep_unused_targets` (surfaces.cpp:51), `blur_renut_texture_pool` (textures.cpp:182),
   `banjo_renut_stream_redeem` (draw.cpp:150). Toml-only A/B. Stale target reuse is plausible for GFx render-to-texture too.
5. `banjo_renut_ab_targets` for every perf toggle. One console run measures several (needs no build).
6. 7e3 clamp after bias (gears2 0035; levers-from-other-ports.md:48-52) if NaN/black smears appear in bloom/exposure.
7. `sasrt_gpu_skip_inert_draws = false` (sasrt_gpu_round.cpp:11) as a one-run menu A/B (menu-bg-icons-t14b.md:119-121).
8. Perf runs with `log_level = "off"` and no drawlog/profile counters (Deadpool; levers :107-108). The current SD toml
   logs `info` with GPU counters, which skews fps.
