# lp3-nx t92 (t91 + boost: -2 readings measured, hysteresis, start/hold below ~22 fps): PGO use.
# t89: t88 + Chinese T2 (Startup.xxx fonts rebuilt from chinese.dat kind 4; LP2-style language row; profile t59 + training 1). Incremental ninja: a stopped run resumes.
# Run through the queue: fila.ps1 -Nome "Lost Planet 3: build t92 pgo use" -Sessao "Port Lost Planet 3" -Limite 600 -RamPorJob 3 -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
# t88: profile pgo-t88 = t59 + training session 1, summary fixed (tools\lp3_pgo_t88_profile.ps1). History: profile t59 merged again (all 713 files) into a short folder: under the G: project path 64 SDK files passed Windows' 260-character limit and were lost (09/12)
$prof = "F:\ClaudeAUX\lp3\pgo-t88"
if ((Get-ChildItem $prof -Filter *.gcda).Count -ne 716) { Write-Output "profile folder incomplete"; exit 1 }
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON -DBANJO_PGO_DIR_IN_PLACE=F:/ClaudeAUX/lp3/pgo-t88 -DRENUT_NXVIDEO=OFF"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { $env:NUMBER_OF_PROCESSORS }
Write-Output "build pgo use + lto: JOBS=$env:JOBS BUILD_DIR=$env:BUILD_DIR"
# build_switch.bat configures only a new folder: set the profile folder in the existing cache
cmd /c "call tools\lp3_env.bat && cmake -S app -B %BUILD_DIR% -DBANJO_PGO_DIR_IN_PLACE=F:/ClaudeAUX/lp3/pgo-t88 -DRENUT_NXVIDEO=OFF -DBANJO_SWITCH_LTO_JOBS=%JOBS%" | Select-Object -Last 3
$cache = Select-String -Path "$env:BUILD_DIR\CMakeCache.txt" -Pattern "^BANJO_PGO_DIR_IN_PLACE"
Write-Output "cache: $cache"
if ("$cache" -notmatch "F:/ClaudeAUX/lp3/pgo-t88") { Write-Output "profile folder not set in the cache"; exit 1 }
$t0 = Get-Date
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Out-File -Encoding utf8 "$env:BUILD_DIR-build.log"
$out | Select-String -Pattern "error:|FAILED|Packaging|ninja: build stopped|banjo: PGO|mismatch" | Select-Object -First 40 | ForEach-Object { $_.Line }
Write-Output ("build exit {0} in {1:N1} min" -f $code, ((Get-Date) - $t0).TotalMinutes)
if ($code -ne 0) { exit $code }
$src = "$env:BUILD_DIR\renut.nro"
if (-not (Test-Path $src)) { Write-Output "no renut.nro in $env:BUILD_DIR"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste92.nro"
Copy-Item $src $dst -Force
Write-Output ("package: {0} {1:N1} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
