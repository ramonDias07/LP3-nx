# lp3-nx v0.5 release (20/12): dynamic resolution as di-nx (boost held while a lower step is left, no step up with the boost, 540-720 both modes, grid 45, 32 ms, up 3 s) + t94 + gyro + menu cleanup + 540p built-in; training profile pgo-treino; first sums any new training session on the SD.
# t89: t88 + Chinese T2 (Startup.xxx fonts rebuilt from chinese.dat kind 4; LP2-style language row; profile t59 + training 1). Incremental ninja: a stopped run resumes.
# Run through the queue: fila.ps1 -Nome "Lost Planet 3: build v05 pgo use" -Sessao "Port Lost Planet 3" -Limite 600 -RamPorJob 3 -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "<local-path>"
# t88: profile pgo-t88 = t59 + training session 1, summary fixed (tools\lp3_pgo_t88_profile.ps1). History: profile t59 merged again (all 713 files) into a short folder: under the G: project path 64 SDK files passed Windows' 260-character limit and were lost (09/12)
$prof = "<local-path> Planet 3\trabalho\pgo\pgo-treino"
& "<local-path>" -I tools\lp3_treino_puxar_somar.py 1912 2>&1 | Select-Object -Last 4
Write-Output "training pull/sum exit $LASTEXITCODE (no Switch = old profile kept)"
if ((Get-ChildItem $prof -Filter *.gcda).Count -lt 720) { Write-Output "profile folder incomplete"; exit 1 }
$env:BUILD_DIR = "<local-path> Planet 3\trabalho\lp3-nx\app\out\switch-pgo-use"
$env:CMAKE_EXTRA = '-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON "-DBANJO_PGO_DIR_IN_PLACE=<local-path> Planet 3/trabalho/pgo/pgo-treino" -DRENUT_NXVIDEO=OFF'
# 19/12: the old cache was made in <local-path> (folder gone): a stale cache is removed and build_switch.bat configures a new one from CMAKE_EXTRA (paths with spaces quoted)
$cf = "$env:BUILD_DIR\CMakeCache.txt"
if ((Test-Path $cf) -and -not (Select-String -Quiet -Path $cf -Pattern "^CMAKE_CACHEFILE_DIR:INTERNAL=<local-path> Planet 3/trabalho/lp3-nx/app/out/switch-pgo-use$")) { Write-Output "stale build folder removed"; cmd /c "rd /s /q ""\\?\%BUILD_DIR%"""; if (Test-Path $cf) { Write-Output "could not remove"; exit 1 } }
if ((Test-Path $cf) -and -not (Select-String -Quiet -Path $cf -Pattern "pgo/pgo-treino")) { Write-Output "cache without pgo-treino"; exit 1 }
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { $env:NUMBER_OF_PROCESSORS }
Write-Output "build pgo use + lto: JOBS=$env:JOBS BUILD_DIR=$env:BUILD_DIR"
$t0 = Get-Date
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Out-File -Encoding utf8 "$env:BUILD_DIR-build.log"
$out | Select-String -Pattern "error:|FAILED|Packaging|ninja: build stopped|banjo: PGO|mismatch" | Select-Object -First 40 | ForEach-Object { $_.Line }
Write-Output ("build exit {0} in {1:N1} min" -f $code, ((Get-Date) - $t0).TotalMinutes)
if ($code -ne 0) { exit $code }
$cache = Select-String -Path "$env:BUILD_DIR\CMakeCache.txt" -Pattern "^BANJO_PGO_DIR_IN_PLACE"
Write-Output "cache: $cache"
if ("$cache" -notmatch "<local-path> Planet 3/trabalho/pgo/pgo-treino") { Write-Output "profile folder not set in the cache"; exit 1 }
$src = "$env:BUILD_DIR\renut.nro"
if (-not (Test-Path $src)) { Write-Output "no renut.nro in $env:BUILD_DIR"; exit 1 }
$dst = "<local-path> criados\Lost Planet 3\switch\lp3-nx\lp3-nx_v05.nro"
Copy-Item $src $dst -Force
Write-Output ("package: {0} {1:N1} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
