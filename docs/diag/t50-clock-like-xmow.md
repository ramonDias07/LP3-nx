# t50: LP3 clock options made identical to XMOW (2026-11-29)

Reference: `X-Men Origins Wolverine\trabalho\xmow-g2\src` (X = that folder). `xmow_cpu_clock.cpp.pre0135e` is the 0.1.35d
file (CPU only); `xmow_cpu_clock.cpp` is 0.1.35e (the same CPU code + GPU ceiling, tested in XMOW test 62). The
user-approved additions on top of XMOW: the GPU BOOST list OFF / UP TO 614 / UP TO 768 (XMOW also has 921), and
ON / OFF in English for every boolean row.

Where the brief and the XMOW code disagreed, the code was followed. One exception, flagged: the CPU BOOST default.
XMOW's code default is `xmow_cpu_mhz = 0` (OFF, xmow_cpu_clock.cpp:28). The user's tested XMOW config sets 1785, and the
coordinator asked for "ON as in XMOW". LP3 uses 1785. The key keeps its t49 name, so the user's saved OFF still applies.

| # | XMOW item | XMOW file:line | LP3 t49 | LP3 t50 |
|---|---|---|---|---|
| 1 | OFFICIAL GPU BOOST row (apm 460.8, handheld only, live) | xmow_gpu_boost.cpp:18 (default false), gow2_menu.cpp:674-675, 735-737; tabelas.h:339 | "FACTORY BOOST (GPU 460.8 + RAM 1600)", toggled from the clock worker with RexSwitchApmSetFactory (apm config swap, no restore path) | "OFFICIAL GPU BOOST", key `lp3_factory_boost` (default ON = the user's XMOW config), ProbeFactory every 30 Swaps = xmow_gpu_boost Sondear/Aplicar: apply/restore on a detached pthread, docked = off, undocked = back |
| 2 | BOOST WITH RAM 1600 row (default true, live) | xmow_gpu_boost.cpp:23, 86, 114-122; tabelas.h:342 | none (the label named RAM 1600, but Apply never allowed it: 0x92220008 = EMC 1331 was taken) | new `lp3_factory_ram1600` (default ON); RexSwitchApmAllowRam1600 before every apply (and at boot); a change while on = restore, then re-apply on the next cycle |
| 3 | apm: RAM 1600 tried first, restore of the saved original | sdk-g2 switch_apm.cpp:257-288, 361-397 | Apply in table order only; no Restore | same ordering + save_original; new RexSwitchApmRestore / RexSwitchApmActive (sdk switch_apm.cpp) |
| 4 | "fallback clkrst RAM 1600" | does not exist in XMOW: RAM 1600 only comes from the apm config 0x92220007; nothing sets EMC by clkrst | GPU boost also set EMC 1600 by clkrst (Raise(s.emc)) and read EMC every tick | removed: the boost never touches EMC |
| 5 | CPU BOOST row values | tabelas.h:59-60 (OFF, UP TO 1224/1428/1581/1785) | same list, default 1785 | same list and labels, default 1785 (see note above); help = kAyudaCpuMhz (tabelas.h:62-65) + "APPLIES LIVE." |
| 6 | GPU BOOST row | xmow_cpu_clock.cpp:35 (default 614), tabelas.h:66-71 (0/614/768/921) | OFF/614/768, default 614, GPU + EMC raised together | OFF/614/768, default 614, XMOW's TickGpu (GPU only), XMOW help without 921 |
| 7 | Demand rule | xmow_cpu_clock.cpp:75-81, 623-641 (EMA alpha 0.2 of the Swap interval, sample capped 250 ms, need = avg > 36.67 ms) | same + an extra "gap > 2 s resets the average" | exactly XMOW's (gap reset removed); fed every Swap from banjo_renut_tuning.cpp |
| 8 | Boost start / stop | 0.1.35d pre0135e:257-271, 244-256; 0.1.35e:296-338 | one boost state for GPU + EMC + CPU, 2 s retry | per clock: need >= 0.25 s -> boost from the CURRENT clock (stock or HorizonOC's), nothing at or above the ceiling; >= 2 s; off 3 s after the need ends, base set back |
| 9 | Routing CPU vs GPU | xmow_cpu_clock.cpp:510-537 (GPU busy >= 85 %, no measure = both) | GPU busy / frame >= 0.80 = GPU, CPU added < 0.60 | XMOW's, busy % from lp3::bench::FrameTotals gpu_ns over 0.5 s windows |
| 10 | Re-set cadence while boosting | 0.1.35d pre0135e:48 and 325; 0.1.35e:62 and 571: `kTickBoostNs = 100000000u` = **0.1 s**; 0.25 s while a ceiling is on and idle; 1 s otherwise | 0.25 s always | 0.1 s / 0.25 s / 1 s, as XMOW |
| 11 | Fight with HorizonOC | 0.1.35d pre0135e:292-309: rate back at the base (or after a dock change / resume) = set again at once (counted as a re-set); any OTHER value 3 times in 30 s = paused until the row changes (it keeps the tool's clock) | "CPU left at 1428 (not ours any more)" = gave up on release, and a fixed re-set loop | XMOW's: the boost wins against HorizonOC rewriting its 1428 base; pause only for a third value; "boost off" sets the base (1428) back |
| 12 | Restore | 0.1.35e:279-292 (row set to 0), 313-322 (boost off), 595-611 (exit; OnShutdown gow2_app.h:134 + atexit) | EndBoost only if the clock still read the ceiling | XMOW's: base set back unconditionally unless paused; Shutdown() from OnShutdown + atexit |
| 13 | clkrst session handling | 0.1.35e:179-220: initialize / open / call / close / exit per call, CPU + GPU read (2 sessions), one read per tick (Lecturas) | 3 sessions per read (CPU, GPU, EMC) 4x a second, + EMC sets | RexSwitchClkRead(.., nullptr) = 2 sessions, once per tick at most |
| 14 | Profiler's sessions | sdk-g2 switch_perf.cpp:759-812 (0.1.34e: per-report open/close; fix for test 41 pcv fatal 2011-0102) | **3 clkrst + 2 ts sessions kept open for good** (sdk switch_perf.cpp) | XMOW 0.1.34e fix ported |
| 15 | Worker thread | 0.1.35e:580-593 pthread_create + pthread_detach (result ignored) | std::thread kept forever (detach throws ENOSYS) | pthread_create + pthread_detach as XMOW (non-Switch: std::thread) |
| 16 | Menu state | gow2_menu.cpp:676-686 "(ACTIVE)", "(PAUSED: ANOTHER TOOL)" | none | same suffixes on the CPU BOOST / GPU BOOST values |
| 17 | Live marking | gow2_menu.cpp:19-22: only (R) rows say restart | the "* Must restart" note shown on the whole Settings tab | the note only while a * row is selected; the four rows restart = false, help ends "APPLIES LIVE." |
| 18 | Save | quick menu SAVE writes kQuickCvars (tabelas.h:513-521) incl. xmow_cpu_mhz / xmow_gpu_boost_teto | saved by the LP3 menu like any row | unchanged (same keys; lp3_factory_ram1600 added) |
| 19 | Logs | boost on/off at WARN ("boost on (avg X ms) -> CPU N MHz", "boost off after X s (CPU -> B MHz)", GPU likewise), 60 s summary at WARN, re-set lines INFO max 1 per 5 s, pause WARN | 10 s summary, own lines | XMOW's lines with the "[LP3 clock]" / "[LP3 gpu boost]" tags, English, WARN for the boost lines; the base MHz added to "boost on" |

## Most likely cause of the t49 console hang
The whole console froze (not just the game). It happened while the CPU boost fought HorizonOC (10-21 re-sets per boost,
3 clkrst sessions opened and closed 4x a second), on top of the SDK profiler's 3 clkrst + 2 ts sessions that stayed open
for the whole run. That is the setup of XMOW's test 41 pcv fatal (2011-0102, out of session memory, with ptm and sys-clk
going down after it). XMOW fixed it in 0.1.34e. The LP3 SDK never got that fix. pcv's session pool is shared with
HorizonOC, so running out of sessions in pcv takes the system services down with it. A hard freeze fits that better
than a game crash. t50 brings LP3 to XMOW's numbers: no session kept open, 2 sessions per read, no EMC.
