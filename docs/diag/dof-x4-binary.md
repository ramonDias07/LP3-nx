# LP3: DOF ×4 is a uam (nv50_ir) constant-folding bug (read-only, 2026-11-27)

Follows t25-box-white.md §4.2 and t24-light-fire.md §3.3. M = measured/compiled here, G = reasoning.

## 0. Verdict (proven)
The compiled binary of PS 3A34F86A69F1CAB5 computes **rgb = Σ·W·0.25** where the GLSL says **Σ·0.25·W·0.25**. Alpha
(W·0.25) is right. One ×0.25 on rgb is lost in nv50_ir's `ConstantFolding::tryCollapseChainedMULs`
(`app/thirdparty/uam/mesa-imported/codegen/nv50_ir_peephole.cpp:878-940`): it folds both power-of-two multiplies into
the same instruction's `postFactor` and the second fold **overwrites** the first (`= e`) instead of combining them.
Nothing at run time (spec constants, 925/927, trim, gamma, 7e3, resolve) is involved.

## 1. Run-time specialisation of this draw (M)
- `CreateGameShader` (banjo_renut_deko3d.cpp:577) passes the GLSL as-is (dkshSize 0); `Deko3DDevice::loadVariant`
  (plume_deko3d.cpp ~2758) inserts `#define SPIRV_CROSS_CONSTANT_ID_<id> <v>u` after `#version` only for ids the GLSL
  declares and whose value differs from the default. The DKSH cache key is FNV-1a of that full text.
- deko3d_variants.txt (logs-teste25) has six pipelines for 3A34; the draw's key (925 0, 901 FFF0) is
  `901=65520 929=0 904=1 909=1 913=1`. 929/904/913 are not in this GLSL, so the variant text is the base plus
  `901 65520u` and `909 1u` (early_fragment_tests).
- With 901 = FFF0, `& 15` = 0: no channel trimmed. 925 = 0: the bias/927 block is off. 924 = 0: no gamma. 990 = 0.
  No path in the text scales rgb differently from alpha.

## 2. Compile of the exact variant with the PC uam (M)
`out/deko3d_tools/uam-build/uam.exe` (uam 1.1.0, same patched tree), input SHA-1 06fb2723… (= pak),
`-s frag -r -t`; files in the session scratchpad (`dof/`). The base and the 901/909 variant give **identical** code.

TGSI keeps both multiplies (so the GLSL front end is fine):
```
727: MUL TEMP[631], TEMP[622], IMM[9].xxxx        ; _952 = _943 * 0.25
741: MUL TEMP[645].xyz, TEMP[631].xyzz, TEMP[644].xxxx   ; _985 = _952.rgb * W
746: MUL TEMP[647], TEMP[646], IMM[9].xxxx        ; _987 = (_985, W) * 0.25
762: MOV OUT[0], TEMP[647]
```
Maxwell code (decoded FMULs, qword index):
```
985-995  FADD ...             R2,R3,R4 = Σ rgb of the 4 taps (no multiply)
1022 FMUL.D4 R0, R2, R5       rgb = Σ·W·0.25
1023 FMUL.D4 R1, R3, R5
1025 FMUL.D4 R2, R4, R5
1026 FMUL    R3, R5, 0.25     a = W·0.25
```
So rgb/a = Σ = 4·mean, exactly the console's 4.00 (t24 §3.1, t25 §4.1).

Minimal repro (`repro2.frag`), 4 lines, same shape:
```glsl
vec4 r = a * vec4(0.25); float W = max(r.w - b.x, b.y);
o = vec4(r.xyz * vec3(W), W) * vec4(0.25);
```
gives `FMUL.D4 R0, a.x, W` (should be ×1/16); `UAM_IR_DEBUG=1` prints `mul x2^-2 ftz f32 %r57 %r40 %r56` with %r40 the
raw input. Marking the product `precise` (repro3) gives `FMUL a, 0.25` + `FMUL.D4 ·W`: correct.

