# LP3 test 14b: white cave (diagnosis, read-only)

Log = logs-teste14b-2026-11-25/logs/lp3_001.log (cited by timestamp). Session start 21:25:51, first draw ~21:25:55
(menu drawlog with draw_log_s 15 began 21:26:10).

## Frame facts
- captura_116 and captura_117 are both pure white (every 8th pixel = 255,255,255; measured from the BMPs). There is no
  black frame: the black 8th tile of folha.png is captura_118, a truncated BMP (610,614 of 2,764,854 bytes; the part
  that exists is white too). So there is only one symptom to explain: white.
- Pure 255 white is not the test-10/11 haze. A 7e3 view holding 1.0 encodes to grey 96/255 (washed-t11.md). A 0x36
  (R10G10B10A2) image cleared to 1.0 holds 0x3FF per channel, which the game decodes as 7e3 max (about 31.9), and the
  tonemap turns that into pure white. So the scene texture most likely comes from the **0x36 view's own image after a
  white clear**, not from the 7e3 image.

## Census, 10 s windows (good cave 21:28:15, white 21:28:25 / 21:28:35, white 21:28:45 / 21:28:55)
| window end | DRAWS NOT DRAWN (no host shader) | SyncColorView: 7e3 encoded / preferred / NOT carried | colour hand-over lost |
|---|---|---|---|
| 21:27:55 (outdoors, ok) | 0 | 229 / 8 / 96 | 0 |
| 21:28:15 (cave, ok, cap 115) | 4 | 325 / 20 / 127 | 0 |
| 21:28:25 | 163 | 224 / 0 / 112 | 0 |
| 21:28:35 (cap 116) | 394 | 453 / 15 / 204 | 0 |
| 21:28:45 (cap 117) | 1510 | 383 / 0 / 233 | 0 |
| 21:28:55 | 3655 | 503 / 0 / 236 | 0 |
- Shaders missing from the cache, captured at: PS 7385330C (21:28:08, cave entrance, 188 bytes), 761017F5 (21:28:17.4),
  A46E23D8 (21:28:17.9), 5887A81F (21:28:37), 24CC0293 / 9C81D2F5 / 07AE1298 / FA748389 / 2798DBD4 + VS 4C857794
  (21:28:42.6-42.8), 12C12D4C (21:28:51). Their draws return before the targets are bound (draw.cpp:13581-13582), so
  they leave neither pixels nor a `bound_serial`. They are also absent from the drawlog (DrawLog runs later, draw.cpp:10273).
- The game's scene restore, PS BC4654D7429A2FF0 (0x36 view, fmt 77, test-13 frame 1591 draw 93), is **absent from the GPU
  profile** in the 21:27:53 through 21:28:35 blocks and present (1.3-2.0 a frame) from 21:28:45. The 7e3 lights of the
  attenuation path in test 13 (85C039F4, 408CAAFD, F724B014) never appear in 14b.
- The EDRAM wipe fired in gameplay: 21:27:46.218 "[renut] resolve of 1280x720 after a clear through another layout over
  its EDRAM: it reads that clear" (and 640x360), in the same frames as "Resolve through a view of format 36 ... of EDRAM
  last drawn as 06: its pixels are not carried over" (21:27:46.218 to .694, one a frame). Both messages are capped at 4 or 8
  lines, so how often they fire later is unknown.
- Hand-over: every window has "0 lost", "drawn after all (0 from a taken image)". Depth hand-over also 0 lost.
- New in the cave at 21:28:36.97: "[formats] first resolve destination of guest format 54 (2_10_10_10_AS_16_16_16_16):
  host format 10, 1280x720". This is a 0x36 texture resolved from an RGBA16F (7e3) target. It arrives after the white
  begins; secondary.

## Mechanism (ranked #1, consistent with every observation; needs one drawlog to confirm)
Test-13 gameplay frame 1591 (the attenuation path): scene into 7e3 BBCAB2F0, then a resolve through 0x36 BBCAB370 to the
scene texture. Then `clear F colour 1,1,1,1` of BBCA0270 (8888), shadow depth, attenuation resolve BBCA0270 to 44823DC0,
**restore BC4654D7 into BBCAB370**, then lights into 7e3, translucency, and the scene resolve through BBCAB370 again.
1. The white clear of the 8888 view clears its 0x36 alias to white and **binds it** (ClearTargets alias loop
   draw.cpp:15729-15743; BindTargets stamps `bound_serial`, draw.cpp:2585-2590). The 7e3 alias is spared
   (draw.cpp:15721, commit 4389172c) and keeps the scene. From here, 0x36 = white and 7e3 = scene.
