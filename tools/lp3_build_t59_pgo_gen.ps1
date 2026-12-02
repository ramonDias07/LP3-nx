# lp3-nx t59 (base sync 393): instrumented (BANJO_PGO=generate) Switch build in its own folder, no LTO (the generate stage needs none:
# GCC instruments before the interprocedural inliner, only sources and compile options must match the use build).
# Run through the queue (-RamPorJob 3: recompiled sources are big):
#   fila.ps1 -Nome "Lost Planet 3: build t59 pgo gen" -Sessao "Port Lost Planet 3" -Limite 600 -RamPorJob 3 -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-gen"
$env:CMAKE_EXTRA = "-DBANJO_PGO=generate"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
Write-Output "build pgo gen: JOBS=$env:JOBS BUILD_DIR=$env:BUILD_DIR"
$t0 = Get-Date
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Select-String -Pattern "error:|FAILED|Packaging|ninja: build stopped|banjo: PGO" | ForEach-Object { $_.Line }
Write-Output ("build exit {0} in {1:N1} min" -f $code, ((Get-Date) - $t0).TotalMinutes)
if ($code -ne 0) { exit $code }
$src = "$env:BUILD_DIR\renut.nro"
if (-not (Test-Path $src)) { Write-Output "no renut.nro in $env:BUILD_DIR"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste59_pgo_gen.nro"
Copy-Item $src $dst -Force
Write-Output ("package: {0} {1:N1} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
