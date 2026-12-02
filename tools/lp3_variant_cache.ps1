# lp3-nx: the DKSH variant cache for the SD (deko3d_shaders.bin next to the NRO), as one queue task:
#   fila.ps1 -Nome "Lost Planet 3: variant cache" -Sessao "Port Lost Planet 3" -Comando "& '<this file>' -From <folder>"
# <folder> holds the SD's own deko3d_shaders.bin and pipeline_list.bin (lp3_switch.py get); runtime logs are taken from
# trabalho\diagnostico\logs-*\logs\lp3_*.log. Output: out\deko3d_shaders\deko3d_shaders.bin. Prints the summary only.
param([Parameter(Mandatory)][string]$From)
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$jobs = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$args2 = @("tools\deko3d_variant_cache.py", "--generic", "--round-guess", "--sasrt-guess", "--jobs", $jobs,
           "--merge", (Join-Path $From "deko3d_shaders.bin"))
if (Test-Path (Join-Path $From "pipeline_list.bin")) { $args2 += @("--list", (Join-Path $From "pipeline_list.bin")) }
if (Test-Path (Join-Path $From "deko3d_variants.txt")) { $args2 += @("--variants", (Join-Path $From "deko3d_variants.txt")) }
Get-ChildItem "..\diagnostico\logs-teste*\logs\lp3_*.log" | ForEach-Object { $args2 += @("--runtime-log", $_.FullName) }
& $py -I @args2 2>&1 | Select-Object -Last 15
exit $LASTEXITCODE
