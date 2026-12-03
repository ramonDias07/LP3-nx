# lp3-nx t64 (v0.2) to the Switch: the NRO (hash read back; the SD's NRO kept as sd-antigo-t63-<stamp>.nro) and the one
# toml key the release changed (the stall watchdog off). Through the queue:
#   fila.ps1 -Nome "Lost Planet 3: enviar t64" -Sessao "Port Lost Planet 3" -Leve -Comando "& '<this file>'"
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste64.nro"
& $py -I $tool push $nro t63
if ($LASTEXITCODE -ne 0) { throw "push failed" }
& $py -I $tool toml banjo_stall_watch_seconds=0
if ($LASTEXITCODE -ne 0) { throw "toml failed" }
