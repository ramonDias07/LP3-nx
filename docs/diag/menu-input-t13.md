# LP3 test 13 (build 4389172c): menu background, icons, port menu, hitch/input (progressive notes)

Log: logs-teste13-2026-11-25\logs\lp3_001.log, NULs stripped -> scratchpad\main.log (5247 lines, 2795 [drawlog]).
Line numbers "L####" below are main.log lines.

## Problems 3 + 4 (port menu invisible, input lost): ONE cause, the UI thread is saturated by L3+R3 captures

### Facts
- The chord hook (lp3_diag.h:251 OnChord) runs on the UI thread: switch_input_driver.cpp:975-983 notify_chord ->
  CallInUIThread. The F8 key of the game menu also goes through CallInUIThread (switch_input_driver.cpp:1066-1072).
- The UI thread's queue is one FIFO (sdk/src/ui/windowed_app_context.cpp:138-160 ExecutePendingFunctionsFromUIThread).
- Capture() (lp3_diag.h:147-248) runs synchronously on the UI thread for every L3+R3 press: log ring tail (2000 lines),
  io.txt, estado.txt with RexGuestCallChains, stall_dump trigger, CaptureFrame (<= 1 s wait, banjo_renut_capture.h:13),
  then a 2.7 MB BMP written row by row to the SD. Measured "request" -> "done": 5-18 s each
  (085 5.2 s, 089 17.9 s, 093 14.2 s, 098 18.0 s at 07:08:55-07:09:13).
- 21 "menu shortcut: L3 + R3" presses, 17 captures run (085-101), 16 done; 101 still running at the log end (07:09:47).
  From 07:07:21 to the end the UI thread is busy with captures back to back (each "done" is followed within 60 ms by the
  next queued "request").
- The SDK menus (the game menu is a rex::ui::ImGuiDialog) are RECORDED on the UI thread: renut overlay pump,
  overlay/app_integration.cpp:46-65 (CallInUIThreadDeferred -> RecordSdkMenus -> drawer->Draw), and Present only draws
  the latest recording (app_integration.cpp:113-116, present.cpp:676-679). A UI thread stuck in captures records no menu.
  GameMenuDialog::OnDraw (game_menu.cpp:859-) is also what moves kOpening -> kOpen and handles the menu's buttons.
- Timeline of the + and - presses (driver thread logs at press time; the UI thread acts much later):
  9 presses "menu shortcut: the game menu (input_menu_combo)" 07:07:56.567 (L2587) ... 07:08:19.844 (L2745);
  first F8 executed at 07:08:55.065 (L4615 "game menu: open", 59 s after the press) right after capture 097's "done";
  the other 8 at 07:09:32.498 all in the same millisecond (L5151 "game menu: closed", L5159 "game menu: open",
  8 x "[LP3 menu] chord + and -" L5152-5160) right after capture 100's "done"; the press at 07:09:42.759 (L5209) is
  still queued behind capture 101 at the log end.
- Open() (game_menu.cpp:678-693) calls rex::ui::SetGameInputBlocked(true); rex_app.cpp:338-341 then returns false from the
  input system's active callback -> the game sees neutral pads. So from 07:08:55.065 to the end (except the same-ms
  close/open at 07:09:32.498) the game had NO input, and the menu was never drawn because the UI thread was inside
  Capture() (see the queue order below).
- Captures 097-100 (quadros_png) show the same frozen frame with the prompt "PRESSIONE [icon] PARA ATIVAR MARCADORES DE
  NAVEGACAO": the tutorial waits for a button the game can no longer receive (captures read the guest image only,
  present.cpp:393-566, so the overlay would not be in them anyway).
- "[LP3 menu] chord + and - (quick menu) detected: the menu opens" (lp3_diag.h:252-255) is printed unconditionally
  when the hook runs; it says nothing about the menu actually opening (it can mean "closes").

