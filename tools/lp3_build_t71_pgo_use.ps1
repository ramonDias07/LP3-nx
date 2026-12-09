# lp3-nx t71 (t70 + netplay trace: QoS results, QosListen, select/recv/send/ioctl; real XNetQosGetListenStats; QoS data posted for rooms the game never set it on): PGO use, as t70. Incremental ninja: a stopped run resumes from the objects already built.
# Run through the queue: fila.ps1 -Nome "Lost Planet 3: build t71 pgo use" -Sessao "Port Lost Planet 3" -Limite 600 -RamPorJob 3 -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$gen = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste59_pgo_gen.nro"
if (-not (Get-ChildItem pgo-inplace -Filter *.gcda -ErrorAction SilentlyContinue)) {
  & $py tools\pgo_merge.py pgo-raw\t59 pgo-inplace --gen-build $gen --all
  if ($LASTEXITCODE -ne 0) { Write-Output "merge failed"; exit 1 }
} else { Write-Output "pgo-inplace already has .gcda files: merge skipped" }
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
Write-Output "build pgo use + lto: JOBS=$env:JOBS BUILD_DIR=$env:BUILD_DIR"
$t0 = Get-Date
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Out-File -Encoding utf8 "$env:BUILD_DIR-build.log"
$out | Select-String -Pattern "error:|FAILED|Packaging|ninja: build stopped|banjo: PGO|mismatch" | Select-Object -First 40 | ForEach-Object { $_.Line }
Write-Output ("build exit {0} in {1:N1} min" -f $code, ((Get-Date) - $t0).TotalMinutes)
if ($code -ne 0) { exit $code }
$src = "$env:BUILD_DIR\renut.nro"
if (-not (Test-Path $src)) { Write-Output "no renut.nro in $env:BUILD_DIR"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste71.nro"
Copy-Item $src $dst -Force
Write-Output ("package: {0} {1:N1} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