2. Normally the restore rewrites 0x36. Even without it, any 7e3 draw before the next resolve makes SyncColorViewLocked
   encode the 7e3 (draw.cpp:16488-16509, "preferred"), and the picture is correct.
3. In the cave the restore is not drawn. The most likely cause is that the cave's variant uses one of the shaders missing
   from the cache: the drops start at 21:28:08 and rise with the white, and BC4654D7 is missing from the profile exactly
   then. Two other possibilities: the light's 7e3 draws are themselves dropped, or the light is culled after its
   attenuation. When no 7e3 draw lands between the white clear and the scene resolve, SyncColorViewLocked finds either
   nothing newer ("no other format drawn since") or only the 8888 ("NOT carried", draw.cpp:16515-16526). It then
   resolves the **0x36 image, which is white** (partial white = the clear or scissor rect, then the whole screen).
4. Angle dependence: at some angles a translucent, particle or uncached light draw lands in 7e3 after the clear. Then
   step 2 applies and the image comes back, while the slightest movement removes it again. Outdoors the attenuation path
   with a missing restore does not occur.
The same white 0x36 image also results if the vivapinata wipe (draw.cpp:16987-17011, with `blur_renut_wipe_overwritten`
off) is applied to the scene's 0x36 view: its ClearTargets binds the 0x36 newest and spares the 7e3 in the same way.

Hypotheses (b) hand-over and (c) skipped resolve: no evidence ("0 lost", "0 from a taken image"). Alias clears
materialise the hand-over through BindTargets (draw.cpp:2513-2516). Hypothesis (d): `banjo_gpu_skip_dead_draws` and
`banjo_gpu_proof_depth_only` are Mass Effect native-renderer keys (app/src/me/..., not renut). The inert skips
(5242/5385/7206/8288/8871) and depth-only counts do not follow the symptom. Low.

## Toml-only A/B (one key per run; ranked)
1. `blur_renut_wipe_overwritten = true` (default false, banjo_renut_tuning.cpp:775). Rules out or confirms the wipe
   variant. The stronger form is `vivapinata_edram_clear_overlap = false` (default true, ultimate.cpp:136).
2. `banjo_deko3d_color_handover = false` (default true, banjo_renut_tuning.cpp:428). Rules out (b); costs fps.
3. `sasrt_gpu_skip_inert_draws = false` (default true, sasrt_gpu_round.cpp:11). Rules out (d).
4. `banjo_renut_diag_show_texture = "44813E40"` (present.cpp:49). Shows the raw scene texture. This run's address is
   44813E40 (menu drawlog, and "made again" at 21:28:24.878); test 13 used 44823E40. A uniform 255 white confirms the
   0x36-own-image path; grey 96 would mean the 7e3 holds 1.0. It replaces the frame, so use it alone.
Not useful: `lp3_renut_clear_spares_7e3_alias = false` (the 0x36 image is white either way; it only turns the
"image back" angles into haze), and `lp3_renut_view_prefer_7e3` (0 "preferred" in the white windows).
**Fix without code:** the next build with the 12 captured shaders (diagnostico/.../shader_capture). If the white goes
away, the cause is a restore or light variant dropped for a missing host shader.

## Diagnostic toml (cave about 135-180 s after the first draw)
    banjo_renut_diag_draw_log_s = 130
    banjo_renut_diag_draw_log_until_s = 200
    banjo_renut_diag_draw_log_every = 20
    banjo_renut_diag_resolve_trace = true
Press L3+R3 while the screen is white: log_recente's 2000 lines hold about 2 drawlog frames. What to look for in the
white frame: `clear flags F (colour 1.000 1.000 1.000 ...) colour at BBCA0270`, then **no** draw with
`fmt 77 ... colour at BBCAB370` (restore) and no `fmt 10 ... colour at BBCAB2F0` before `resolve colour at BBCAB370 ->
texture 44813E40`. The [trace] "targets" lines show the alias-clear bind of BBCAB370 after BBCA0270. Dropped draws are
invisible in the drawlog; see diagnostic patch D.

