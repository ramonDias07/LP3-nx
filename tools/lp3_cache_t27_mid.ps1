# lp3-nx t27: the SD cache = generic variants of the NRO's base shaders (out\deko3d_shaders\glsl_opt, as t14-t20's caches)
# + every variant the lists and logs name (t27p) + the console's own bnx5 records; all taken from the full t27 cache.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$jobs = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$diag = "..\diagnostico"; $sd = Join-Path $diag "sd-cache-teste26"
$gen = "out\deko3d_shaders_t27g\deko3d_shaders.bin"
$a = @("tools\deko3d_variant_cache.py", "--generic", "--round-guess", "--sasrt-guess", "--prune", "--jobs", $jobs,
       "--glsl", "out\deko3d_shaders\glsl_opt", "--out", $gen, "--merge", "out\deko3d_shaders_t27\deko3d_shaders.bin")
foreach ($l in @("$sd\pipeline_list.bin", "$diag\sd-cache-teste20\pipeline_list.bin")) { if (Test-Path $l) { $a += @("--list", $l) } }
& $py -I @a 2>&1 | Select-Object -Last 4
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $gen)) { Write-Output "failed"; exit 1 }
$out = "out\deko3d_shaders_t27m\deko3d_shaders.bin"
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
& $py -I tools\lp3_cache_union.py $out "out\deko3d_shaders_t27p\deko3d_shaders.bin" $gen "$sd\deko3d_shaders.bin"
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py -I tools\lp3_cache_keys.py $out "$sd\deko3d_shaders.bin" "$diag\sd-cache-teste20\deko3d_shaders.bin"
Write-Output ("{0}: {1:N0} bytes, sha256 {2}" -f $out, (Get-Item $out).Length, (Get-FileHash $out -Algorithm SHA256).Hash)
exit 0
