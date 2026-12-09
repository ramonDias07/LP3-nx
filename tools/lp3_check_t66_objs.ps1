# lp3-nx t66: compile only the netplay-touched objects in the pgo-use folder (fast error check before the full build). Through the queue.
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-pgo-use"
$env:CMAKE_EXTRA = "-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
$t = @(
 "rexglue-sdk/src/core/CMakeFiles/rexcore.dir/logging.cpp.obj",
 "rexglue-sdk/src/core/CMakeFiles/rexcore.dir/socket_posix.cpp.obj",
 "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/xsocket.cpp.obj",
 "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/xam_net.cpp.obj", "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/xam_user.cpp.obj", "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/apps/xgi_app.cpp.obj", "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/apps/xlivebase_app.cpp.obj",
 "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/netplay/xlive_api.cpp.obj", "rexglue-sdk/src/system/CMakeFiles/rexruntime.dir/G_/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/Meuprojeto360/Lost_Planet_3/trabalho/lp3-nx/sdk/src/kernel/xam/netplay/xsession.cpp.obj")
$a = ($t | ForEach-Object { "--target $_" }) -join " "
$out = cmd /c "tools\build_switch.bat -- -k 0 $($t -join ' ')" 2>&1
$code = $LASTEXITCODE
$out | Out-File -Encoding utf8 "$env:BUILD_DIR-check.log"
$out | Select-String -Pattern "error|FAILED|ninja:" | Select-Object -First 60 | ForEach-Object { $_.Line }
Write-Output "check exit $code"
exit $code
