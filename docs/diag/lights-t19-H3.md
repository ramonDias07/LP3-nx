# LP3 test 19, hypothesis H3: trails and haze from render targets that keep old content

Read-only. Nothing built, run or edited in R apart from this file. Code lines are at HEAD e1f0d0e5.
`render/` = app/src/renut_engine/gpu/render. Logs = trabalho/diagnostico/logs-testeNN-*/logs.
Scratch tools: trabalho/diagnostico/luzes-t19/H3/ (hist.py: textures read before they are resolved in the same frame;
summ.sh: one draw-log frame in compact form; raw17.txt: test 17's draw log).
M = measured, G = inferred.

## 1. Verdict

**H3 as stated (the EDRAM wipe rule, or another skipped clear or resolve, causes the trails): refuted, about 90 %.**
**What is left of it: the trails come in bursts that line up with resolves of the 7e3 scene view that are "NOT carried".
renut then copies a 7e3 host image that lacks what the game wrote through the 8888 view since. That is stale content,
but the clear and wipe paths do not cause it. Confidence about 55 %; it cannot be proven without a draw log of such a frame.**

Evidence against the wipe and clear paths:
- E1 (M) The wipe rule never fires in the trail scene, and in tests 16-19 it never applies a wipe at all.
  Per test, "its EDRAM wipe was drawn over ... not applied" / "after a clear through another layout ... it reads that
  clear": t15 0/4 (1280x720 and 640x360 applied: the white cave); t16, t17, t18, t19 4/0. In test 19 the only 4 lines
  are at 04:59:47, all "resolve of 640x360", nine minutes before capture 171 (05:08:24). That is the 4x half-size
  view, and its resolve is drawn from the 1280x720 sample grid anyway ("drawn from the 1280x720 target of its sample
  grid", 4 lines in t15/t16/t19; draw.cpp:16013-16028, 17189-17200). Skipping that wipe therefore changes no pixel.
  The rule only removes the t15 cascade (lantern-white-t15.md steps 3-5).
- E2 (M) There is no scene clear that could be skipped. Test 17's draw log (100-170 s, 66 frames) has only these
  1280x720 colour clears: `clear flags F (colour 1 1 1 1) at BBCAB470` (8888, the light attenuation; 27x). Every
  other 1280x720 clear is depth or stencil only (flags 10/20/30). The 7e3 scene BBCAB2F0 is never cleared by
  colour: LP3 relies on its base pass covering the screen.
- E3 (M) No temporal feedback pass in LP3's chain: hist.py over the 66 logged frames finds only one texture read
  before it is resolved in the same frame (PS 40F14621 reads 44823DC0, 9 draws). Everything else (half-size
  translucency 44823B00, bloom 44823B80/BC0, DOF/blur 44823AC0, scene 44823E40) is cleared and rebuilt every frame.
  The 640x360/320x180 targets are cleared each frame (`clear flags F` BBCAB7F0, BBCABCF0, BBCAB5F0).
- E4 (M) Resolve skipping is not involved: "resolves of an unchanged source not done again (banjo_renut_resolve_skip):
  0 colour, 0 depth" in every 10 s window of test 19. clear_repeat is safe after a hand-over: SwapDepthImageLocked
  swaps `generation` (surfaces.cpp:1894-1900), so the repeat test (draw.cpp:15675) fails and the clear is sent.
- E5 (M) Colour hand-over "lost" (a handed resolve whose source changed, so the destination keeps its own older image;
  draw.cpp:16873-16878) runs at about 1 per frame in all gameplay of tests 17-19 (t19: 226-300 per 10 s, also in clean
  scenes). It does not single out the trail frames.

Evidence for the stale-view variant:
- E6 (M) The census line "resolve views (SyncColorViewLocked)" counts resolves through 3F (7e3) of EDRAM last bound as 06
  (8888), which are NOT carried (draw.cpp:16570-16583). It is 0 almost all the time and spikes in short bursts.
  Each test's only trail or "stamped copies" capture falls inside such a burst:
  t19: NOT = 97 / 25 / 20 in the windows ending 05:08:16 / :26 / :36; capture 171 (trails) at 05:08:24. Apart from
  this burst, test 19 has only 3 NOT, at 05:04:52.
  t18: NOT = 96 in the window ending 03:24:26; capture 153 (fire with stacked stamped copies) at 03:24:21. The first
  "not carried over" warning of test 18 is at 03:24:21.386.
  t17: NOT = 73 at 01:34:18; capture 146 (01:34:12) is a calm scene and shows no trail (inconclusive, no fire there).
  The pair in t17/t18/t19 is "view 3F (1280x720) of EDRAM last drawn as 06 (1280x720)".
- E7 (M) No host shader: draws are dropped before their targets are bound (draw.cpp:13603-13608): no `writes`, no
  `bound_serial`, no pixels. Test 19 drops 37,000-97,000 a 10 s from 05:05:52, including the 171 window. Captures
  164-170 also fall in heavy-drop windows and show no trails, so dropped draws alone are not enough.
  Dropped base-pass draws leave the never-cleared 7e3 scene (E2) holding the previous frame there. That is a second
  stale-content route (G).
- (G) The picture of 171 shows equal-spaced, equally bright copies of emissive and particle pixels (fire, lava),
  while the opaque character does not smear. That fits an image that keeps an older frame and gets additive layers
  on top, or a distortion or offset pass reading a wrong buffer. It does not fit a bloom gain problem.

The whitish haze: H3 does not explain it. Capture 161 (white bloom, 05:03:58) has no drops and no NOT-carried resolves
in its window.

## 2. Refute in one console run

Same build, with toml `banjo_renut_diag_draw_log_s = 99999` and the new key below (3 frames). Replay the lava fight
(05:08 of test 19) or the fire of test 18. **Refuted** if trails appear while the run logs no
"lp3_renut_diag_drawlog_on_stale" line and NOT carried stays 0 in that window. **Confirmed** if the burst's draw log
shows a 3F resolve whose 7e3 image misses 8888-view writes (or a clear through 8888) that the next passes depend on.
For the wipe part only, toml control `vivapinata_edram_clear_overlap = false`: expect no visible change, since no wipe
is applied today.

## 3. Instrumentation (default off; at most 4 bursts of N frames each)

render/draw.cpp, after `banjo_renut_diag_draw_log_every` (line 117-118):
```cpp
// lp3-nx (2026-11-26, test 19 trails; docs/diag/lights-t19-H3.md): a draw-log burst at a stale-view resolve.
REXCVAR_DEFINE_INT32(lp3_renut_diag_drawlog_on_stale, 0, "Banjo/Renut",
                     "Diagnostic: with banjo_renut_diag_draw_log_s above 0 (99999 opens the draw log's gates without "
                     "its timed window), log every draw of this many frames after a resolve through a view of EDRAM "
                     "last drawn as another format is NOT carried (SyncColorViewLocked); up to 4 bursts, 900 frames "
                     "apart (0 = off)");
```
render/draw.cpp, just before `bool DrawLogFrameLocked(uint64_t frame) {` (line 10262), and as the first lines inside it:
```cpp
// lp3-nx (2026-11-26, lp3_renut_diag_drawlog_on_stale): set by SyncColorViewLocked's NOT-carried branch.
uint64_t g_lp3_stale_drawlog_from = 0;
uint32_t g_lp3_stale_bursts = 0;
bool DrawLogFrameLocked(uint64_t frame) {
  static const int32_t stale_frames = REXCVAR_GET(lp3_renut_diag_drawlog_on_stale);
  if (stale_frames > 0 && g_lp3_stale_drawlog_from && frame >= g_lp3_stale_drawlog_from &&
      frame < g_lp3_stale_drawlog_from + uint64_t(stale_frames)) [[unlikely]]
    return true;
  static const int32_t at = REXCVAR_GET(banjo_renut_diag_draw_log_s);   // (existing code continues)
```
render/draw.cpp, SyncColorViewLocked, in the NOT-carried branch after `g_view_sync_pair.store(...)` (line 16572):
```cpp
    if (const int32_t burst = REXCVAR_GET(lp3_renut_diag_drawlog_on_stale); burst > 0) [[unlikely]] {
      const uint64_t frame = TextureFrameLocked();
      if (g_lp3_stale_bursts < 4 && (!g_lp3_stale_drawlog_from || frame >= g_lp3_stale_drawlog_from + 900)) {
        g_lp3_stale_drawlog_from = frame + 1;
        ++g_lp3_stale_bursts;
        RGPU_WARN("[renut] lp3_renut_diag_drawlog_on_stale: frame {}: resolve through view {:02X} ({}x{}, writes {}) of "
                  "EDRAM last bound as {:02X} ({}x{}, writes {}); draw log of frames {}-{}", frame,
                  surface->format_word & 0x3F, surface->width, surface->height, surface->writes,
                  latest->format_word & 0x3F, latest->width, latest->height, latest->writes, frame + 1,
                  frame + uint64_t(burst));
      }
    }
```
The identifiers were checked against the tree: REXCVAR_DEFINE_INT32 and REXCVAR_GET (lines 110, 10263),
TextureFrameLocked (textures.h:207), RGPU_WARN (log.h:16), HostSurface::format_word/width/height/writes. DrawLogFrameLocked
is at renut::gpu namespace scope. The fast-path and full-path gates (draw.cpp:11378 and 14663) open only with
banjo_renut_diag_draw_log_s > 0, so the run needs that key, as stated in the key's description.

## 4. Toml-only A/B (keys exist)

- `blur_renut_wipe_overwritten = false` (banjo_renut_tuning.cpp:775): expect the white cave frames of t15 back
  (NOT carried "36 over 06" about once a frame in the cave) and **no change in the trails**.
- `vivapinata_edram_clear_overlap = false` (ultimate.cpp:136): expect no visible change anywhere (no wipe is applied
  with the rule on). This is the clean control for the wipe part of H3.
- `banjo_deko3d_color_handover = false` (banjo_renut_tuning.cpp:428): removes the "lost" hand-overs (E5). Expect no
  change in the trails (some GPU cost). If the trails go away, E5 was wrong.
- `lp3_renut_clear_spares_7e3_alias = false`: not recommended. Its own text says the washed-out gameplay comes back.

## 5. If the stale-view variant holds

Shape of the fix (not written): when SyncColorViewLocked meets "3F over 06", carry the 8888 view's pixels into the 7e3
target as the console's EDRAM would hold them, as the existing 0x36 encode does: a decode of the 8888 bits as 7e3, or
at least a replay of the 8888-view clear that lp3_renut_clear_spares_7e3_alias spared when no 0x36 restore followed it.
Translating the missing shaders (the set in progress) removes the other stale route (E7) and the vanished floor.
It would explain the trails (171, t18's 153). It does not explain the white haze or bloom (161 has neither drops nor
NOT-carried resolves), the robot's light or the glow.
