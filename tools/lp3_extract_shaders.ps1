# lp3-nx (2026-11-26): tools/lp3_extract_shaders.py on the whole game, for the background queue of this machine
# (usogeral\fila\fila.ps1 gives FILA_JOBS):
#   powershell -NoProfile -ExecutionPolicy Bypass -File G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\fila\fila.ps1
#       -Nome "Lost Planet 3: extrair shaders" -Sessao "Port Lost Planet 3" -Comando "& '<this file>'"
# The shaders the dump lacks go to trabalho\diagnostico\shaders-extraidos (never to out\renut_shader_dump: adding them
# is the main session's decision), the summary to trabalho\diagnostico\shaders-extraidos.log. Every console capture
# folder kept under trabalho\diagnostico (logs-teste*\shader_capture) is compared byte by byte with the extraction.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$work = Split-Path -Parent $root
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$jobs = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "1" }
$diag = Join-Path $work "diagnostico"
$captures = @(Get-ChildItem $diag -Directory -Filter "logs-teste*" | ForEach-Object { Join-Path $_.FullName "shader_capture" } |
    Where-Object { Test-Path $_ })
$arguments = @("-I", (Join-Path $root "tools\lp3_extract_shaders.py"), "--jobs", $jobs, "--list-missing", "--membership")
if ($captures.Count) { $arguments += @("--captures") + $captures }
$log = Join-Path $diag "shaders-extraidos.log"
$lines = & $py @arguments 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
$lines | Set-Content -Encoding utf8 $log
$lines
exit $code
