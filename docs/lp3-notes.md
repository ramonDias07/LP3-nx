# Lost Planet 3 (lp3-nx) notes

Port of Lost Planet 3 (Xbox 360, Unreal Engine 3) to the Nintendo Switch on renut_nx_ultimate_base. The Switch is the goal;
the PC build is only a bench. Dates are 2026-11-23. Nothing here has been built or run yet: this file covers the removal of
the Beautiful Katamari layer, the first code generation and the calling-convention censuses.

## Game

| | |
|---|---|
| Title ID | 43430830 (media ID 09C0B498, version 0.0.0.5, filetime 2013-07-03) |
| XDK | 2.0.21250 |
| default.xex SHA-256 | 312d31c1f8346fde362f2c61182daa33019f408d57d95ab7bfafc6372cc0c571 |
| Image | 0x82000000 + 0x1850000 (25,493,504 bytes), dumped to out/renut_image.bin by tools/codegen.ps1 |
| Game files | app/assets (junction to the game root: default.xex and LostPlanetGame\); never committed |

Names: RENUT_GAME_NAME "Lost Planet 3"; the Switch fallback path /switch/lp3-nx/lp3-nx.nro; the player's toml lp3.toml
(src/renut_app.h; also read by sdk/src/ui/switch_code_blocks.cpp). The project keeps the base's internal name "renut".

## Katamari layer removed

Commit "remove Beautiful Katamari's game layer".

