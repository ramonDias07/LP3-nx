# lp3-nx t73: compile only the objects t73 touched (gamertag row, user_gamertag, online XUID, 0xAE session ids) in the
# pgo-use folder: a fast error check before the full build. Through the queue.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$k = "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam"
$t = @(
 "CMakeFiles/renut.dir/src/game_menu.cpp.obj",
 "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/xam/user_profile.cpp.obj",
 "$k/xam_user.cpp.obj",
 "$k/netplay/xlive_api.cpp.obj",
 "$k/netplay/xsession.cpp.obj")
$out = cmd /c "tools\build_switch.bat -- -k 0 $($t -join ' ')" 2>&1
$code = $LASTEXITCODE
$out | Out-File -Encoding utf8 "$env:BUILD_DIR-check.log"
$out | Select-String -Pattern "error|FAILED|ninja:" | Select-Object -First 60 | ForEach-Object { $_.Line }
Write-Output "check exit $code"
exit $code
