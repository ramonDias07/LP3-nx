# lp3-nx t88: compile only what t88 touched (game_menu.cpp, banjo_renut_tuning.cpp = lp3_bench_impl.h's unit,
# input_system.cpp) in the pgo-use folder: a fast error check, no full build. Through the queue.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$bat = Join-Path (Get-Location) "tools\build_switch.bat"
# configure first, then pick the object names from ninja
$cfg = cmd /c "`"$bat`" -- -k 0 build.ninja" 2>&1
$all = cmd /c "`"$bat`" -- -t targets all" 2>&1 | ForEach-Object { ("$_" -split ':')[0] }
$t = @($all | Where-Object { $_ -match '(src/game_menu|banjo_renut_tuning|/input_system)\.cpp\.obj$' })
Write-Output ("targets: " + ($t -join ' '))
if ($t.Count -eq 0) { Write-Output "no targets found"; exit 2 }
$out = cmd /c "`"$bat`" -- -k 0 $($t -join ' ')" 2>&1
$code = $LASTEXITCODE
$cfg + $out | Out-File -Encoding utf8 "$env:BUILD_DIR-check.log"
$out | Select-String -Pattern "error|warning: |FAILED|ninja:" | Select-Object -First 60 | ForEach-Object { $_.Line }
Write-Output "check exit $code"
exit $code
