# lp3-nx t46: NRO (push, old one kept as sd-antigo-teste45-...), lp3_bench.toml (put, read back), toml shadow filter -1.
$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "<local-path> criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste46.nro"
& $py tools\lp3_switch.py push $nro teste45
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put tools\lp3_bench.toml lp3_bench.toml
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py toml lp3_ue3_shadow_filter_bias=-1
exit $LASTEXITCODE
