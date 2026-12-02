# lp3-nx t52 (PGO generate): NRO (push, old one kept as sd-antigo-teste51b-...), lp3_bench.toml (put, read back), toml shadow filter 0.
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste52_pgo_gen.nro"
& $py tools\lp3_switch.py push $nro teste51b
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put tools\lp3_bench.toml lp3_bench.toml
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py toml lp3_ue3_shadow_filter_bias=0
exit $LASTEXITCODE