### Exact queue order (why the menu was NEVER drawn, not just late)
The UI queue executed entries in press order with a 60-70 s lag:
- capture 097 = the L3+R3 press of 07:07:51.563 (ran 07:08:45.4-07:08:55.06);
- F8 #1 + its chord (pressed 07:07:56.567) at 07:08:55.065 -> "game menu: open";
- captures 098/099/100 = L3+R3 presses of 07:08:03.704 / 05.703 / 07.085 (ran 07:08:55.1-07:09:32.5);
- F8 #2..#9 (pressed 07:08:08.3-07:08:19.8) at 07:09:32.498: #2 BeginClose ("closed"), #3-#8 no-ops (Toggle ignores
  kClosing, game_menu.cpp:671-676), then ONE overlay-pump entry (enqueued ~07:08:17.56, right after capture 093's
  "done" 07:08:17.540 and before press #9) ran: OnDraw kClosing -> kClosed; then #9 -> Open() again.
- capture 101 (press 07:08:37.879) started 07:09:32.551; 4 more L3+R3 presses (07:08:49.8, 52.8, 07:09:00.5, 28.9)
  and the F8 of 07:09:42.759 still queued at the log end.
The overlay pump (app_integration.cpp:53-63) keeps ONE entry in the queue (pending_) and re-queues it 16 ms after it
runs, i.e. at the TAIL of a queue that was ~60 s long: it ran about once a minute (07:08:17.55, 07:09:32.498). Between
07:08:55.065 (open) and 07:09:32.498 it never ran, so GameMenuDialog::OnDraw never ran while the menu was open: nothing
recorded, nothing drawn, still kOpening, + could not close it (the menu reads its buttons in OnDraw). After 07:09:32.498
it was open again and the next pump run would have been after captures 101-104 (~07:10:30+): the log ends 07:09:47
(the user left via HOME: "[clock] 1979 ms ... suspended", L5247).
Input: blocked from 07:08:55.065 to the end (a sub-millisecond gap at 07:09:32.498). That is the "input lost after
the hitch": it started 9 s before the 07:09:04 report, and it never came back because the menu could not be drawn.

### Why it worked before
The L3+R3 capture chord is new (lp3-nx 2026-11-24, switch_input_driver.cpp:1080-1095 + lp3_diag.h:146-266). Earlier
tests had no multi-second synchronous work on the UI thread, so the pump ran every ~16 ms.
Side cost of every capture: the on-demand stall dump pauses every thread: banjo_profiler.log shows a 250-340 ms hitch
right after each "on-demand dump (stall_dump)" (lines 7-1580).

### Fix (code)
1. lp3_diag.h: the capture leaves the UI thread and is coalesced (one at a time, presses meanwhile dropped).
   Context gets `std::atomic<bool> capture_wanted{false};`
   OnChord case 2:
       REXLOG_INFO("[LP3 menu] chord L3 + R3 (diagnostic capture) detected");
       if (C().capture_wanted.exchange(true))
         REXLOG_INFO("[LP3 captura] one is pending or being written: this press is ignored");
       break;   // (no Capture() here: this runs on the UI thread)
   Start()'s worker loop (it already wakes every 100 ms), before the heartbeat:
       if (ctx.capture_wanted.load()) { Capture("L3+R3"); ctx.capture_wanted.store(false); }
   (Capture already has its own mutex; CaptureFrame waits at most 1 s for the render thread, not the UI thread.)
   Optional: a key lp3_diag_capture_host_dump (default false) around the stall_dump trigger (lp3_diag.h:197-203) so a
   capture does not pause every thread for ~300 ms.
2. Safety net, so an undrawn menu can never hold the controllers (sdk/src/ui/imgui_dialog.cpp:27-28):
       std::atomic<int64_t> g_game_input_drawn_ms{0};
       static int64_t UiNowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(
           std::chrono::steady_clock::now().time_since_epoch()).count(); }
       void NoteGameInputBlockDrawn() { g_game_input_drawn_ms.store(UiNowMs(), std::memory_order_release); }
       bool GameInputBlocked() {
         // lp3-nx (test 13): a menu not drawn for 500 ms (the UI thread held up) does not keep the controllers
         return g_game_input_blocked.load(std::memory_order_acquire) &&
                UiNowMs() - g_game_input_drawn_ms.load(std::memory_order_acquire) < 500;
       }
   declare NoteGameInputBlockDrawn() in sdk/include/rex/ui/imgui_dialog.h next to GameInputBlocked (line 30);
   game_menu.cpp Open() (line 689): `rex::ui::SetGameInputBlocked(true); rex::ui::NoteGameInputBlockDrawn();`
   game_menu.cpp OnDraw (line 859, after the kClosed return): `rex::ui::NoteGameInputBlockDrawn();`
   (kClosing still clears the block itself; the driver's own PLUS+MINUS gate keeps the opening chord from the game.)
3. Honest logs (instrumentation that stays): switch_input_driver.cpp notify_chord (975-983) and the F8 lambda
   (1066-1072) capture the press time and log the queue delay when it is over 250 ms:
       auto run = [hook, chord, t0 = std::chrono::steady_clock::now()] {
         const auto late = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
         if (late > 250) REXLOG_WARN("menu shortcut: chord {} handled {} ms after the press (the UI thread was busy)", chord, late);
         hook(chord); };
   lp3_diag.h:252: replace "the menu opens" with "F8 sent to the game menu (see the next 'game menu: open/closed')".

## Problem 4: the hitch around 07:09:04 (and why it is NOT what took the input)

### Facts
- banjo_profiler.log:1175-1238: "[stall] #1 dump 1: no frame for 10.1 s (2307 frames so far)", then "[hitch] ... the
  longest 10387 ms" and "#1 ended: frames resumed after 10.6 s". In the dump the main guest thread waits on Event
  0xf8000294 (100 ms timeout, last set 10.1 s ago) = it waits for the renderer; one host thread (CPU 2386.8 ms, condvar
  wait at +0x4b6f524) is the busy one; Log writer is inside an FS IPC (svc 0x21).
- main.log L4644 (07:09:04.504, a 20.1 s window, the game thread itself stalled): "render thread busy 120.97 ms a frame";
  the pacing line: "10387.2 at 162.2 s (waits 0.0 / 7146.4 / 0.0 / 0.0; render 7157.9, GPU 428.0)": one game frame of
  10.4 s, 7.1 s of it waiting in Swap's frames-ahead limit for a render-thread frame of 7.16 s (GPU only 0.43 s).
  So the 120.97 ms "a frame" is that one frame averaged over 87.
- The render thread's 7.2 s:
  a) blocking shader compiles: the deko3d line of that window says "uam 37 compiles ... blocking: 16 a draw waited for
     (5170 ms in all, boost mode 16 times)" against "7 ... (1548 ms)" in the window before: 9 new blocking waits, ~3.6 s.
     They are the "[deko3d] uam: BLOCKING (a draw waits) run-time variant" lines at 07:08:54.112, .453, .797, .873,
     07:08:55.513, .620, .726, 07:08:56.318, 07:09:01.273 (and 07:09:04.763/.865/07:09:05.054 right after) = generic
     variants missing from the DKSH cache (plume_deko3d.cpp:2267-2268; banjo_deko3d_fast_first_compile text).
     New shaders also appeared: "not in the shader cache: captured" ps B94BD53997CDDB37 and ps 4477FC87FE085214 at
     07:09:04.448/.470 (and ps B39BDB20B7118864, C97E4DA3F33D3443, C9ECBEAE88586E11, vs EF86CB3CE568EE3B at 07:07:58);
     "DRAWS NOT DRAWN: 5 / 49 (no host shader)" at 07:09:04 / 07:09:14. The game entered new content (new materials).
  b) SD starvation: capture 098 ran 07:08:55.123 -> 07:09:13.087 (18 s, the slowest; its first part alone 13 s) and the
     game's streaming reads crawled meanwhile: "[io] SLOW: read 32768 bytes of ... AkBnk_GLO_SND_WISE_Music_FTP.stm ...
     took 1254.0 ms" (07:08:58.422), 1092.3, 267.9, 942.5, 567.0, 417.7, 1076.2, 415.0 ms (07:08:58-07:09:04);
     "[io] 15 s: ... 21 reads 0.7 MB in 4192.2 ms, worst 1254.0 ms" (07:09:02.343). The capture's log_recente (2000
     lines), estado.txt and a 2.7 MB BMP written row by row (lp3_diag.h:164-245) compete with the game's reads (and
     the log writer, which the render thread's logging feeds).
  c) every capture's on-demand stall dump pauses all threads (~250-340 ms hitches after each dump in banjo_profiler).
