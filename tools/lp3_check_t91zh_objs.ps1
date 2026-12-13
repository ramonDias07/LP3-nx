# lp3-nx (2026-12-12, t91 zh T4): compile only lp3_zh.cpp (kind 6) and the SDK overlay (overlay.cpp new, host_path_entry.cpp). Copied from t90 zh;
# t88 zh: compile only what t88 zh touched (app: lp3_zh.cpp, main.cpp = renut_app.h's unit;
# SDK: host_path_entry.cpp, host_path_file.cpp, xam_user.cpp, xam_info.cpp, xboxkrnl_xconfig.cpp) in the pgo-use
# folder: a fast error check, no full build, no link. Through the queue (it gives FILA_JOBS).
# The first step (the build.ninja target) is ninja's own re-run of CMake when CMakeLists.txt changed (lp3_zh.cpp is new).
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
if (-not $env:FILA_JOBS) { Write-Output "FILA_JOBS is not set: run this through the queue (fila.ps1)"; exit 2 }
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON"
$env:JOBS = $env:FILA_JOBS
$bat = Join-Path (Get-Location) "tools\build_switch.bat"
# configure first, then pick the object names from ninja
$cfg = cmd /c "`"$bat`" -- -k 0 build.ninja" 2>&1
$all = cmd /c "`"$bat`" -- -t targets all" 2>&1 | ForEach-Object { ("$_" -split ':')[0] }
$t = @($all | Where-Object { $_ -match '(src/lp3_zh|src/game_menu|rexfilesystem\.dir/overlay|devices/host_path_entry)\.cpp\.o(bj)?$' })
Write-Output ("targets: " + ($t -join ' '))
if ($t.Count -eq 0) { Write-Output "no targets found"; exit 2 }
$out = cmd /c "`"$bat`" -- -k 0 $($t -join ' ')" 2>&1
$code = $LASTEXITCODE
$cfg + $out | Out-File -Encoding utf8 "$env:BUILD_DIR-check-zh4.log"
$out | Select-String -Pattern "error|warning: |FAILED|ninja:" | Select-Object -First 60 | ForEach-Object { $_.Line }
Write-Output "check exit $code"
exit $code
