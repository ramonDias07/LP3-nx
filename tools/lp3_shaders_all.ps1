# lp3-nx (2026-11-26): every extracted shader of the game (diagnostico\shaders-extraidos, 81 969) plus the run-time
# dump, translated for the Switch into folders of their own, so the NRO's build (out\renut_shader_dump,
# out\deko3d_shaders, app\out\renut_switch) is not touched.
# In batches (the first run, all at once, was killed for low memory while XenosRecomp compressed 80k shaders):
# out\renut_shader_dump_all -> out\shaders_all_batches\bNN\{dump,early_alpha_hlsl,spirv,glsl,glsl_opt}, each batch
# marked done.txt when its glsl_opt is complete, so a new run resumes at the first unfinished batch. At the end the
# batches are merged into out\deko3d_shaders_all\{spirv,glsl_opt}. One queue task:
#   fila.ps1 -Nome "Lost Planet 3: shaders todos" -Sessao "Port Lost Planet 3" -Limite 1500 -Comando "& '<this file>'"
# lp3-nx (2026-12-18): -Only <file of shader names, one a line, e.g. ps_001BF127FE03324F> translates just those, into
# -FinalDir (a subset for the installer list, not the 82k again).
param([int]$BatchSize = 6000, [int]$Tries = 2, [int]$MaxBatches = 0, [string]$BatchDir = "shaders_all_batches",
      [string]$Only = "", [string]$FinalDir = "deko3d_shaders_all")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$py = "<local-path>"