- rex_profile.log: the 10 s blocks around it show "game 4.1 fps" (line 1789) then a 10.2 s block with "clocks: CPU
  1020.0 MHz" (line 1934; every other block 1428 MHz): the boost-mode switches of the blocking compiles
  (banjo_deko3d_compile_wait_boost) were in progress when it was sampled. Not a cause.
- The rex_profile.log per-thread sections have "no samples" (sampler off); the dumps with stacks are in
  banjo_profiler.log (the log names tools/switch-cpu-profile.py to resolve the offsets; it is not in lp3-nx/tools: profile_threads.py may be the local equivalent).

### Why the input stayed lost
Not the hitch, not XInput, not focus: the invisible game menu (problem 3). The block started at 07:08:55.065, 9 s
before the 07:09:04 report (the user perceived both together), and never ended (see the queue order). No other path
blocks the pads: Poll forces neutral only when is_active() is false (switch_input_driver.cpp:1344-1351), and the
active callback is false only for GameInputBlocked() or an SDK overlay with nav focus (rex_app.cpp:338-348); no SDK
overlay (F3/F4/console/achievements: "menu shortcut: L+R+..." lines) was opened in this run.

### Fix
- The input part: problem 3's fixes 1 and 2.
- The hitch: (1) the captured shaders into the package (the 6 .bin in diagnostico\logs-teste13-2026-11-25\
  shader_capture, as the warning says "the next build adds it"); (2) the BLOCKING run-time variants into the shipped
  variant cache: tools/deko3d_variant_cache.py --runtime-log on this lp3_001.log (the hashes 16e919ed0e96241f,
  3ec31631bf2c52f6, 3220a1163e8a1c8f, 68e3c34b84f21c9b, 9c2ea59a5f40f807, 608998de225674a6, 578bfba02bb48092,
  1859679be5f50239, 208198876fc00c15, 8e1a941af8a92498, fd0a2a5007cc083d, f5fc0fad62e934dc and the others in the
  log); (3) captures off the UI thread and without the host-thread dump by default (problem 3 fix 1), and no captures
  in the middle of play for the test (the drawlog already writes ~700 lines a frame to the same card).

