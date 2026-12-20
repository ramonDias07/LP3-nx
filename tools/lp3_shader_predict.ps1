# lp3-nx (2026-12-13, Dead Island's recipe di_shader_cache.ps1): the DKSH cache with predicted variants.
# predict (tools/deko3d_variant_predict.py, from a play's pipeline_list.bin) -> deko3d_variant_cache.py --predicted
# merged with the console's own cache -> index. Source = the SD's files as kept in the ports bank (same hashes as the SD).
# Run only through the queue (FILA_JOBS). Nothing is sent to the SD here.
param([string]$Src = 'a local ports share\lp3-nx')
$ErrorActionPreference = 'Continue'
$r = '<local-path> Planet 3\trabalho\lp3-nx'
$py = '<local-path>'
$out = "$r\out\dksh_predict"; New-Item -ItemType Directory -Force $out | Out-Null
$jobs = $env:FILA_JOBS; if (-not $jobs) { 'FILA_JOBS not set: run through the queue'; exit 2 }
foreach ($n in 'pipeline_list.bin', 'deko3d_shaders.bin') {
  if (-not (Test-Path "$out\sd_$n") -or (Get-Item "$out\sd_$n").Length -ne (Get-Item "$Src\$n").Length) {
    Copy-Item "$Src\$n" "$out\sd_$n" -Force }
  '{0} {1:N1} MB' -f $n, ((Get-Item "$out\sd_$n").Length / 1MB)
}
function Step($name, $min, [string[]]$a) {
  $t0 = Get-Date
  $p = Start-Process $py -ArgumentList (@('-I') + ($a | ForEach-Object { if ($_ -match ' ') { "`"$_`"" } else { $_ } })) -NoNewWindow -PassThru -RedirectStandardOutput "$out\$name.log" -RedirectStandardError "$out\$name.err" -WorkingDirectory $r
  $null = $p.Handle
  if (-not $p.WaitForExit($min * 60000)) { $p.Kill(); "$name TIMEOUT $min min"; exit 40 }
  Get-Content "$out\$name.log" -Tail 8; Get-Content "$out\$name.err" -Tail 4 -ErrorAction SilentlyContinue
  "$name exit=$($p.ExitCode) min=$([int]((Get-Date) - $t0).TotalMinutes)"
  if ($p.ExitCode -ne 0) { exit 41 }
}
Step predict 40 @("$r\tools\deko3d_variant_predict.py", '--sample', "$out\sd_pipeline_list.bin", '--table', "$r\out\deko3d_shaders\shader_cache_deko3d.cpp", '--glsl', "$r\out\deko3d_shaders\glsl_opt", '--out', "$out\predicted.txt")
$cache = @("$r\tools\deko3d_variant_cache.py", '--generic', '--round-guess', '--sasrt-guess', '--list', "$out\sd_pipeline_list.bin", '--predicted', "$out\predicted.txt", '--merge', "$out\sd_deko3d_shaders.bin", '--out', "$out\deko3d_shaders.bin", '--jobs', $jobs)
Step cache 300 $cache
Step index 10 @("$r\tools\deko3d_cache_index.py", "$out\deko3d_shaders.bin", '--out', "$out\deko3d_shaders.bin.idx", '--check')
Get-ChildItem $out -Filter 'deko3d_shaders.bin*' | ForEach-Object { '{0} {1:N1} MB' -f $_.Name, ($_.Length / 1MB) }
exit 0
