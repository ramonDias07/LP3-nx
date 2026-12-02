# lp3-nx t30: NRO (push, old one kept as sd-antigo-teste29-...) and the bench file lp3_bench.toml (put, read back).
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste30.nro"
& $py tools\lp3_switch.py push $nro teste29
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put tools\lp3_bench.toml lp3_bench.toml
exit $LASTEXITCODE
