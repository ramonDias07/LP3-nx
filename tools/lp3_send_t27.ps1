# lp3-nx t27: NRO (push, old one kept as sd-antigo-teste26-...) and the bnx5 DKSH cache (put, read back).
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste27.nro"
& $py tools\lp3_switch.py push $nro teste26
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put out\deko3d_shaders_t27m\deko3d_shaders.bin deko3d_shaders.bin
exit $LASTEXITCODE