## Problem 1: main menu, text only (what the log proves and what it cannot)

### Facts
- Menu frames: captures 085 (07:06:46.6) and 086 (07:06:51.9); drawlog frame 791 (07:06:49.287, 129 lines) between
  them; [trace] frame 07:06:52.341-.378 (main.log L610-~700). Frames 391/591/991/1191/1391 are 1-draw frames
  (fades / loading: "frame 591 draw 0 ... ps 854FBD96C467E2EA", later "ps 82C1EB5CB44C4911").
- captura_085/086.png (640x360): 98.3 % / 98.5 % of the pixels are exactly 0 (scratchpad px.py). Not a dim image: the
  composite writes pure black under the UI.
- The tail of the menu frame is the same as gameplay's, which now shows a correct picture (frames 1591/1791/1991/2191/
  2391): tonemap ps 4D44F6C80CA0BDE1 -> BBCA0270 -> resolve 44823DC0 -> copy ps C77695D32754A122 -> UI -> resolve
  BBCA0370. Grading LUT: "stacked texture 44823D00 ... copied from resolve destination 44823D40" from 07:06:37.691 (the
  test 11 fix works, L322); "7e3 preferred" 218/218 and 320/320 in the menu's report windows (L419, L609): the scene
  resolve through the 0x36 view carries the 7e3 pixels.
