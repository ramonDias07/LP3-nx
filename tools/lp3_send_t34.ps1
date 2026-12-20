# lp3-nx t34: NRO (push, old one kept as sd-antigo-teste32-...) and the bench file lp3_bench.toml (put, read back).
$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "<local-path> criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste34.nro"
& $py tools\lp3_switch.py push $nro teste33
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py put tools\lp3_bench.toml lp3_bench.toml
exit $LASTEXITCODE