$exe = Join-Path $root "app\out\pc\xenos_recomp\build\XenosRecomp\XenosRecomp.exe"
if (-not (Test-Path $exe)) { $exe = Join-Path $root "app\out\pc-renut\xenos_recomp\build\XenosRecomp\XenosRecomp.exe" }
if (-not (Test-Path $exe)) { throw "no XenosRecomp" }
$common = Join-Path $root "app\thirdparty\reblue-XenosRecomp\XenosRecomp\shader_common.h"
$extracted = Join-Path (Split-Path -Parent $root) "diagnostico\shaders-extraidos"
$dump = Join-Path $root "out\renut_shader_dump_all"
$batches = Join-Path $root ("out\" + $BatchDir)
$final = Join-Path $root ("out\" + $FinalDir)
$jobs = if ($env:FILA_JOBS) { [int]$env:FILA_JOBS } else { 4 }
New-Item -ItemType Directory -Force $dump, $batches, $final | Out-Null
$ErrorActionPreference = "Continue"
$t0 = Get-Date
function Get-Min { "{0:N0} min" -f ((Get-Date) - $t0).TotalMinutes }

robocopy $extracted $dump *.bin /XO /NJH /NJS /NFL /NDL /R:1 /W:1 /XJ | Out-Null
robocopy (Join-Path $root "out\renut_shader_dump") $dump *.bin /XO /NJH /NJS /NFL /NDL /R:1 /W:1 /XJ | Out-Null
$all = @(Get-ChildItem $dump -Filter *.bin | Sort-Object Name)
if ($Only) {
    $want = @{}; foreach ($l in Get-Content $Only) { if ($l.Trim()) { $want[$l.Trim().ToLower() + ".bin"] = 1 } }
    $all = @($all | Where-Object { $want.ContainsKey($_.Name.ToLower()) })
}
$n = [math]::Ceiling($all.Count / $BatchSize)
if ($MaxBatches -gt 0) { $n = [math]::Min($n, $MaxBatches) }
Write-Output ("dump: {0} shaders, {1} batches of {2}, jobs {3}" -f $all.Count, $n, $BatchSize, $jobs)

function Invoke-Batch([string]$b, $files) {
    $bd = Join-Path $b "dump"; $early = Join-Path $b "early_alpha_hlsl"; $spirv = Join-Path $b "spirv"
    foreach ($d in @($bd, $early, $spirv, (Join-Path $b "glsl"), (Join-Path $b "glsl_opt"))) {
        if (Test-Path $d) { Remove-Item -Recurse -Force $d }
    }
    New-Item -ItemType Directory -Force $bd, $early, $spirv | Out-Null
    foreach ($f in $files) { Copy-Item $f.FullName $bd }
    Remove-Item Env:\BANJO_CENTROID -ErrorAction SilentlyContinue
    $env:BANJO_HLSL_DUMP_ONLY = "1"
    & $exe $bd (Join-Path $b "early_alpha_pass1.cpp") $common $early 2>&1 | Select-Object -Last 2 | Out-Host
    $rc = $LASTEXITCODE; Remove-Item Env:\BANJO_HLSL_DUMP_ONLY
    if ($rc -ne 0) { return "XenosRecomp (early-alpha dump) exit $rc" }
    & $py (Join-Path $root "tools\renut_early_alpha.py") $early 2>&1 | Select-Object -Last 2 | Out-Host
    if ($LASTEXITCODE -ne 0) { return "renut_early_alpha.py exit $LASTEXITCODE" }
    $env:BANJO_HLSL_OVERRIDE = $early
    $env:BANJO_DEKO3D_SPIRV_DIR = $spirv
    & $exe $bd (Join-Path $b "shader_cache_deko3d.cpp") $common 2>&1 | Select-Object -Last 2 | Out-Host
    $rc = $LASTEXITCODE; Remove-Item Env:\BANJO_HLSL_OVERRIDE; Remove-Item Env:\BANJO_DEKO3D_SPIRV_DIR
    if ($rc -ne 0) { return "XenosRecomp (deko3d SPIR-V) exit $rc" }
    Push-Location $root
    try {
        & $py tools\deko3d_shaders.py --spirv $spirv --out $b --jobs $jobs 2>&1 | Select-Object -Last 2 | Out-Host
        if ($LASTEXITCODE -ne 0) { return "deko3d_shaders.py exit $LASTEXITCODE" }
        & $py tools\deko3d_glsl_opt.py --in (Join-Path $b "glsl") --out (Join-Path $b "glsl_opt") --jobs $jobs 2>&1 | Select-Object -Last 2 | Out-Host
        if ($LASTEXITCODE -ne 0) { return "deko3d_glsl_opt.py exit $LASTEXITCODE" }
    } finally { Pop-Location }
    $g = @(Get-ChildItem (Join-Path $b "glsl") -ErrorAction SilentlyContinue).Count
    $o = @(Get-ChildItem (Join-Path $b "glsl_opt") -ErrorAction SilentlyContinue).Count
    $s = @(Get-ChildItem $spirv -Filter *.spv -ErrorAction SilentlyContinue).Count
    if ($o -eq 0 -or $o -ne $g) { return "glsl_opt $o vs glsl $g" }
    Set-Content -Encoding utf8 (Join-Path $b "done.txt") ("shaders {0} spirv {1} glsl {2} glsl_opt {3} {4}" -f $files.Count, $s, $g, $o, (Get-Date))
    Remove-Item -Recurse -Force $bd, $early
    return $null
}

for ($i = 0; $i -lt $n; $i++) {
    $b = Join-Path $batches ("b{0:D2}" -f $i)
    $files = $all[($i * $BatchSize)..([math]::Min($all.Count, ($i + 1) * $BatchSize) - 1)]
    if (Test-Path (Join-Path $b "done.txt")) { Write-Output ("batch {0}/{1} already done: {2}" -f ($i + 1), $n, (Get-Content (Join-Path $b "done.txt"))); continue }
    $err = "not run"
    for ($t = 1; $t -le $Tries -and $err; $t++) {
        New-Item -ItemType Directory -Force $b | Out-Null
        $err = Invoke-Batch $b $files
        if ($err) { Write-Output ("batch {0}/{1} try {2} FAILED: {3}" -f ($i + 1), $n, $t, $err) }
    }
    if ($err) { Write-Output "stopping: batch $($i + 1) failed $Tries times (finished batches are kept; a new run resumes here)"; exit 1 }
    Write-Output ("batch {0}/{1} done ({2}): {3}" -f ($i + 1), $n, (Get-Min), (Get-Content (Join-Path $b "done.txt")))
}

if ($MaxBatches -gt 0) { Write-Output ("TEST DONE ({0} batches, no merge); {1}" -f $n, (Get-Min)); exit 0 }
foreach ($sub in @("spirv", "glsl_opt")) {
    $dst = Join-Path $final $sub
    if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
    New-Item -ItemType Directory -Force $dst | Out-Null
    for ($i = 0; $i -lt $n; $i++) {
        robocopy (Join-Path $batches ("b{0:D2}\{1}" -f $i, $sub)) $dst /E /NJH /NJS /NFL /NDL /R:1 /W:1 /XJ | Out-Null
    }
}
$o = @(Get-ChildItem (Join-Path $final "glsl_opt")).Count
$s = @(Get-ChildItem (Join-Path $final "spirv") -Filter *.spv).Count
Write-Output ("ALL DONE: {0} shaders -> spirv {1}, glsl_opt {2} in {3}; total {4}" -f $all.Count, $s, $o, $final, (Get-Min))
exit 0
