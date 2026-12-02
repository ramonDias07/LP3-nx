# lp3-nx t27: the bnx5 cache cut to the variants the lists and logs name (no --generic for every pak shader), from the
# full one (out\deko3d_shaders_t27, 83k variants, 884 MB) by --merge + --prune: nothing compiled when all are there.
# Output out\deko3d_shaders_t27p\deko3d_shaders.bin.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$jobs = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$diag = "..\diagnostico"; $sd = Join-Path $diag "sd-cache-teste26"
$out = "out\deko3d_shaders_t27p\deko3d_shaders.bin"
$a = @("tools\deko3d_variant_cache.py", "--round-guess", "--sasrt-guess", "--prune", "--jobs", $jobs,
       "--glsl", "out\deko3d_shaders_all\glsl_opt", "--out", $out, "--merge", "out\deko3d_shaders_t27\deko3d_shaders.bin")
foreach ($l in @("$sd\pipeline_list.bin", "$diag\sd-cache-teste20\pipeline_list.bin")) { if (Test-Path $l) { $a += @("--list", $l) } }
foreach ($v in @("$diag\sd-cache-teste20\deko3d_variants.txt", "$diag\logs-teste25\deko3d_variants.txt", "$diag\logs-teste26\deko3d_variants.txt")) {
    if (Test-Path $v) { $a += @("--variants", $v) }
}
Get-ChildItem "$diag\logs-teste*\logs\lp3_*.log" | ForEach-Object { $a += @("--runtime-log", $_.FullName) }
& $py -I @a 2>&1 | Select-Object -Last 4
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $out)) { Write-Output "failed"; exit 1 }
& $py -I tools\lp3_cache_keys.py $out "$sd\deko3d_shaders.bin" "$diag\sd-cache-teste20\deko3d_shaders.bin"
Write-Output ("{0}: {1:N0} bytes, sha256 {2}" -f $out, (Get-Item $out).Length, (Get-FileHash $out -Algorithm SHA256).Hash)
exit 0
