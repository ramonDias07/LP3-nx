# Codegen audit: LP3 against LoS1-nx and sa2-nx (2026-11-29)

Read-only audit. LP3 = lp3-nx on renut_nx_ultimate_base 55a432d3 (port 263). Sources, newest state read on GitHub today:

- **sa2-nx** (ChanseyIsTheBest/sa2-nx): the origin of the pipeline. 1.0.4 (10-28, CPU round + PGO profile),
  1.0.6 (11-05, 2 MB memory blocks, "about 5 % better"), 1.0.7 (11-24, rebased on the ultimate base, the same base as LP3),
  1.0.8 (11-24). After LoS1 took it (11-01): frame_traffic.py fix 5b78e9b (11-19), pgo-inplace profile ce31295 (11-24),
  `-fipa-pta` on for LTO, hot lists 87 + 358 copies (11-20).
- **LoS1-nx** (FurryLilManChild/LoS1-nx): 0.5.1 (11-19) = disc swap only. **0.5.0 (11-03)** is the performance one, all
  of it taken from sa2-nx between 10-31 and 11-02 (commits 8553369, 31e91a8, 37d0806, 40c7887, 6048c4b):
  batch 1 options + one share_registers (0x824BF7BC) 14.0 -> 18.4 fps; pch_no_volatile + loop_barriers 18.4 -> 20.6
  (find_self_loops 0); batch 2 non_argument_as_local (keep 94) 20.6 -> 22.2; post-codegen round 2 measured -1 %, left
  off; PGO build options added, profile never recorded. Nothing performance-related after 11-03.
- **So sa2-nx is the newer reference for every item.** LoS1's +58 % is the jump from *no* optimised codegen at all to
  sa2's set; LP3 has had that set (and the base's whole post-codegen pipeline, far larger than LoS1's) since its first
  build.

## Table

