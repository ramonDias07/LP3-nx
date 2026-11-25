# LP3 test 9 diagnosis (in progress)

## Facts from test 9 log
- Census: 7e3 carry runs (menu 354-706 encoded / 10 s, gameplay ~240-380), so #1 (0x36 view empty) is fixed and not sufficient.
- Captures 038/039: gameplay frame uniform black except Scaleform text; the button glyph missing.
- Textures created in the whole run, by guest format ([formats] first texture lines, render/textures.cpp:787-797): only
  2 (k_8, 1280x720 Bink plane), 6 (16x16x16 stacked), 18 (DXT1, first 128x128), 20 (DXT4_5, first 64x64).
- A fully black lit scene (no fog, no sky, no specular) fits "every cooked texture samples 0" better than a lighting fault.
- New lead: census "last pair: view 06 (1280x720) over EDRAM last drawn as 36" = the final 8888 view resolved/drawn after the
  fmt-54 (0x36) view was drawn over the same EDRAM. SyncColorViewLocked runs at resolves only; a DRAW into the 8888 view
  (Scaleform UI blended over the scene) never receives the pixels another format's host target holds for the same EDRAM.
  Candidate toml keys already in the build: banjo_renut_edram_carry (draw.cpp:478), blur_renut_edram_inherit (port 76, off).

## Findings (final)

### What the logs prove
- Everything that shows is k_8 (fmt 2) data written by guest code each frame: the Bink planes (first texture fmt 2 1280x720 at
  02:41:07.957, right after the first .bik opened) and the Scaleform glyph cache. Everything missing would come from cooked
  package textures: only DXT1 (18, host 55) and DXT4_5 (20, host 61) exist besides 8888 16x16 (log lines 198, 268, 209).
- The cards prove nearly every texture unchanged: "textures: 21627 checks proven, 13 hashed" / "24126 proven, 4 hashed" per 10 s.
  Memory: 479 textures 84 MB, 14 of them resolve targets 28 MB, so ~56 MB of cooked textures were created (not missing ones).
- No log line names a cooked texture address (only 44823E40 scene, 44823D00 fmt 6). The batch census that would
  (NoteUpload, banjo_renut_tuning.cpp:2957) is compiled out on Switch (host_batch.h:101-103, RENUT_DIAG_CENSUS_OFF).
- 06-over-36 "NOT carried" is 0 in most windows (1, 7, 74, 0, 0, 18, 0 per 10 s): it cannot make every frame black.

### Store cards: file reads are covered, mostly
- Guest file reads into a PHYSICAL heap mark the cards: XFile read -> PhysicalHeap::TriggerCallbacks (sdk/src/system/xfile.cpp:172-176)
  -> MarkStoreCards (sdk/src/system/xmemory.cpp:2518-2520). CRT memcpy/memset hooks mark too (sdk/src/kernel/crt/memory.cpp:34-96).
- NOT marked: a read into a virtual-heap buffer (xfile.cpp:155-158: buffer_physical_heap null, no TriggerCallbacks) -- harmless
  only if the game then copies with guest code; and any host writer outside these (DMA-like helpers, XMA, decompression natives).
- Tiled textures are checked by SampleHash (ends + probes) through CheckedHash (render/textures.cpp:396-433), skipped entirely
  while the cards are clean; the zero-level recheck (textures.cpp:2213-2240) caught 1-2 textures, 0 re-uploads.

### Ranking
1. (A) Cooked DXT textures sample zero (transparent black). Fits icons missing (alpha 0), menu background missing, and
   black materials. Two sub-cases the logs cannot split:
   A1 data arrives after the first upload through a writer the cards miss -> never re-uploaded;
   A2 the DXT upload/convert path writes zeros or the wrong place (shared code that works in Deadpool, so less likely).
2. (B) The 3D scene itself (44823E40) is fine and the composite/exposure chain (#3) multiplies it to black. A uniform black
   frame (no sky, no emissive, no fog) fits a final multiply by 0 better than texture loss alone.
3. (C) 06-over-36 carry gap: intermittent, secondary.
4. (D) #2 partial 7e3 resolves as unorm: secondary.

### Cheapest decisive test (toml only, all keys exist in build 03711752)
banjo_renut_diag_show_texture = "44823E40"
banjo_renut_store_cards_verify = true
banjo_renut_diag_resolve_trace = true
- show_texture (backend/present.cpp:49, 571-589) replaces the frame by the scene texture: content -> (B) composite;
  black -> the scene pass itself (textures or lighting).
- store_cards_verify (banjo_renut_tuning.cpp:518; latched at 2791, no platform guard) hashes every proven texture and logs
  "[cards] texture XXXXXXXX ... changed under clean cards" (textures.cpp:412-421), up to 32, with addresses. Warnings plus icons
  coming back = A1 confirmed and the logged addresses are the textures. Its cost: every check hashed (slower, fine for a test).
- resolve_trace names every resolve header ([trace] lines) for further show_texture choices.
Second run if all of that is negative (Deadpool's cc060d4a "prevent black textures" set):
blur_renut_texture_pool = false
banjo_renut_dynamic_texture_rows = false
banjo_renut_stream_redeem = false
banjo_renut_keep_unused_targets = false

### Minimal instrumentation (if addresses of cooked textures are needed)
render/textures.cpp, end of Upload() just before its `return true;` (after the zero-level block, ~line 762); sample_pages
were filled by the CheckedHash that every caller runs right before Upload:
  if (const u32 f = u32(fetch.Format()); (f == 18 || f == 19 || f == 20) && !t.gpu_written) {
    static u32 logged = 0;
    if (logged < 48) {
      ++logged;
      const u32 size = t.sample_pages[0] ? std::min<u32>(t.sample_sizes[0], 65536u) : 0;
      const u8 *p = size ? GuestPhysicalPtr<const u8>(t.sample_pages[0] << 12) : nullptr;
      u32 nonzero = 0;
      for (u32 i = 0; i < size; ++i) nonzero += p[i] != 0;
      RGPU_INFO("[lp3 tex] upload {:08X}: guest format {} {}x{} tiled {} endian {} data page {:08X}, {} of the first {} bytes "
                "nonzero, host format {}", t.guest_va, f, t.width, t.height, fetch.Tiled(), fetch.Endian(),
                t.sample_pages[0] << 12, nonzero, size, int(t.info.host));
    }
  }
Read: nonzero 0 on most -> data not there at upload (A1); nonzero high -> data present, so show_texture one of those
addresses: black -> A2 upload/convert; content -> textures fine, look at (B).
