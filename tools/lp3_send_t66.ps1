# lp3-nx t66 (netplay client) to the Switch: the NRO (hash read back; the SD's t65 kept as sd-antigo-t65-<stamp>.nro) and two
# test keys: netplay_api_address = the room server on the PC and log_level = "info" (both go away after the test). Through the queue:
#   fila.ps1 -Nome "Lost Planet 3: enviar t66" -Sessao "Port Lost Planet 3" -Leve -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste66.nro"
& $py -I $tool push $nro t65
if ($LASTEXITCODE -ne 0) { throw "push failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_netplay.py") $env:LP3_NETPLAY_SERVER
if ($LASTEXITCODE -ne 0) { throw "toml failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") info
if ($LASTEXITCODE -ne 0) { throw "log level failed" }