| Item | Source (newest) | Gain there | In LP3? Evidence | How to apply | Expected value for LP3 |
|---|---|---|---|---|---|
| 19 generator options (cr/ctr/xer/reserved locals, skip_msr, dform split, fcti*, fp modeless, lookahead, copy pairs/forwarding, div, rotate, dcbt) | sa2 renut_config.toml | LoS1 batch 1 +31 % (with nv locals) | **Yes**, all on: app/renut_config.toml:12-31; boot log lp3_002.log:69 "optimised codegen (non-volatile locals, non-argument locals, fp mode lookahead, CPU rounds 1-3)" | - | 0 (done) |
| `fp_mode_lookahead_past_branch` | sa2 = **false** (sa2 renut_config.toml:31-34, cpu-rounds 10-12: 94,000 any-mode tests a frame to save 9 mode switches); LoS1 = false | sa2's choice, both forms exact | **Different**: LP3 = true (renut_config.toml:27, base/Katamari value) | A/B: set false, regenerate + post_codegen (~45 min), console A/B | Small, either sign; the only option that differs from sa2 |
| non_volatile_as_local | sa2 | (in batch 1) | **Yes**, renut_config.toml:41; keep v64-v127 | - | 0 (done) |
| share_registers marks (read_before_write.py) | sa2 overrides.toml:48 (1 mark, 0x82546D74); LoS1 1 mark | **correctness, not speed** (a marked function is slower) | **0 marks; audit never run** (docs/lp3-notes.md:92-93). Generator does NOT compute read-before-write: locals start at zero (`PPCRegister r31{};`, app/generated/renut_recomp.1.cpp:361), only SEH funclets are auto-marked (sdk/src/codegen/function_graph.cpp:1267) and config marks are read at phase_register.cpp:558 | This audit ran tools/read_before_write.py on the current (post-codegen) tree: 39,421 reports, 39,316 are REX_DEAD_SAVE/REX_DEAD_REC wrappers and ~90 macro forms (REX_FNEG/FABS, leaf locals) the tool does not parse. 15 real-looking: 3 handled (setjmp 832EFE70, fiber stub 8330FE20, capture 8330FE30, all hooked), 2 `subfe x,x` carry idioms (83236D58 r29; 8331A9A0 r31) = false. **11 candidates**: sub_824C3B80 (r26-r31, a split-tail shape), 82B0A5D0, 82B0AA20, 82B0B760, 8313BDF0 (cr0), 8331A9A0 (r27), 832960D0, 833D6C28, 8354E230, 8354EF40, 8354F258. Confirm on a raw codegen (before post_codegen) with `--why=sub_X`; mark the real ones `{ share_registers = true }` in overrides.toml | 0 fps; possible silent bugs (a value read as 0) fixed. Worth doing before release |
| non_argument_as_local + keep list | sa2 (keep 4); LoS1 (keep 94) | LoS1 +7 % | **Yes**: renut_config.toml:44-63, 115 entries from non_argument_audit.py (lp3-notes.md:90-92). (They are in renut_config.toml, not overrides.toml, hence the "0" count) | - | 0 (done) |
| elide_lr_stores | sa2 | (batch 1) | **Yes**, renut_config.toml:43; premise not audited for UE3 EH (lp3-notes.md:94-95) | audit, correctness only | 0 |
| Guest memory without volatile | sa2 pch_no_volatile.py | LoS1 +12 % (with barriers) | **Yes**: tools/post_codegen.py:124; app/generated/renut_pch.h:158-162 (`REX_GUEST_VOLATILE` empty, nothing defines it) | - | 0 (done) |
| Loop barriers | sa2 loop_barriers.py (+ marathon narrow form) | (with the above) | **Yes**: post_codegen.py:127; 27,699 barriers (lp3-notes.md:106); narrow form, BANJO_GEN_NARROW_LOOP_BARRIER ON (CMakeLists.txt:516, cache ON) | - | 0 (done) |
| Self-loop check (find_self_loops.py) | sa2 / LoS1 | safety check, 0 fps | Tool present (tools/find_self_loops.py) but **not in post_codegen.py or any build script; never run on an LP3 ELF** | `python tools/find_self_loops.py <lp3 elf>` after each build; any recompiled `b .` = a hoisted polling loop | 0 fps; catches hangs |
| Post-codegen round 2 / CPU rounds 1-3 | sa2 + base | LoS1 round 2 -1 % (off) | **Yes**, base pipeline (post_codegen.py:105-237: indirect_calls, direct_calls, guest_cas, ro_constants(_cfg), loop/leaf locals, inline_leaves, stack_forward, store_cards, ...) | - | 0 (done) |
| NV prologue saves elision (BANJO_GEN_NV_SAVES_ELIDE) + frame_traffic.py fix | sa2 5b78e9b (11-19) | not measured; still OFF in sa2 (not exact) | OFF (CMakeLists.txt:497); LP3's frame_traffic.py = base's, **without** sa2's fix | Leave off; if ever turned on, take sa2's frame_traffic.py first | ~0 |
| Hot localized copies + bulk list | sa2 (87 + 358), base step 22 | banjo: big per-function wins where copies swallow calls | **Empty**: app/src/cpu/hot/localized.txt, localized_bulk.txt 0 entries; lp3-notes.md:110 "localize_native 0 copies"; hot_layout 0; indirect_promotions.txt 0 | Console profile (stack sampling is off in rex_profile.log: "Stack sampling: disabled"), tools/switch_hot_bulk.py -> lists, regenerate | Medium on CPU threads; low on fps (see relevance) |
| PGO (in-place) + LTO + `-fipa-pta` | sa2 pgo-inplace ce31295, -fipa-pta ON (sa2 CMakeLists.txt:825) | Deadpool +10 % CPU-bound; SASRT game thread -4.1 % (docs/hand-and-machine-optimising-guide.md:113) | **No**: app/out/switch/CMakeCache.txt BANJO_PGO empty, BANJO_SWITCH_LTO OFF, BANJO_SWITCH_IPA_PTA OFF; no pgo/ or pgo-inplace/ | docs/building.md section 4: instrumented NRO, console session, tools/pgo_merge.py, `-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON -DBANJO_SWITCH_IPA_PTA=ON` | 5-10 % CPU; the largest CPU lever left |
| Code + guest window on 2 MB blocks | kameo/sa2 1.0.6 | sa2 "about 5 %" | **Yes**: lp3_002.log:60-61 (window on 2 MB boundary; "[code blocks] text 78204 KB and read-only data 137236 KB now on") | - | 0 (done) |
| Data/bss on 2 MB blocks (ports 373 / 387) | base 866b3dc8, be2267f9 (11-27) | ssasr-nx; not isolated | **No**: LP3 stops at port 263 (docs/ultimate-sync.md) | tools/ult_port_sync.py --range 55a432d3..b724b9f6 | Small (TLB) |
| Register passing in the copies (port 379), host50 batch, setter log (375), submit worker | base ports 372-384 (ssasr-nx) | ssasr console: submit worker "the one win", setter log a loss, draw runs / N18 nothing (base changelog port 389) | **No** (port 263) | same sync | Submit worker: render-thread side; register passing only matters once copies exist |

## Relevance for LP3 (logs-teste49b/logs/lp3_002.log and rex/rex_profile.log, 2026-11-29)

| Measure | Value |
|---|---|
| fps (10 s windows, gameplay) | 28-30, cap 30 |
| GPU per frame | 26.5-30.0 ms (lp3_002.log:173 and the following windows) |
| Render thread busy | 8.4-11.5 ms a frame |
| Main XThread (game thread), windows with CPU total >= 180 % | mean 66 %, max 88 % (27 windows) |
| Other guest threads | XThread3E3FFF40 57 %, XThread3E23A360 33 %, XMA 15 %, AK EventManager 15 % |
| CPU clock in those windows | 1428-1785 MHz (boost), not stock 1020 |
| Dips (17.7-23 fps windows) | main thread 61-91 %, with Bink / loading threads busy: hitches, not steady CPU load |
| Limiter waits | the game thread waits ~730 ms a second in the limiter in 30 fps windows |

LoS1 was CPU-bound (main thread 98 % at stock clocks) with no optimised codegen at all; LP3 is GPU-bound (26-30 ms
GPU against a 33.3 ms frame) with the game thread at ~2/3 and the whole sa2 set already in. More codegen work will
lower CPU load and maybe soften the dips, but it will not lift the steady fps while the GPU sits at 26-30 ms. Order
by value for LP3: (1) share_registers audit (correctness), (2) PGO + LTO + ipa-pta (CPU 5-10 %, mostly dips and the
render thread), (3) fp_mode_lookahead_past_branch A/B, (4) base ports 264-393 sync, (5) hot copies after a sampled
console profile.
