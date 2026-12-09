# lp3-nx t72 (netplay trace) to the Switch: the NRO (hash read back; the old one deleted, no reserve on the SD) and two
# test keys: netplay_api_address = the room server on the PC and log_level = "info" (both go away after the test). Through the queue:
#   fila.ps1 -Nome "Lost Planet 3: enviar t72" -Sessao "Port Lost Planet 3" -Leve -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste72.nro"
& $py -I $tool push $nro t71
if ($LASTEXITCODE -ne 0) { throw "push failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_netplay.py") $env:LP3_NETPLAY_SERVER
if ($LASTEXITCODE -ne 0) { throw "toml failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") info
if ($LASTEXITCODE -ne 0) { throw "log level failed" }
& $py -I $tool toml xam_fake_live=
if ($LASTEXITCODE -ne 0) { throw "xam_fake_live removal failed" }