- So the black is in the menu's SCENE, upstream of the composite: what is drawn into the 7e3 target BBCAB2F0.
- The menu's scene is tiny: 35-64 draws a frame (12364 draws / 355 frames, 16396 / 256) against 600-700 in gameplay.
  Frame 791:
  A) a 256x256 pass (trace: clears rect (0,0)-(256,256)): 20 quads vs 3CF1761A54B7348A ps E2A0810AED3DB770 (6-15
     indices, opaque) + 1 additive (ps 40F80A8F5DB94570, 12 indices) into the 7e3 target, resolve 44823E40 rect
     (0,0)-(256,256), draw 22 (ps F214EC8AA8DA4BF2) samples 44823E40 into BBCAAFF0 256x256, resolve -> BBCAAF70.
     NOTHING samples BBCAAF70: "sample resolved BBCAAF70" occurs 0 times in the whole log (the trace prints every
     gpu-written texture a frame binds, textures.cpp:2241-2245). A scene capture / render-to-texture whose consumer is
     missing.
  B) the main pass: 26 depth-only quads (ps 0) into BBCA0270, then the same 26 in colour into the 7e3 target
     (5 x ps 8438D9B40E5BE550, 1 x ps 218643B3771B0A1D, 20 x ps E2A0810AED3DB770), depth downsample (samples BBCAB170 and
     a 1024x720 8888 resolve destination BBCAB070 that only the menu binds, L635), 2 additive draws ps 40F80A8F (14700
     and 12 indices), then the normal post chain.
- Ruled out by the log: dropped draws (no DRAWS NOT DRAWN before 07:08:04), unsupported formats (no "not supported"),
  textures made from guest memory over a resolve destination (no "[flash] ... made from guest memory"), the stacked
  LUT (copied), a Bink file (no .bik opened between 07:06:24 and 07:06:55; only the startup movies, LoadingMovie and
  LS_NPH_West.bik for the loading screen of capture 088), shaders (none captured before 07:07:58).
- Not provable from this log: the drawlog has NO textures (draw.cpp:10267-10276 prints shaders, counts, target, state
  only), so which textures the menu quads sample is unknown.

### Ranked hypotheses
1. The background quads (ps E2A0810A / 8438D9B4 / 218643B3) sample a texture whose host image is black: a render
   target the game fills by another path (a UE3 TextureRenderTarget2D / Scaleform render texture: the unread 256x256
   BBCAAF70 is the suspect producer; its consumer reads another header or address), or a texture uploaded while its
   guest memory was still zero and never re-hashed.
2. The game draws the background with a draw renut skips silently before the draw log: sasrt_gpu_skip_inert_draws
   (draw.cpp:13299-13308: colour mask 0, no depth write, no stencil op). Low (a background draw writes colour).

