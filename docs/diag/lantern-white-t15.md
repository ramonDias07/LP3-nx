# LP3 test 15: the white lantern scene (diagnosis, read-only)

Nothing built, run or edited. Code lines are HEAD 0dd0c4b3 (`render/` = app/src/renut_engine/gpu/render).
Logs = diagnostico/logs-teste15-2026-11-26/logs, cited as file:line. M = measured, G = inferred.
Scratch tools and the per-frame table: diagnostico/white-check/ (README.txt, classify-out.txt).

## Verdict (confidence about 90 %)

The white is **not** a light, reflection, bloom, NaN or a lost draw. It is the EDRAM-wipe emulation
(`vivapinata_edram_clear_overlap`, default on, in its non-exact form because `blur_renut_wipe_overwritten` is off)
replaying a stale light-attenuation clear (1,1,1,1) onto the scene's 2_10_10_10 view, inside the scene resolve
that feeds the post-process chain. It is the variant cave-white-t14b.md named last ("the same white 0x36 image also
results if the vivapinata wipe is applied to the scene's 0x36 view") and ranked as toml A/B number 1; it was not the
one the patch was built for.

Surfaces of this run: scene EDRAM views BBCAB2F0 (7e3, host 10), BBCAB370 (0x36, host 77), BBCAB470 (8888, host 20);
BBCA02F0 = a 640x360 4x view over the same EDRAM (the game's half-size scene, never drawn, only resolved);
scene texture 44823E40.

## The step where the frame becomes white

Frame 3259 (23:39:09.8; capture 124's picture was grabbed at 23:39:13.6, lp3_001.2.log:11527, between the
equally built frames 3349 and 3379):
- lp3_001.2.log:4419 `resolve colour at BBCA02F0 (640x360) -> 44823A80`
- lp3_001.2.log:4447 `resolve colour at BBCAB370 (1280x720) -> 44823E40`  <- white enters here
- :4449-4451 PS 8737CA74 samples 44823E40; :4475 the tonemap 4D44F6C8 samples 44823E40 (slot 0). No other scene
  resolve follows. Everything before it is right: base pass, lights and translucency are in the 7e3 image.
The 0x36 image holds 0x3FF in every channel (a clear to 1.0), which the game's shaders decode as the largest 7e3
value (about 31.9); the tonemap makes that pure 255 white (the same arithmetic as cave-white-t14b.md).

## Mechanism (M: every step is in the code; the log shows steps 2-4 happening)

1. A colour clear flags every target of another layout at the same EDRAM base as "wiped" (ClearTargets,
   draw.cpp:15682-15691; ColorEdramWipedLocked's non-exact path, surfaces.cpp:1227-1243: same base tile, tile count
   not above the clear's). The lantern's light-attenuation clear `clear flags F (colour 1 1 1 1)` of BBCAB470
   (lp3_001.2.log:3858) flags BBCA02F0 (16x45 tiles, like the 1280x720 views) with white.
2. The wipe is applied at the flagged target's next resolve if that target itself was not written since
   (draw.cpp:17027-17051). BBCA02F0 is never written, so its resolve calls `ClearTargets(BBCA02F0, white)`
   (17045). The half-size scene itself is unharmed: it is drawn from the 7e3 target of the sample grid
   (draw.cpp:17226-17229, 17260). On the console the game's restore (PS BC4654D7, :4016) and every draw after it
   rewrote that EDRAM long before: there is nothing left of the clear to read.
3. **Cascade:** that ClearTargets is treated as a new clear. It flags the three 1280x720 scene views as wiped with
   white (15682-15691 again, clearing surface = BBCA02F0, 720 tiles).
4. The next resolve through BBCAB370 finds the flag still valid, because the scene is drawn through the 7e3 view
   and BBCAB370's own `writes` did not change: `ClearTargets(BBCAB370, white)`. That binds the 0x36 target, clears
   it, spares the 7e3 alias (15736), then clears and binds the 8888 alias after it (15753). SyncColorViewLocked now
   sees the 8888 view bound last and no 7e3 bound after the 0x36 (16510): "view 36 over EDRAM last drawn as 06",
   NOT carried (16558). The resolve copies the white 0x36 image into 44823E40.
5. **Self-sustaining:** the clear of step 4 flags BBCA02F0 again (step 1), so the loop repeats every frame with the
   same colour, also in frames with no attenuation clear at all, until another colour wipes it. In this run the
   only 1280x720 colour clears in the whole draw log are the white attenuation clears.
6. Why most frames are right: when half-size translucency is on screen the game draws it (PS 5EEAA7F5 into
   640x360), composites it into the 7e3 view (PS F5FFDD9F) and resolves the scene **again**. That second resolve
   is not flagged, the 7e3 view is the last one bound, and the encode carries the real scene
   (frame 2779: lp3_001.3.log:2089 grid resolve, :2101 wiped resolve, :2125 F5FFDD9F, :2127 good resolve).
   Without that pass the wiped resolve is the last one: white. That is the "look at the floor / find an angle"
   behaviour: it depends on whether half-size translucency is in view, not on the lantern's light.

## Evidence

E1 (M) First occurrence, the cascade in one frame: lp3_001.6.log:22751-22756 (23:38:22.876-.939): first resolve
   of the 640x360 4x view; next frame "resolve of 640x360 after a clear through another layout ... reads that
   clear", "drawn from the 1280x720 target of its sample grid", "resolve of 1280x720 after a clear through another
   layout ... reads that clear", and the warning "view of format 36 ... last drawn as 06 ... not carried over".
   The same four lines again at 23:38:23.003 (:22758-22761); then the 4-line and 8-line caps end them.
E2 (M) The 10 s census "NOT carried (view 36 over 06)" equals the number of frames that resolve BBCA02F0, one a
   frame: 0 in every window before 23:38:22 (lp3_001.6.log:22750); 184, 197, 247, 298 in the four windows to
   23:39:02 (about 19 to 30 frames a second, the pass in every sampled frame; lp3_001.5.log:16287,
   lp3_001.3.log:19448); 128 and 162 in the two windows where the pass is in about half of the frames; 0 again
   from 23:40:52 (no such pass). So the wiped resolve happens in every frame that has the pass, with or without an
   attenuation clear in it (step 5).
E3 (M) All 90 sampled frames classified (classify-out.txt). Pattern "grid resolve, then one scene resolve" (white
   predicted): frames 3169-3439 (23:39:06.5-16.5), 3709-3739, 4069-4099, 4189-4219, 4399-4519, 4579, 4639.
   Pattern "second scene resolve after F5FFDD9F" or "no grid resolve" (picture predicted): all others.
   Captures, by the time the picture was really grabbed (the capture writes its log first, then takes the next
   Present: app/src/lp3_diag.h:217-222): 123 at 23:38:57.1 between good frames 2899/2929: picture. 124 at
   23:39:13.6 between white frames 3349/3379: white. 125 at 23:39:34.3 between good frames 3919/3949: picture.
   126 (23:39:45.3) and 127 (23:39:58.4) fall on a change of pattern between two samples: no information.
E4 (M) Frames 3229 (white pattern, no lantern block, lp3_001.2.log:1983/1995) and 3799 (lantern block with its six
   shadow passes and lights, no grid resolve, lp3_001.1.log:9252-10393, picture) show the lantern's lights are
   neither needed nor enough. The white began about 3 s before the L3+R3 press (frame 3169).
E5 (M) No dropped draw in the window (0 "dropped draw" lines; DRAWS NOT DRAWN first at 23:40:12). No 256x256
   target is drawn in any sampled frame, so the 1x strip rule against 0.75x neighbours plays no part here. The
   bloom, luminance and LUT passes are the same in white and good frames; they only read 44823E40 after step 4.
E6 (M) `lp3_renut_view_spared_7e3` could not fire: the mark is set only for a clear that arrives through a view
   other than 0x36 (draw.cpp:15764), and the replayed clear arrives through the 0x36 view itself; after a real
   attenuation clear the restore draws into the 0x36 view at once, which ends the mark.
Not measured: the colour of a replayed clear is not logged (its message is capped at 4 lines, spent at 23:38:23),
and no capture exists of frames 3169-3229. White there is inferred from steps 1-5.

## Other defects seen in the same frames (real, but not the white)

- (G) Six `clear flags 20` of BBCAB470 in a row with no draw between them (lp3_001.2.log:3858-4014), then the
  attenuation resolve: the shadow-projection draws of the lantern's six faces are missing. UE3 draws those
  frustums with DrawIndexedPrimitiveUP, the unhooked entry of gfx-images-t15.md. The lantern lights unshadowed.
- (G) PS 27295814 and A04ED5E6 build 44823B80/44823BC0 from the half-size scene and depth, and nothing samples
  them before they are overwritten: the pass that applies them is one of the lost 4-vertex quads.
Both should start drawing with commit 0dd0c4b3. Expect the picture and GPU cost of these scenes to change.

## Does the 823E2A98 hook (0dd0c4b3) fix the white by itself?

**No, not expected.** The cascade needs no lost draw: resolves are hooked already and their order stays. It
would only stop by accident if a newly drawn pass wrote through the 0x36 view between the two resolves, and then
the scene resolve would lose the translucency instead.

## Confirm or refute in one console run

Toml only, on the build already tested (no rebuild): `blur_renut_wipe_overwritten = true`
(banjo_renut_tuning.cpp:775; read at start). Alternative with the same expected result:
`vivapinata_edram_clear_overlap = false` (ultimate.cpp:136). Walk the same cave with the lantern.
- Confirmed: no white; the line "[renut] resolve of 640x360: its EDRAM wipe was drawn over through another view
  since; not applied" appears (up to 4); no "resolve of 1280x720 after a clear through another layout"; the census
  shows 0 NOT carried in the cave (now one a frame).
- Refuted: white frames remain while NOT carried is 0. Then keep the draw log on and send a white capture.
- Not applied: NOT carried still about one a frame (the key was not read).

## Patch recipe (cvar `lp3_renut_wipe_guard`, default on)

P1 render/draw.cpp, after the `lp3_renut_view_spared_7e3` definition (line 101):
```cpp
// lp3-nx (2026-11-26, the white lantern scene; docs/diag/lantern-white-t15.md): see the resolve's EDRAM wipe.
REXCVAR_DEFINE_BOOL(lp3_renut_wipe_guard, true, "Banjo/Renut",
                    "lp3-nx: an EDRAM wipe (vivapinata_edram_clear_overlap) is left out at the resolve when another "
                    "view over the same EDRAM was drawn or cleared after the clear that made it, and an applied wipe "
                    "wipes no other view. Lost Planet 3's white light-attenuation clear wiped the 640x360 4x view of "
                    "its scene; applied at that view's resolve it wiped the scene's own views in turn, and the scene "
                    "resolve read white. Off: as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
```
P2 render/draw.cpp, before `void ClearTargets(` (15580), inside the same namespace:
```cpp
bool g_lp3_applying_wipe = false;  // lp3-nx (lp3_renut_wipe_guard): this ClearTargets replays an earlier clear
```
   and line 15682, old `if (banjo::renut_gpu::EdramClearOverlapOn()) {`
   new `if (banjo::renut_gpu::EdramClearOverlapOn() && !g_lp3_applying_wipe) {`
P3 render/draw.cpp:17032-17038, old:
```cpp
    if (still && banjo::renut_gpu::WipeOverwrittenOn() && OverlapWrittenSinceLocked(surface, surface->blur_wiped_seq)) {
      still = false;
      static u32 logged = 0;
      if (LogLimited(logged, 4))
        RGPU_INFO("[renut] resolve of {}x{}: its EDRAM wipe was drawn over through another view since; not applied "
                  "(blur_renut_wipe_overwritten)", surface->width, surface->height);
    }
```
   new:
```cpp
    static const bool lp3_guard = REXCVAR_GET(lp3_renut_wipe_guard);
    if (still && (lp3_guard || banjo::renut_gpu::WipeOverwrittenOn()) &&
        OverlapWrittenSinceLocked(surface, surface->blur_wiped_seq)) {
      still = false;
      static u32 logged = 0;
      if (LogLimited(logged, 4))
        RGPU_INFO("[renut] resolve of {}x{}: its EDRAM wipe was drawn over through another view since; not applied "
                  "(lp3_renut_wipe_guard / blur_renut_wipe_overwritten)", surface->width, surface->height);
    }
```
P4 render/draw.cpp:17045-17046, around the existing call:
```cpp
      g_lp3_applying_wipe = lp3_guard;
      ClearTargets(wiped, 1, plume::RenderRect(0, 0, int32_t(surface->width), int32_t(surface->height)),
                   surface->edram_wiped_color, 0.0f, 0);
      g_lp3_applying_wipe = false;
```
Why both parts: P3 alone ends this case (draws stamp `write_seq` whatever the key: draw.cpp:12438, 14656; the
restore and the lights come after the clear, so OverlapWrittenSinceLocked, surfaces.cpp:1271, is true). P2/P4
remove the cascade for any wipe that does still apply. The exact tile spans of `blur_renut_wipe_overwritten`
(surfaces.cpp:1193) are not switched on. Side gain: three full-target clears a frame less in these scenes.
Expected in the log: the P3 line (4 at most), no "resolve of 1280x720 after a clear through another layout",
NOT carried 0 in the cave.

## The two earlier fixes (review M1 / M2)

- `lp3_renut_view_spared_7e3` (a9e1bfdb): **remove, or default off now.** It never fired (0 lines in test 15), the
  mechanism it was built for was not the cause in 14b or 15, and M2's stale-image risk stays. With the wipe guard
  nothing known needs it.
- `lp3_renut_clear_spares_7e3_alias` (4389172c): **keep, do not narrow in the same build.** It is still what keeps
  the washed-out fix working, and in this run it is what kept the 7e3 scene intact under the replayed clears, so the
  frames with a second resolve stayed right. The replayed clears arrive through the 0x36 view, once a frame in
  the cave: M1's narrowing (spare only when the clearing view is 8888) applied before the wipe guard is confirmed
  would let them clear the 7e3 scene and turn the good frames white too. After the guard is confirmed the
  narrowing is safe and is the right clean-up. (The "clear through format 36" line M1 quoted, here
  lp3_001.6.log:239 at 23:36:56.160, is the game's own clear in the first 3D frame, before the 640x360 4x view
  exists; it is the case the narrowing is meant for.)