## 3. Mechanism (G, from the code + the IR above)
Scalarised per channel: A `r = Σ * 0.25`, B `t = r * W`, C `u = t * 0.25`.
1. Folding A (`:919-938`, "b = mul a, imm; d = mul b, c"): r has one use, B → `B.postFactor = -2`, B reads Σ. Correct.
2. Folding C (`:887-915`, "c = mul a, b; d = mul c, imm"): t has one use, B is a MUL without immediate →
   `isPostMultiplySupported(f = 0.25)` → **`B.postFactor = -2` (`:910`), discarding B's existing -2**. C is removed.
   Correct would be -4, which is out of range (±3), so C must stay.
The same overwrite exists at `:934` (consumer already carrying a postFactor). `f` (`:885`) only includes mul2's own
postFactor, never mul1's / the consumer's. Alpha is not affected because W comes from a MAX, not a MUL.

## 4. Fix
`app/thirdparty/uam/mesa-imported/codegen/nv50_ir_peephole.cpp`:
- `:907` `isPostMultiplySupported(OP_MUL, f, e)` → `isPostMultiplySupported(OP_MUL, f * exp2f(mul1->postFactor), e)`
- `:933` `isPostMultiplySupported(OP_MUL, f, e)` → `isPostMultiplySupported(OP_MUL, f * exp2f(mul2->postFactor), e)`
(`e` then is the combined exponent; when it leaves ±3 the fold is skipped and the separate FMUL stays. The `f < 0`
neg checks are unchanged since exp2f > 0.) Mark it as a new patch in `app/thirdparty/uam/PATCHES.md`.

Required with it:
- Bump `kCacheTag` at `app/src/renut_engine/gpu/banjo_renut_deko3d.cpp:330` (`"uam110-sw8-bnx4"` → `"uam110-sw8-bnx5"`),
  or the DKSH cache (keyed by source text only) keeps serving the bad binaries.
- Rebuild the PC `out/deko3d_tools/uam-build/uam.exe` too (variant-cache tooling).
- Set `lp3_renut_diag_dof_blur_scale` back to 1: with the compiler fixed, 0.25 would give 1/16.
- This bug is general: any shader with `(x·2^k)·y·2^m` chains (k, m ≠ 0) loses a factor. Other "too bright / too
  dark by a power of two" reports may share it; a compile of glsl_opt before/after the fix, diffing DKSH, lists them.

Verify on the PC first: rebuild uam.exe, recompile `repro2.frag` and ps_3A34 → expect `FMUL R,R,0.25` before the
`FMUL.D4` (or an equivalent 1/16), then on the console rgb/a ÷ B00 = 1.00.

Interim without a compiler rebuild: `lp3_renut_diag_dof_blur_scale = 0.25` (exact for this shader only), or a GLSL
post-pass `precise` on `_985` (proven in repro3).

## 5. Applied and verified on the PC (2026-11-27, uncommitted)
- Patch 9 in `nv50_ir_peephole.cpp:907-910` and `:936-937`, recorded in `app/thirdparty/uam/PATCHES.md` (item 9);
  `kCacheTag` = `"uam110-sw8-bnx5"` (`banjo_renut_deko3d.cpp:331`). Other postFactor sites checked: `:577/:799`
  (expr, immediates), `:733`, `:1089`, `:1121-1125` (folds it into an immediate), `:1874` (no MAD fusion with one): no
  overwrite.
- PC uam rebuilt (`trabalho/scripts_dof/build_uam_p9.sh`, out/deko3d_tools/uam-build-p9; copied over uam-build/uam.exe,
  the old one kept as uam-build/uam-pre-p9.exe).
- repro2: `FMUL.D4 ·W` then `FMUL ·0.25` (1/16). repro3 (`precise`): byte-identical to the old uam. ps_3A34 variant
  901/909: `FMUL.D4 Σ·W` then `FMUL ·0.25` on rgb, `W·0.25` on alpha; DKSH differs from the old one.
- Sample of glsl_opt (every 10th file, 2190: 1993 ps, 197 vs): **0 DKSH changed**, 0 failures
  (diagnostico/uam-p9-compare/result.txt). The pattern is rare; 3A34 was not in the sample.
