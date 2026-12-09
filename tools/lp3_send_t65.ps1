# lp3-nx t65 (online probe) to the Switch: the NRO (hash read back; the SD's t64 kept as sd-antigo-t64-<stamp>.nro) and two
# test keys: xam_fake_live = true and log_level = "info" (both go away after the test). Through the queue:
#   fila.ps1 -Nome "Lost Planet 3: enviar t65" -Sessao "Port Lost Planet 3" -Leve -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste65.nro"
& $py -I $tool push $nro t64
if ($LASTEXITCODE -ne 0) { throw "push failed" }
& $py -I $tool toml xam_fake_live=true
if ($LASTEXITCODE -ne 0) { throw "toml failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") info  # PowerShell 5.1 drops the inner quotes of 'log_level="info"'
if ($LASTEXITCODE -ne 0) { throw "log level failed" }