### Instrumentation (build) + toml for test 14
(a) Textures in the draw log. draw.cpp, in namespace renut::gpu before the anonymous namespace at line 4236:
    bool DrawLogFrameLocked(uint64_t frame);
    // lp3-nx (test 13): the draw log's textures, noted by FillTextures in a frame the draw log takes
    struct DrawLogTex { u32 va; u32 dword[6]; };
    DrawLogTex g_drawlog_tex[32];
    u32 g_drawlog_tex_mask = 0;
  FillTextures (line 4650), right after `fetch_mask &= (1u << d3d::kTextureFetchSlots) - 1u;` (line ~4712):
    const bool drawlog_tex = DrawLogFrameLocked(TextureFrameLocked());
    if (drawlog_tex) [[unlikely]] g_drawlog_tex_mask = 0;
  first thing in the main slot loop (line ~4786, after `const u32 texture_va = SlotTextureVa(device, r);`):
    if (drawlog_tex) [[unlikely]] {
      g_drawlog_tex[r].va = texture_va;
      std::memcpy(g_drawlog_tex[r].dword, fetch.dword, sizeof(g_drawlog_tex[r].dword));
      g_drawlog_tex_mask |= 1u << r;
    }
  DrawLog (line 10267): build a suffix and append it to the existing RGPU_INFO ("...; colour at {:08X}, depth at
  {:08X};{}", ..., tex):
    std::string tex;
    for (u32 bits = g_drawlog_tex_mask; bits; bits &= bits - 1) {
      const u32 r = u32(std::countr_zero(bits));
      TextureFetch f;
      std::memcpy(f.dword, g_drawlog_tex[r].dword, sizeof(f.dword));
      u32 w, h, d;
      f.Size(w, h, d);
      const HostTexture *t = FindHostTextureLocked(g_drawlog_tex[r].va);
      tex += fmt::format(" t{}={:08X} base {:05X}000 fmt {} {}x{}x{}{}{} {}", r, g_drawlog_tex[r].va, f.BasePage(),
                         u32(f.Format()), w, h, d, f.Stacked() ? " stacked" : "", f.Tiled() ? "" : " linear",
                         !t ? std::string("no-host") : t->gpu_written ? std::string("resolve")
                            : !t->uploaded ? std::string("not-uploaded")
                            : fmt::format("guest hash {:016X}", t->content_hash));
    }
  (A chain-reused draw keeps the last set: FillTextures is not called when the textures did not change.)
(b) Inert skips in the draw log: draw.cpp:13304, inside the if, before `return true;`:
    if (DrawLogFrameLocked(TextureFrameLocked())) [[unlikely]]
      RGPU_INFO("[drawlog] frame {} inert draw skipped (sasrt_gpu_skip_inert_draws): vs {:08X} ps {:08X} dc {:08X}",
                TextureFrameLocked(), inert_device.U32(d3d::kDeviceOffsetVertexShader),
                inert_device.U32(d3d::kDeviceOffsetPixelShader), dc);
(c) toml (one window: the menu from ~15 s, the prompt frames to ~110 s after the first draw; 1 frame in 100):
    banjo_renut_diag_draw_log_s = 15
    banjo_renut_diag_draw_log_until_s = 110
    banjo_renut_diag_draw_log_every = 100
    banjo_renut_diag_resolve_trace = true
  Expected: the menu frames list the textures of ps E2A0810A / 8438D9B4 / 218643B3 / 40F80A8F; "resolve", "no-host",
  "not-uploaded" or a guest hash that never changes on the background quads names the cause; a base page equal to
  BBCAAF70's destination finds the consumer of the 256x256 capture.
  Toml-only alternative (no build): banjo_renut_diag_show_texture = "44823E40" (present.cpp:570-587 replaces the frame
  with the scene texture, raw 0x36 view, gamma 1). Menu black there = the scene draws are black (hypothesis 1); menu
  visible there = the composite drops it. Not in the drawlog run (it replaces every frame).

## Problem 2: button icons missing in prompts

### Facts
- Prompt frames with the gap: captures 090 (07:07:46), 091 (07:07:54), 095-100. Drawlog frames 1791 (07:07:52.8),
  1991, 2191, 2391: after the copy ps C77695D3 the ONLY UI draw is one text batch: vs 54ECD90236BCCFFA ps
  315CBA12C0C9481F, tri list, 768 vertices (a fixed Scaleform batch size: the menu frame has 9 of them), blend 01000706.
  No separate icon draw at all.
- Not a dropped draw: no "DRAWS NOT DRAWN" in the 07:07:44-07:07:54 report (the first one is 07:08:04.166, after 4 new
  shaders were captured at 07:07:58), yet capture 091 already lacks the icon; dropped draws would not be in the drawlog
  anyway (draw.cpp:13543 returns before DrawLog at 14601).
- Not a stale resolve (Mass Effect's second cause): in every gameplay [trace] frame the UI part samples no resolve
  destination except 44823DC0 (the copy's).
- Not an unsupported format, not "[flash] made from guest memory".
So the icon is either (i) a glyph inside the 768-vertex text batch whose texels are empty in the glyph texture (a font
of button glyphs not rasterised, or written by the CPU where renut does not re-read it; SDK 0006 fixed missing LETTERS
this way), or (ii) never submitted by the game (Scaleform skips an <img> whose image failed to load: the gap is
reserved by the tag's size), or (iii) skipped silently before the draw log (inert skip, low).

### Instrumentation (same build and toml as problem 1)
- (a) prints the text batch's texture(s): one texture (glyph cache, k_8 or 8888) -> (i)/(ii); a second slot -> that
  texture's source tag says why it is empty.
- (b) shows any silently skipped draw in the prompt frames.
- Then, toml only: banjo_renut_diag_show_texture = "<the text batch's texture VA>" (2D, so DiagTextureImageLocked takes
  it) shows the glyph page: a blank icon cell -> (i); no icon cell at all -> (ii).
- The 6 captured shaders go into the package anyway; if a later prompt gets its icon after that, it was also a dropped
  draw (the 162/124/32 drops at 07:08:04-07:08:24 coincide with prompts 093-095).