Removed (git rm): src/cpu/katamari_stage_diag.cpp (game-state diagnostic at 0x82B0B568, and its call and declaration in
src/renut_app.h), tools/make_katamari_tomls.py (its `apply` rule is folded into tools/make_test_toml.py),
dist/switch/katamari-nx (renut*.toml and configs/), pgo/ (219 .gcda files of Katamari's profile; there is no pgo-inplace/),
tools/switch/icon/katamari_icon.jpg (the cover art; the CMake icon is guarded by EXISTS, so the NRO has the default icon
until a Lost Planet 3 one is made).

Emptied, to a one-line comment or a bare skeleton (the Deadpool port's pattern):
app/config/{hot_edges,hot_functions,locals_optout}.txt, renut_hooks.toml, renut_funcs.toml, indirect_promotions.txt,
app/overrides.toml, src/cpu/hot/{hand,localized,localized_bulk}.txt (the hot-copy lists: no list means no copy; a list
comes from a console profile of this game). app/config/lr_write_same_choice.json, r1_local_choice.json and renut_crt.toml
were already empty or generic.

app/renut_config.toml: the non_argument_as_local_keep list (about 800 Katamari functions), setjmp 0x827EB5D0 / longjmp
0x827EB3B0 and the comments naming Katamari addresses were taken out; the general options (cr/ctr/xer as local, fp
options, dform_disp_split, non_volatile_as_local with v64-v127 kept, elide_lr_stores) stay. This game's own values were
found afterwards (next section).

Changed for the new game: app/CMakeLists.txt (RENUT_GAME_NAME, fallback exe, katamari_stage_diag.cpp out of the sources,
comment on the empty hot lists), app/cmake/banjo_renut_gpu.cmake (KATAMARI_RENUT_HOOKS default OFF, see below),
app/katamari_switch.toml (player's options; the DLC unlock key removed) and app/katamari_switch_defaults.toml (23 lines of
Katamari's per-function keys, katamari_hand_* and banjo_forwarder_program_id removed), src/renut_engine/dlc_install.cpp
(Katamari's list of nine pack names the player could hide, and the katamari_dlc_unlock_packs key, removed),
dist/switch/README.txt (a stub), tools/build_pc.bat, tools/run_pc_verify.ps1 (katamari_hand_* flags out).

Kept, and why (decisions):

- src/katamari_keys.cpp: no function address in it (cvar definitions and the frame limiter that CMake and the base's code
  still reference), as in Deadpool. Left as is; only the "Katamari/" cvar group names and the file name are cosmetic.
- src/cpu/hot/banjo_hand_natives.h and the `katamari_hand_*` cvars / `kNatives` table in src/cpu/banjo_hot_guest.cpp:
  Katamari's hand-written natives are dead code here (hand.txt is empty, so none is instantiated). The addresses are only
  in src/cpu/hot (where the tools allow guest addresses); the `sub_8xxxxxxx` mentions in the cvar descriptions of
  banjo_hot_guest.cpp were replaced by `sub_xxxxxxxx`. Removing the code itself changes an enum and several tables that
  other files read; it needs a build to prove, so it is left for the next step.
- Renut's D3D hooks (app/src/renut_engine/gpu/**, tools/renut_hook_remap_katamari.py's output): written at Beautiful
  Katamari's addresses and XDK 2.0.5632 offsets (d3d.h kDeviceOffset* ...). Not removed (renderer). KATAMARI_RENUT_HOOKS is
  now OFF by default: the handlers compile and register nothing, because those addresses are unrelated functions here.
  They must be remapped for XDK 2.0.21250 before the renderer works (step 3 of the porting prompt).
- Other games' addresses in unbuilt files (app/src/me, app/src/native, renut_engine/hooks.cpp ...): banjo-nx's / nfsmw-nx's, not
  Katamari's; kept. They are "stale mentions" for the hot-copy tool (docs/optimising-functions.md): Hooks reads every source
  under app/src, so an address named there blocks a copy of the function with that address in this image. To count before the
  first copy batch.
- docs/katamari-notes.md and the other docs, README.md, THIRD_PARTY_NOTICES.md: the base's documentation, kept as the example.
- File names katamari_switch*.toml and katamari_builtin_config.h.in, the KATAMARI_BUILTIN_CONFIG option and the kKatamari*
  symbols: cosmetic renames left for later.
- All values in katamari_switch_defaults.toml other than the removed lines are the base's (Katamari-tuned); unmeasured here.

## Code generation

Tool: tools/codegen.ps1 (REXGLUE_DUMP_IMAGE=out/renut_image.bin), then tools/post_codegen.py in full. Each codegen takes about
3 to 4 minutes; post_codegen about 35 to 45 minutes.

Runs and corrections, with evidence:

1. First codegen: Validation failed, 5 UnresolvedCall ("target not in any function"). Each target is the start of a function
   reached only by a tail `b`, right after a function-ending bctr / b (tools/ppc_dis.py). Registered in
   app/config/renut_funcs.toml: 0x82FD6688 (from 0x82FC5704), 0x833EBD28 (from 0x833F056C), 0x833D5EC0 (from 0x833D602C),
   0x8263DBB0 (from 0x82648874), 0x833914F0 (from 0x833A8E38).
2. Second codegen: passed, with "Unresolved b target 0x8330FE30 from 0x83300CE8" (the generator turned it into a REX_FATAL).
   0x83300CE8 is a thunk (`b 0x8330FE30`) after zero padding; 0x8330FE30 follows a `bl` and is a whole function that stores
   r1, r14-r31, f14-f31 into a context at `lwz r5,356(*(r13+256))`: a thread-context capture (RtlCaptureContext shape), not
   setjmp. Registered in config/renut_funcs.toml.
3. setjmp / longjmp by shape (a scan of the image for runs of `stfd f14..f31` / `lfd f14..f31` on one base register, then
   tools/ppc_dis.py): setjmp 0x832EFE70 (`lis r4,0x837B; lwz r0,13484(r4); cmpwi; mtctr; bnectr`, a hook word, then
   `mflr; mfcr; stfd f14,0(r3) ... std r31,296(r3)`), longjmp 0x832EFB50 (`mr r7,r3 ... lfd f14,0(r7)`). Same shape as
   Katamari's. In app/renut_config.toml as setjmp_address / longjmp_address. tools/crt_signatures.py and xdk_sigmatch.py were
   not used: their databases are for XDK 2.0.11164, not 21250.
4. non_argument_as_local: generated once WITHOUT it, tools/non_argument_audit.py app/generated --noreturn=832EFB50
   (out/nonarg1.log: 306 ENTRY and 16 RET lines), tools/diet_keep_list.py: 88 ENTRY and 39 RET functions into
   non_argument_as_local_keep; then generated WITH it. tools/read_before_write.py (the audit of non_volatile_as_local and
   the share_registers list) was NOT run: to do before the first build (the Katamari port needed 44 split pieces).
   elide_lr_stores is on as in the base; its premise (the link register read only by prologue saves, setjmp / longjmp and the
   C runtime's exception helpers) is not audited for this game's UE3 exception code. To do.
5. built_ptr_scan, see the next section: five callbacks registered in app/overrides.toml, then a third codegen and a second
   full post_codegen.

Final state (after the third codegen and its post_codegen):

- 86,097 registered functions, 69,217 `.pdata` functions, 85,806 `DEFINE_REX_FUNC` in the generated sources (620 generated
  files). No `[[switch_tables]]` or `indirect_calls` entries were needed: the generator raised no switch-table error. A scan
  like tools/switch_check.py was not run (to do).
- Gaps: none reported by the generator beyond the 11 starts registered by hand (5 + 1 + 5).
- post_codegen summary: 85,806 functions; indirect_calls 43,587 bctrl sites tagged (0 promoted: the list is empty);
  loop_barriers 40,380 loop headers, 27,699 with a barrier; reg_liveness 259,369 direct call sites (257,212 with registers
  not handed over) and 45,027 indirect call sites (42,065 with scratch vector registers not handed over), exit bound on;
  inline_leaves 7,592 tiny leaves, 16,561 calls to 7,684 inline copies; lr_preserve 81,465 of 85,806 preserve ctx.lr;
  store_cards 290,001 D-form, 17,633 X-form, 9,082 vector, 83 dcbz, 684 CAS, 831 stvlx, 327 stvrx, 29 MMIO-capable;
  guest_cas 549 sites; guest_fences 20 sync, 290 lwsync, 21 eieio; fp_env_files 14 files; localize_native 0 copies (the
  lists are empty); hot_layout 0.

## built_ptr_scan

First run (86,092 functions registered): 5 candidates. Each decodes as a complete function ending in bctr (vcall or tail
thunks), is built with lis + addi and stored into an object or a stack table next to siblings that are registered, so each
is a callback that would stop the game with "unregistered function". All five registered in app/overrides.toml with the
evidence:

| Function | Built at | What |
|---|---|---|
| 0x82C04430 | 0x82C04D1C | stored `stw r7,476(r3)` beside 0x82C04408 (472) and 0x82C04468; `lwz r3,12(r3)` ... `bctr` |
| 0x83164A38 | 0x83164A70, 0x83164B0C | stored at 36(r3) / 40(r31) beside 0x83164A10; vcall thunk (global 0x83787734, slot 12) |
| 0x83385180 | 0x83387A34 | stack function table (80(r1)) with 0x83385160, 0x833851D8, 0x83385200; vcall thunk |
| 0x833851B0 | 0x83387A30 | same table (84(r1)); vcall thunk |
| 0x8344E508 | 0x8344FDDC | object field; `lwz r11,0(r3); lwz r10,40(r11); mtctr; bctr` |

After a new codegen + full post_codegen: 0 candidates (86,097 registered).

## Calling-convention census

Run on the final generated tree.

tools/cc_entry_census.py: reading a vector register on entry: 352 functions; volatile vector register read right after a
call site: 66 sites; pointer-reached functions 43,166. Last line: "pointer-reached functions reading v0 or v32-v63 on entry
(must be none): none". PASS.

tools/cc_exit_census.py: 45,027 indirect call sites; 26 with a register of EXIT_DEAD read after the call (r0 15 reads, v51 12,
v58 9, v50 7, v52 7, v43/v44 6, v57/v59 5, v36/v37 4, v56 3, r12, f0, f5-f13, v5, v42, v45-v49, v53-v55 2 each).
tools/cc_exit_reads.py (125 reads in 45 forms):

- `twi 31,r0,22` (13 reads of r0, all in sub_8366A7C0): an unconditional trap; the value of r0 is irrelevant to it.
- `vpkuhus128 / vpkuwus128 vD,vA,vB` (about 50 reads of v36, v37, v43, v44, v50-v52, v56-v59, in sub_82909528, sub_82411D78,
  sub_826C30A0, sub_82903CE8): in the generated code the pack builds all 16 bytes in vTemp and stores them to vD
  (checked for sub_82909528 v50: it is a pure write of vD). The census counts vD of this form as a read: judged a false
  positive of the form, not verified for every site.
- `nand rN,rN,rN` (2 call sites in sub_82827B28, insn 237 and 268, reported against 29 registers: r0, r12, f0, f5-f13,
  v5, v42-v58): NOT understood; the first look at the generated text around the call did not show a read of those
  registers. UNRESOLVED: look at it before trusting the exit bound (SASRT_REG_LIVENESS_EXIT_ABI) for this game. No flags
  were changed.

## PC bench (RENUT=OFF, emulated GPU)

Commands (all from tools\, with the portable toolchain of usogeral; no C:, TEMP in usogeral\work\tmp):
`tools\build_pc.bat` (RENUT=OFF), `powershell -File tools\run_pc.ps1 -Seconds N -Name boot1 [-Visible] [-Extra "--gpu_plugin=xenos"]`.

Build fixes:

- tools/run_pc.ps1: the default game folder was Katamari's `D:/beautifulkatamari/game`; now `<repo>\game` (the junction).
- The shader step of the PC build needs `out\glslang\StandAlone\glslangValidator.exe`; tools\build_glslang.bat builds it from
  the SDK. Reused instead the one in usogeral\compilacao\glslang-build (copied with libc++.dll and libunwind.dll from the
  clang64 bin; `out\` is not tracked). No clang_rt.builtins problem appeared.
- With RENUT=OFF the link failed on eight symbols of Renut's GPU target (banjo::display_sync::*, renut::frame_stats::
  OnGameThreadWait) called by katamari_keys.cpp (frame limiter) and the profiler. app/src/renut_engine/renut_off_stubs.cpp
  has no-op stubs, added to the target only when BANJO_RENUT_RENDERER is OFF.
- A build regenerates the code by itself (codegen + the whole post_codegen, 45 to 60 minutes, inside `ninja`) when
  `app/generated/codegen.build.stamp` (one of the outputs of that custom command) is older than an input in
  `codegen.d` (xex, config tomls, overrides.toml, renut_manifest.toml), when the generator `sdk\out\win-amd64exglue.exe`
  relinks, and, seen four times, after a `touch` of the stamp (the first builds ran with a touched stamp: each
  regenerated; builds without any touch did not). The generator also rewrites `app/renut_manifest.toml` (line endings
  only): `git checkout` of it before a build made it newer than the stamp. Rules that worked: after a regeneration do not
  touch the stamp or restore the manifest before the next build; change the manifest only through `git update-index
  --assume-unchanged app/renut_manifest.toml` if the diff is a nuisance; a change of a CMakeLists.txt relinks the generator
  and regenerates once.

Boot rounds (logs in out\pc_runs\<name>\):

1. boot1 (no GPU plugin, minimised): "Call to invalid or unregistered function at guest address 0x835C50E0" after 2.5 s.
   A 38-instruction function, between sub_835C46C8 and sub_835C5178, pointed to from data (0x836935DC): the class 1 of
   docs/codegen-crash-fixes.md. The structural sweeps had not been run for this game. `tools/pointer_fixpoint.py` (201
   functions, one pass) and `tools/gap_sweep.py` (231, 4 passes) registered 432 functions in app/overrides.toml (commit
   392d7e3a), then a full codegen and post_codegen. built_ptr_scan: 0 candidates (86,515 functions).
   Afterwards boot1 ran the full 90 s with no crash: the game reads its TOC files and Coalesced_INT.bin, opens
   Movies\StartupCapcomSpark.bik, then idles (no GPU plugin: Vd* calls ignored, "no hay imagen del juego que capturar").
2. boot2 (`--gpu_plugin=xenos`): access violation at guest 0x70460008 in sub_824B24F0 right after
   "[enhancements] DIFFERENCE: r1 mirror: a callee returned with r1 0x7045ffb0". See next section.

## XDK fibers (0x8330FE30)

0x8330FE30 (reached by the thunk 0x83300CE8 from sub_824B24F0 and sub_824B2538, the two Fiber methods) is the XDK's
SwitchToFiber, not RtlCaptureContext: it saves r1 (+48), lr (+28), cr (+296), r14-r31 (+152), f14-f31 (+424), v64-v127
(+1616) into the current fiber's context (`*(*(r13+256)+356)`), loads those of the target (r3), stores r3 as the current
context and ends in `b KeSetCurrentStackPointers` (r3 = new r1, r5-r7 = fields +4/+8/+12 of the context). The SDK's
import only sets r1; in recompiled code the call chain lives on the host stack, so execution returned into the old
frame with the new fiber's r1. Fix: app/src/renut_engine/guest_fibers.cpp hooks sub_8330FE30 and gives every guest fiber
context a host fiber (Windows CreateFiber / SwitchToFiber), saving and restoring the thread's PPCContext around the
switch; a context never switched out starts a new host fiber that calls the function at its saved lr. The Switch has no
fibers in libnx: a context switch of its own (aarch64 assembly or ucontext-like) is still to write (pending).

Result (boot5, `--gpu_plugin=xenos`, 100 s, no crash, no [critical]): 12 fiber switches in the first 2.5 s between the
thread's own context (400203B0) and one new fiber (40020E10, start stub 0x8330FE20, r1 7045FFB0), then the game idles
on the title screen: the capture at 60 s (out\pc_runs\boot5\captura_004_0060s.png, 1280x720) shows the "LOST PLANET 3"
title with START and the Capcom 2013 line, audio playing (XMA 1875 kicks per 10 s). Not yet tried: input past the title,
the intro movies (StartupCapcomSpark.bik opens in boot1; the capture shows the title, so they were skipped or played in
the first 15 s), the menu. Fiber details found on the way:

- The hook must also do the capture half the original did in guest memory (`std r1,48(r5)`): the switch back reads r1
  there (first try: r1 = 0 after the switch, r1 mirror DIFFERENCE "callee returned with r1 0x0").
- The new fiber's lr is 0x8330FE20, a stub that reads r31 (the function) on entry. Recompiled code keeps r31 in a local
  that starts at zero (non_volatile_as_local), so the start stub's calls are made by the hook (0x83300CF8 with r3 = r31).
- Other functions read from `ctx` registers only when listed with share_registers; none else was needed so far.
- Pending: Switch implementation of the fibers (no host fibers in libnx).

## Switch boot-test build (2026-11-24)

- guest_fibers.cpp now goes through rex::thread::Fiber (sdk/include/rex/thread/fiber.h): Windows fibers on the PC bench, and on the
  Switch the SDK's aarch64 switch (sdk/src/core/fiber_switch.cpp: x19-x30, sp, d8-d15 saved in assembly, one 4 MiB host stack per guest
  fiber). Same behaviour as the bench: r1 stored at ctx+48 on the way out, r3 = r31 for the start stub 0x8330FE20. NOT yet run on a console.
- Renderer: none in this build (BANJO_RENUT_RENDERER=OFF; the D3D hooks are still the Katamari ones, off). The Switch configure needed
  `TARGET banjo_renut_gpu` guards in app/CMakeLists.txt. The game's GPU is whatever the SDK has without Renut: expect no correct picture.
- New cache option BANJO_SWITCH_RECOMP_OLEVEL (empty = unchanged): the 300 generated sources at -O3 take hours with 10-12 jobs; -O1 took
  about 1 hour. The test NRO is built with -DBANJO_SWITCH_RECOMP_OLEVEL=1 -DBANJO_RENUT_RENDERER=OFF
  (CMAKE_EXTRA="..." tools\build_switch.bat; app/out/switch/renut.nro, 86.7 MB). It is slower than the real build; not for measuring.
- Logs are off in the built-in defaults (log_level = "off"); for the test put `log_level = "info"` and `log_file_writer = true` in lp3.toml.

## Logs, diagnostics and menu chords (2026-11-24)

The user asked for the log and capture patterns of the Budokai 3 (B3deko 0.1.x) and X-Men Origins Wolverine (XMOW 0.1.20) ports
and the menu chords of the port menu model (modelo-menu-port/LEIA-ME.md, section 3). Reference material read: B3deko/logs,
B3deko/b3_deko_diag, XMOW trabalho/testes-console/teste27-0.1.20, xmow-nx/graphics.cpp (the L3 + R3 code).

### What each port writes on the SD card

| | Budokai 3 (B3deko) | X-Men Origins Wolverine (XMOW) | lp3-nx before | lp3-nx now |
|---|---|---|---|---|
| Log of the run | `logs/budokai3_NNN.log`, one per start | `logs/xmow_NNN.log`, one per start | `logs/renut_NNN.log` (and only with a hand-made `lp3.toml`: the built-in default was log off) | `logs/lp3_NNN.log`, on by default (info + log_file_writer) while the port is in development |
| SDK logs | `logs/rex/rex_perfil.log`, `rex_stderr.log`, `rex_crash.log` when a crash happens | `logs/rex/rex_perfil.log`, `rex_stderr.log`, `rex_crash_prev.log` | `logs/rex/rex_profile.log`, `rex_stderr.log` (+ `.prev.log` of each: the base rotates them; `rex_crash.log` on a crash) | same (English names of the base kept; the .prev rotation is already there) |
| Header of a log | `[B3 perfil] ativo=... dock=...` | `[XMOW sessao] ===== XMOW 0.1.20 / build / inicio / modo =====`, pack and config line, "the earlier session left rex_crash_prev.log" | `[build] ...` line only (late: after the language line) | `[LP3 session]` (first line of the log), `[LP3 build]`, pack / config / game_root, renderer state, log settings, earlier `rex_crash.log`, the three chords |
| Marked lines | `[B3 perfil] [B3 fase] [B3 velocidade] [B3 limite fps] [B3 gpu boost] [B3 Deko escala]` (+ shader, passe, entrada, audio, menu hint ...) | `[XMOW sessao] [xmow perf] [xmow res] [xmow menu] [xmow quadro] [xmow saida] [xmow vsync] [xmow gpu boost] [XMOW mapa] [xmow hitch] [XMOW captura]` | none | `[LP3 session] [LP3 build] [LP3 fase] [LP3 io] [LP3 video] [LP3 estado] [LP3 menu] [LP3 captura]` |
| Missing files | one line per try | one line per try | 39 `[NtCreateFile] FAILED` lines + 4 `UPDATE:\` lines in a 5-second console log | `[LP3 io]`: one line per folder at most every 2 s, with the counts and the first names; `UPDATE:\` logged once, then counted |
| Boot / state | `[B3 fase] N` (the game's phase byte, read from guest memory) | `[XMOW mapa]` (the level) | none | `[LP3 fase]`: milestones once each (launch, main thread, language, GPU call, audio client, first file, cooked package, first Bink movie, end of run); the game's own state byte is not known yet |
| Movies | - | - | one `[io]` line per read over 8 ms | `[LP3 video]`: each Bink file opened, and its reads / MB so far |
| Heartbeat | frame-time lines (`[B3 velocidade]`) | `[xmow perf]`, `[xmow hitch]` | none (a quiet log could be a hang or a dead process) | `[LP3 estado]` every 10 s (first 5 min, then every minute): uptime, files opened / not found, seconds without file activity, last milestone |
| Capture chord | L3 + R3 (read at each swap) | L3 + R3 (read at each swap) | none | L3 + R3 read by the SDK's pad driver (there is no swap yet) |
| Capture folder | `b3_deko_diag/entradas/*.bin` (draw inputs), `b3_deko_diag/quadros/swap_N_tick/NN_cena_draw_NNN_*.bmp` (+ `_alfa.bmp`) | `xmow_diag/quadros`, plus `capturas/cap_NNN.bmp`, `volcado_NN/` (render targets), `shaders_dump/*.bin` | none (`capturas/` of the base: PNG every N s, off) | `lp3_diag/registros/captura_NNN/`: `log_recente.txt` (last 2000 log lines), `io.txt` (folder table, movies, milestones), `estado.txt` (renderer state, last milestone, every guest thread's r1 and call chain); `lp3_diag/quadros/` is reserved for the frames |
| What the capture logs | `[B3 Deko captura] quadro=... gatilho=controle desenhos_3d=...` | `[XMOW captura] pedido L3+R3: quadro=... destino=xmow_diag/quadros` | - | `[LP3 menu] chord L3 + R3 detected`, `[LP3 captura] request (...)`, `done: ...` |
| Menu chords | `+` and `-` quick menu, `L + R + Right` advanced | same ("[xmow menu] installed: + and - quick menu, L + R + Right advanced settings") | `A+B+X+Y+L+R` (the base's, log line "game menu buttons: A+B+X+Y+L+R") | `+` and `-` (input_menu_combo = PLUS+MINUS), `L + R + Right`, L3 + R3; each logs `[LP3 menu] chord ... detected` |

Differences kept on purpose: the file names inside `logs/rex/` stay English (rex_profile.log, not rex_perfil.log) because they come from
the base's SDK, and the port's log lines are English (the user's rule). `registros` and `quadros` are the B3 / XMOW folder names.

### What was implemented (no renderer needed)

- `sdk/include/rex/diag/lp3_diag.h` (new, header only; the state lives in `xboxkrnl_io.cpp` because on the PC the kernel is in
  rexruntime.dll): the `[LP3 io]`, `[LP3 video]`, `[LP3 fase]` tables. Called from `NtCreateFile` / `NtReadFile` (xboxkrnl_io.cpp),
  `VirtualFileSystem::ResolvePath` (the unmounted `UPDATE:\` device), the language call (xam_user.cpp), the first Vd* call
  (xboxkrnl_video.cpp) and the first audio client (audio_system.cpp). Not-found statuses (0xC000000F, 0xC0000034, 0xC000003A) are summed up instead of one line each.
- `app/src/lp3_diag.h` (new, header only, included by renut_app.h; no CMakeLists.txt change, so no code generation): `[LP3 session]`,
  `[LP3 build]`, the in-memory copy of the log, the capture, the chord hook, the `[LP3 estado]` heartbeat thread, cvar `lp3_diag_after_s`
  (capture N seconds after the start, no pad needed: for the bench).
- `app/src/renut_app.h`: OnPostInitLogging (session lines), OnPreLaunchModule / OnPostLaunchModule / OnGuestThreadExit (milestones),
  OnPostSetup (starts the hook and the heartbeat), OnShutdown (flush + last milestone).
- Log file prefix `lp3_`: `RexAppLogName()` (app/src/build_stamp.cpp) read by sdk/src/ui/rex_app.cpp; the app's name stays "renut" (saves folder, toml).
- `app/katamari_switch_defaults.toml`: `log_level = "info"`, `log_file_writer = true`, `input_menu_combo = "PLUS+MINUS"`. A release build sets the log back to off.
- `sdk/src/input/switch/switch_input_driver.cpp` and its header: default `input_menu_combo` PLUS+MINUS (the two buttons are kept from the
  game once both are down); `SetChordHook`: the pad driver tells the app on the UI thread when `+ -`, `L + R + Right` (the SDK's own F4
  settings overlay also opens) or `L3 + R3` is pressed. The game menu (blur-nx's, F8) keeps its row for the chord (first choice `(+)+(-)`).
- PC bench link fix found on the way: `rex::thread::Fiber::Current()` read a thread_local that rexruntime.dll does not export
  (guest_fibers.cpp failed to link since the fibers commit); out of line on Windows (fiber.h, fiber_win32.cpp). This header is in the
  generated code's PCH: the PC build recompiled everything once (about 5 minutes here, no code generation).
- `tools/run_pc.ps1` moves a run's `lp3_diag\` into `out\pc_runs\<name>\`.

### Left for when the renderer exists

- The menu drawn (quick menu with `+ -`, advanced with `L + R + Right`); the chords already log `[LP3 menu] ... the menu is not drawn: this build has no renderer`.
- Frames in the capture: `lp3_diag/quadros/swap_N_tick/` as B3 and XMOW have (scene images and `_alfa`, draw inputs in `entradas/`, shader dumps);
  the capture's `estado.txt` already says "frames: none, no renderer" and names the place.
- Markers that need the renderer or game addresses: `[LP3 fase] N` with the game's own phase byte, `[LP3 velocidade]` / `[LP3 limite fps]`
  (GAME TIME), `[LP3 gpu boost]`, `[LP3 res]` / `[LP3 escala]`, `[LP3 perfil]` (profiles of the menu).
- Host thread dump on L3 + R3: with `banjo_stall_watch_seconds = 5` in lp3.toml the capture also asks the stall watchdog for its on-demand
  dump (file `logs/rex/stall_dump`, answer in rex_profile.log). It is off by default (the watchdog is off in the built-in config); decide
  with the first test of this logging.

### Bench evidence (RENUT=OFF PC build, `tools\run_pc.ps1 -Name diag3` and `diag4`, out\pc_runs\)

- Same boot as the console's first test: 0 `[NtCreateFile] FAILED` lines against 39 in the console log's first 5 s, 7 `[LP3 io]` lines.
- Movies: StartupCapcomSpark.bik (3.25 MB in one read), StartupUnreal.bik (173 reads, 5.40 MB), AutoSave.bik, LoadingMovie.bik.
- Folders with misses: `D:\LostPlanetGame\Movies` (9: the `_LOC`, `.wmv` and `.xxx` variants), `D:\LostPlanetGame\MoviesXbox360` (15),
  `D:\Binaries` (EpicInternal.txt), `UPDATE:\` (2 tries).
- Capture at 22 to 25 s: `captura_001/` with the three files; `estado.txt` lists the guest threads (names empty and chains of BEBEBEBE on the bench: fresh stacks).
- Default log name checked by a run without `--log_file`: `app/out/pc/logs/lp3_001.log`.
- Compiled for the Switch (objects only, no NRO): switch_input_driver.cpp, rex_app.cpp, build_stamp.cpp, main.cpp (warnings of the generated header only).
- Not tested on a console: the chords (the pad driver is Switch only), the capture on the SD card, the `lp3_` log prefix on the Switch.

## Renut's Direct3D at Lost Planet 3's addresses (step 2.1, 2026-11-24)

The base's hooks and device offsets were Beautiful Katamari's (XDK 2.0.5632); this game's D3D is D3D9LTCG 2.0.21250, the XDK of
pacman-nx's title update 3. There is no reference image of a 21250 game here, so pacman-nx's pairing tools (d3d_match, d3d_propagate:
they need two images) could not run. What was used instead:

- **Anchors read from the image alone** (tools/d3d_anchor.py: functions from app/generated/renut_register.cpp, `bl` callers, imports by
  name; tools/ppc_show.py: listings with named calls). The import callers place the device functions: VdSwap -> Swap 823E16E0,
  VdInitializeEngines -> XenonGpu_Initialize 823EB230, VdShutdownEngines -> Uninitialize 823EB518, VdInitializeRingBuffer ->
  SetRingBufferParameters 823DABA8, VdQueryVideoMode -> InitializePresentationParameters 823EA9F0. The library spans 0x823D0000-0x823F3A88.
- **The state tables** (records {getter, setter, default}, 12 bytes): render 0x836D2BA8 x101, sampler 0x836D3068 x20 (a run of
  {code, code, value} records in the data); the only reader is InitializeApiState 823EA710. The hook index of Katamari's table is the row,
  so all 222 state hooks come from the image (tools/renut_hook_remap_lp3.py). The sizes of the setters and getters equal pacman-nx's
  gaps byte for byte, which says the library is the same compile.
- **pacman-nx's hook-to-hook distances** (its hook lines carry `Katamari sub_X` and the update's address) bound each function's size; with
  the call graph and the registers read they decided the rest. tools/renut_hook_map_lp3.txt has the evidence for each of 95 hooks (and
  lists the 39 left off with why).
- **Device offsets**: tools/renut_device_offsets_lp3.py (the table Katamari -> 21250 read from pacman-nx's `katamari-nx / pacman-nx /
  tu3` notes, 112 values, none mapped two ways) rewrote 148 annotated lines; the unannotated ones of the ultimate base by hand (public
  fences +0x2B10.., flags +0x2B3C.., creation thread 11016, FVF declaration 0x3118, the unread private words 11008-12223, draw.h's field
  map as pacman-nx's). The code itself agrees: Swap stores SwapCount at +0x4248, the ring code reads +11024, SetPixelShader stores +13068
  (0x330C), CreateDevice allocates 24832 / clears 24704 (0x6080), BehaviorFlags at +24392, the XDK build qword is copied to +11008.
- **Guest data**: format table 0x82337180 (u16[64] found by its bits-per-pixel bytes, one match), caps 0x82337298 (GetDeviceCaps 823DCA18's
  304-byte copy), build qword 0x836D3228 (0x0002000053024000), VdGlobalDevice record 0x820009F8 (0xFFCAE000), full viewport 0x82337204
  (SetSurfaceInfo's argument), HiZ owner 0x837AD834 (cleared in Destroy), no-large-pages flag 0x837992FC (XPhysicalAlloc 0x83301578).
- **LTCG**: the argument registers each hook reads were compared with its handler (listed in the map file). Findings: CreatePixelShader /
  CreateVertexShader take only the function (no device), SetGammaRamp / SetPWLGamma keep Flags (r4 = 0: the `_flags_hook` handlers),
  Clear takes Z in f1 and the stencil in r9, ClearF stencil in r8, Resolve is the full public form (r3..r10, f1, stack), LockResource
  has the Katamari form (type in r4), Lock2DSurface / LockSurface have no unused argument, BeginRingBig / KickOff take the device.
- **A game that links queries**: 823DD178 is D3DQuery_GetData (type 9 at +4); `RENUT_D3DQUERY_GETDATA_HOOK(sub_823DD178)` is not added yet.
- post_codegen was run in full again after the hooks moved (app/config/renut_gpu_funcs.toml lists the 317 hooked addresses; direct_calls
  --check: 0 convertible). The stamp and the manifest were not touched.
- `KATAMARI_RENUT_HOOKS` (the option keeps its name) is ON by default now: the hooks register at this game's addresses.

## Test 3's crash: the vertex shader bind at 823E73D0 (step 2.2, 2026-11-24)

Test 3 (renut-wip f8f93f3d, console): boot, deko3d up, ~237 shaders created, crash at 11 s: read of guest 0x70330000 (the end of the
stack page) in `sub_823E73D0`, called from `sub_82C1A4E8` (0x82C1A73C), r1 = 0x7032F440.

- **What 823E73D0 is** (tools/ppc_show.py): the first release's five-argument `D3DVertexShader_Bind(shader, Flags, declaration,
  strides, pixel shader)` in XDK 21250 (the unhooked "D3DVertexShader_Bind" of tools/renut_hook_map_lp3.txt, Katamari 8263FBD0). One caller
  (the game's shader wrapper 82C1A4E8, which passes r3 = *(wrapper)+8 = the CreateVertexShader result, r4 = 0, r5 = the declaration,
  r6 = a 16-word stride array on its stack, r7 = a pixel shader). Evidence from the code: it copies `r6[i] >> 2` as bytes into a
  stack buffer for `i = 0 .. r5[28]` (the declaration's highest stream, stored by 823DC780 at +28, elements at +52), calls 823E64D0 /
  823E6390 / 823E65F8 to patch the vertex fetch constants at shader +872 / +896 (the 872-byte VS container XGRegisterVertexShader
  823DC3B0 memsets) and ends with `ori 0x40` on the flags at +872. This is the same function rehatched-nx's port 173 note describes
  ("Unhooked, the game's own Bind read a declaration record of CreateVertexDeclaration's hook as its own and ran off the stack").
- **Why it crashed**: Renut's CreateVertexDeclaration hook (823DC870) returns a host record whose guest block holds no XDK layout.
  The crash dump's r5 (0xBBCA3D70) has +24 = 0x02000000 and +28 = 0x703DCABB, which is the record's own address stored byte-swapped. The
  loop count read from +28 is 0x703DCABB, so the stack-buffer loop walked r6 up past 0x70330000 (x0 = 0x7032FFFC, w2 = 0x70330000 in the
  host registers: the `ldr w3,[x19,w2]` of `lwzu r8,4(r10)`). r3 / r7 in the dump are our type-6 / type-7 shader records (Common 6 / 7,
  refs 1), which is the expected pair.
- **Fix**: the hook `BANJO_RENUT_HOOK(sub_823E73D0, D3DVertexShader_Bind_flags_hook)` (the five-argument handler already in
  hooks/shader.cpp; it binds the shader to the declaration record and the strides in Renut's own tables and ignores Flags and the last
  register). `app/config/renut_gpu_funcs.toml` lists the address, and the one direct call to it in the generated code
  (renut_recomp.71.cpp, `__imp__sub_823E73D0` at 82C1A73C, which post_codegen's direct_calls would have left alone had the address been
  listed) was changed to the hooked entry by hand, so no codegen / post_codegen was rerun (renut_gpu_funcs.toml is not an input of
  codegen.d). A later full post_codegen gives the same call.
- **Confidence**: high that this function is the bind and that the unhooked run is the crash (the loop count, the dump and rehatched-nx's
  identical failure agree). The arguments' registers (r3 shader, r5 declaration, r6 strides) are read from the code and the caller.
  Whether the next unhooked function (the "not found" list) crashes after it is unknown; the test will say.

### Shaders of test 3 in the package

The console captured 237 shaders (201 pixel, 36 vertex) into `shader_capture/`; none is in the image's 9. They were copied (the capture
folder kept) into `out/renut_shader_dump` (246 with the image's), and the base's path was run by hand with the repository's
tools (tools/switch_shaders.ps1's steps, usogeral's Python, the PC tree's `app/out/pc-renut` XenosRecomp): early-alpha pass 1 and
tools/renut_early_alpha.py, the translation with BANJO_HLSL_OVERRIDE and BANJO_DEKO3D_SPIRV_DIR, tools/deko3d_shaders.py,
deko3d_glsl_opt.py, deko3d_shader_package.py (-> app/out/renut_switch/deko3d_glsl_switch.cpp) and
renut_switch_shader_cache.py (-> shader_cache_switch.cpp). One shader failed to translate: vs_0ff548d34e454b3d
(dxc: "partial explicit stage input location assignment via vk::location(X) unsupported").

## Test 4's hang: a busy loop on D3DQuery_GetData (step 2.3, 2026-11-24)

Test 4 (renut-wip 80c385a8 minus the query hook, console): logos, auto-save notice, a loading screen with the icon, then a black frozen
picture for ever; the + and - menu still opened (so the process and the UI thread were alive), no crash.

- **What the logs say.** rex_profile.log, per-thread CPU of each 10 s window after the loading screen: window 2 (7 fps) two threads
  at 54.7 % (the unnamed `XThreadFD9BB520`, priority 0x3B, and `AK::EventManager`), window 3 and 4 (0 fps, 220 % in all): the same two
  threads at 100.0 % each, no yields, and "Main XThread" at 0.0 % (parked in a wait). So a guest thread spins at full speed while the
  game thread waits for it. The renderer is not stuck: the last renut line is frame 452 at uptime ~25 s (the first 3D scene's targets:
  1280x720 D24FS8 depth, 2_10_10_10 targets, the first depth resolve read), then nothing more is asked of it (no swap, no draw).
  After ~21 s no file is opened or missed any more (the loading script is not loading), XMA keeps kicking (1850 per 10 s, 0 contexts
  decoded: silence, not the cause).
- **Why the stall dump did not say.** The guest thread chains of the L3 + R3 captures (`estado.txt`) are the r1 back chain only: the
  recompiled code does not keep a PowerPC link register on the guest stack, so the list is r1 values and `00000000` / BEBEBEBE
  (the stack fill), never a return address. No dump of the guest waits ran (banjo_stall_watch_seconds was 0). Making the thread
  dump print real return addresses is not possible without changing the generated code (the LR never reaches the stack); the
  stall watchdog's wait list (what each blocked guest thread waits on and for how long) is the answer on the console, now on, below.
- **The loop (static analysis, tools/ppc_show.py and the generated code).** `sub_82C0F760` (the game's wait for a query, in
  renut_recomp.256.cpp) is
  `do { r = D3DQuery_GetData(query, buffer, 4, flags = 1 /* flush */); } while (r != 0);`, and adds the elapsed ticks to a global
  (a running total at guest 0x8374AD90). `D3DQuery_GetData` is the image's `sub_823DD178` (the "A game that links
  queries" line of the D3D section above): type 9 (occlusion) at +4, the issued bit 0x40 of the byte at +20 (else 0x8876086A), the
  fence at +24 compared with the device's completed-fence word (+11024 / +11036), up to 30 block pointers from +28 (count at +148),
  each block's address formed as `(p & 0x1FFFFFFF) + (((p >> 20) + 0x200) & 0x1000)` through the 0xC0000000 view (the same
  formula as `native::QueryBlockPhysical`), and the 0xFFFFFEED "not written yet" test on the counts. Under Renut no GPU packet runs,
  so the ZPASS counts never replace the sentinel and the function says "pending" for ever. This is exactly what blur-nx's port 76
  (key 213, `blur_renut_occlusion_queries`) fixed for its XDK 11164 image: its `D3DQuery_GetData` (sub_8224CD70) has the same layout
  word for word. UE3's occlusion queries start with the first 3D scene, which is where the picture froze (frame 452).
  The second spinning thread (`AK::EventManager`) is explained by the first: Wwise's event manager busy-waits on the game thread,
  which is parked in its wait for the render thread (a UE3 render fence); unproven, the next run shows it.
- **Fix.** `RENUT_D3DQUERY_GETDATA_HOOK(sub_823DD178)` at the end of d3d/hooks/state.cpp (the base's macro: answers the issued
  occlusion query as the reference's GPU does, 1000 samples passed, clears the fence word, then runs the game's own GetData).
  `app/config/renut_gpu_funcs.toml` lists 0x823DD178 (tools/renut_gpu_funcs_lp3.py now also reads that macro's lines; before it
  would have dropped the entry). The two direct calls to it in the generated code (renut_recomp.256.cpp, the two `bl 0x823dd178` of sub_82C0F760, from
  `__imp__sub_823DD178` to `sub_823DD178`, the same hand edit as test 3's bind) go through the hook; a full post_codegen gives the
  same call because the address is in renut_gpu_funcs.toml (direct_calls.py reads it). The stamp and the manifest were not touched.
  A query GetData finds in another state (not type 9, not issued) is logged (first 8) as "GetData on query ... not answered".
- **Confidence.** High that this is a hang of the game and the one seen in the profile (a 100 % thread spinning, the game thread
  parked, the loop found in the code at the point the 3D scene starts, and the same cause and cure at the reference port). Not
  proven by a run: the PC bench with Renut was not used (the earlier try, build_pc_renut3.log, ended in a failed code generation; a
  new tree regenerates the code, 45 to 60 minutes and the hand edits above at risk). If the next run still freezes, the stall
  watchdog's dump names the waits.
- **Diagnostics added for the next run.** `banjo_stall_watch_seconds = 10` in the built-in defaults (katamari_switch_defaults.toml):
  10 s without a game frame writes every thread's state and the guest waits (object, owner, how long, set since?) to
  logs/rex/banjo_profiler.log (the L3 + R3 capture also asks for it). `[renut] occlusion query ... answered` (first 4) and
  `GetData on query ... not answered` (first 8) lines in the log. Unhooked D3D functions the game still reaches are not logged:
  the 39 left are listed in tools/renut_hook_map_lp3.txt; the guest reaches them as plain guest code, which cannot be counted
  from the hooks. Next candidates if it freezes again at the same place: BeginTiling / EndTiling (UE3 tiles at 720p with MSAA),
  D3DDevice_SetPredication, the rest of the query functions (Issue itself runs as guest code: it writes the sentinel through the ring
  pointer Renut's BeginRingBig hook gives, which is harmless).

### Shaders of test 4 in the package

Nine new captures (ps_218643b3771b0a1d, ps_40f80a8f5db94570, ps_8438d9b40e5be550, ps_e2a0810aed3db770, vs_269e4f76a4c74e0d,
vs_3cf1761a54b7348a, vs_6665e2686fe66e3f, vs_707a67423b1c5028, vs_b2d63ef22740a884) were copied (the capture folder kept) into
out/renut_shader_dump (255 files); the tenth, vs_0ff548d34e454b3d, was already there and had failed in test 3's package too.
**vs_0ff548d34e454b3d**: dxc's "partial explicit stage input location assignment via vk::location(X) unsupported" came from the
shader's inputs Position 0 to 7 (eight stream copies: decoded from the container's vertex element table, flags 0x102A1111): the
RENUT_VERTEX_INPUT_LOCATIONS table (XenosRecomp/shader_common.h, shared by the translator and vertex_format.cpp's input layout) had
Position 0 to 4 only, so Position 5, 6, 7 got no `[[vk::location]]` while the others had. Rows added: Position 5, 6, 7 at locations
29, 30, 31 (the host layout fills every row with a zero stream, now 32 elements; the deko3d package renumbers a shader's inputs to
uam's 16 as before). XenosRecomp was rebuilt (app/out/pc-renut/xenos_recomp/build), the steps of tools/switch_shaders.ps1 were run by
hand as in test 3 (early alpha pass 1, renut_early_alpha.py, the translation with BANJO_HLSL_OVERRIDE and BANJO_DEKO3D_SPIRV_DIR,
deko3d_shaders.py, deko3d_glsl_opt.py, deko3d_shader_package.py, renut_switch_shader_cache.py).
The package: 255 of 255 shaders translated and compiled by uam (47 vertex, 208 pixel; 0 failed, test 3's was 245 of 246), deko3d_glsl.bin 768 KB, SPIR-V cache 427 KB (renut_switch_shader_cache.py read out/deko3d_shaders/shader_cache_deko3d.cpp copied into out/lp3_pc_cache/renut_gpu/shader_cache.cpp, as in test 3).
