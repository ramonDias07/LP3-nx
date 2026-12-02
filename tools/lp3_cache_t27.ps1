# lp3-nx (2026-11-27, t27): the SD's DKSH cache rebuilt for kCacheTag "uam110-sw8-bnx5" (uam patch 9). t26's tag bump
# threw away the 26.5k-variant cache; the console compiled them one by one (2,419 compiles, 388 blocking draws, generic
# variants 15-38 ms of GPU a frame). One queue task:
#   fila.ps1 -Nome "Lost Planet 3: cache bnx5" -Sessao "Port Lost Planet 3" -Comando "& '<this file>'"
# 1. the SD's own cache, pipeline list and variant log -> diagnostico\sd-cache-teste26 (left on the SD);
# 2. deko3d_variant_cache.py over every list and variant log seen (t20's SD folder, t25, t26) and every runtime log,
#    GLSL from out\deko3d_shaders_all\glsl_opt (the pak's source: the console now takes its GLSL from shaders_all.pak),
#    merged with the SD's bnx5 cache -> out\deko3d_shaders_t27\deko3d_shaders.bin;
# 3. lp3_cache_keys.py: keys shared with the SD's bnx5 cache (should be ~all: same GLSL texts) and with t20's bnx4.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$jobs = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$diag = "..\diagnostico"
$sd = Join-Path $diag "sd-cache-teste26"
& $py tools\lp3_switch.py get $sd deko3d_shaders.bin pipeline_list.bin deko3d_variants.txt
if ($LASTEXITCODE -ne 0) { Write-Output "get failed ($LASTEXITCODE)"; exit 1 }
$out = "out\deko3d_shaders_t27\deko3d_shaders.bin"
$a = @("tools\deko3d_variant_cache.py", "--generic", "--round-guess", "--sasrt-guess", "--jobs", $jobs,
       "--glsl", "out\deko3d_shaders_all\glsl_opt", "--out", $out)
if (Test-Path "$sd\deko3d_shaders.bin") { $a += @("--merge", "$sd\deko3d_shaders.bin") }
foreach ($l in @("$sd\pipeline_list.bin", "$diag\sd-cache-teste20\pipeline_list.bin")) { if (Test-Path $l) { $a += @("--list", $l) } }
foreach ($v in @("$sd\deko3d_variants.txt", "$diag\sd-cache-teste20\deko3d_variants.txt",
                 "$diag\logs-teste25\deko3d_variants.txt", "$diag\logs-teste26\deko3d_variants.txt")) {
    if (Test-Path $v) { $a += @("--variants", $v) }
}
Get-ChildItem "$diag\logs-teste*\logs\lp3_*.log" | ForEach-Object { $a += @("--runtime-log", $_.FullName) }
& $py -I @a 2>&1 | Select-Object -Last 15
$rc = $LASTEXITCODE
if ($rc -ne 0 -or -not (Test-Path $out)) { Write-Output "deko3d_variant_cache failed ($rc)"; exit 1 }
$cmp = @($out)
if (Test-Path "$sd\deko3d_shaders.bin") { $cmp += "$sd\deko3d_shaders.bin" }
$cmp += "$diag\sd-cache-teste20\deko3d_shaders.bin"
& $py -I tools\lp3_cache_keys.py @cmp
Write-Output ("{0}: {1:N0} bytes, sha256 {2}" -f $out, (Get-Item $out).Length, (Get-FileHash $out -Algorithm SHA256).Hash)
exit 0