## Patch recipe (fix, behind lp3_renut_view_spared_7e3, default on)
P1 surfaces.h:78, after `uint64_t synced_writes = 0;` add:
    // lp3-nx (2026-11-25, the white cave): 'writes' as left by a colour clear through the 8888 view that spared this
    // target's 7e3 alias (lp3_renut_clear_spares_7e3_alias); while equal, the image holds only that clear.
    uint64_t lp3_spared_writes = UINT64_MAX;
P2 draw.cpp:98 (after lp3_renut_view_prefer_7e3) add:
    REXCVAR_DEFINE_BOOL(lp3_renut_view_spared_7e3, true, "Banjo/Renut",
                        "lp3-nx: a resolve through the 2_10_10_10 view whose image holds only a clear through the 8888 "
                        "view that left the 7e3 view as it was carries the 7e3 view's pixels (Lost Planet 3's cave: the "
                        "light-attenuation white clear resolved as the scene, the frame white). Off: that image, as before");
P3 draw.cpp ClearTargets. Before `for (HostSurface *alias : aliases) {` (15716) add
    `bool spared_7e3 = false; static std::vector<HostSurface *> cleared; cleared.clear();`.
    In the 7e3 branch (15721), before `continue;`, add `spared_7e3 = true;`.
    After `cmd->clearColor(0, clear_color, &alias_host, 1);` (15743) add `cleared.push_back(alias);`.
    After the loop's closing brace (15746) add:
    if (spared_7e3 && t.color_count && (t.colors[0]->format_word & 0x3F) != 0x36) {  // through the 8888 view only
      for (HostSurface *a : cleared)
        a->lp3_spared_writes = a->writes;
    }
P4 draw.cpp SyncColorViewLocked. Replace lines 16497-16509 (from `if (!latest) {` through the prefer block's closing brace) with:
    bool preferred = false;
    // lp3-nx (2026-11-25, the white cave): this view holds only a clear that spared the 7e3 view, and no 7e3 draw came
    // since (the game's restore not drawn): the scene is in the 7e3 view (lp3_renut_view_spared_7e3).
    bool spared = false;
    if (!latest_fp10 && (surface->format_word & 0x3F) == kFormat2_10_10_10_As_16 &&
        surface->lp3_spared_writes == surface->writes && REXCVAR_GET(lp3_renut_view_spared_7e3)) {
      for (HostSurface *alias : aliases)
        if ((alias->format_word & 0x3F) == kFormat2_10_10_10_Float_Edram &&
            alias->samples == plume::RenderSampleCount::COUNT_1 &&
            (!latest_fp10 || alias->bound_serial > latest_fp10->bound_serial))
          latest_fp10 = alias;
      if (latest_fp10) {
        latest = latest_fp10;
        spared = preferred = true;
        static uint32_t logged = 0;
        if (LogLimited(logged, 8))
          RGPU_INFO("[renut] resolve through the 2_10_10_10 view ({}x{}) holding only a clear that spared its 7e3 view: "
                    "the 7e3 view's pixels carried (lp3_renut_view_spared_7e3)", surface->width, surface->height);
      }
    }
    if (!latest) {
      g_view_sync[0].fetch_add(1, std::memory_order_relaxed);
      return;
    }
    if (latest != latest_fp10 && latest_fp10 && (surface->format_word & 0x3F) == kFormat2_10_10_10_As_16 &&
        REXCVAR_GET(lp3_renut_view_prefer_7e3)) {
      latest = latest_fp10;
      preferred = true;
    }
    and in the next line (old 16510) change `if (surface->synced_view == latest && ...` to
    `if (!spared && surface->synced_view == latest && ...`. The clear bumped only the surface's own writes, so "in sync"
    would lie. The encode's `++surface->writes` (16586) ends the state. The hits are counted under "7e3 preferred" in the
    10 s census.
Expected: the white cave line appears (8 times at most) and the image stays, with or without the missing shaders.
A clear through the 0x36 view itself is not marked (P3), so that clear is still resolved as it is.

## Diagnostic patch D (optional, with P1-P4)
draw.cpp:13581: before `return false;` log dropped draws in the drawlog's frames:
    if (DrawLogFrameLocked(TextureFrameLocked()))
      RGPU_INFO("[drawlog] dropped draw (no host shader): vs {:016X} ps {:016X}", vs->hash, ps ? ps->hash : 0);
(DrawLogFrameLocked: declared at draw.cpp:4238, defined at 10242. Its clock starts at its first call, and calling it
again in the same frame gives the same answer.)
