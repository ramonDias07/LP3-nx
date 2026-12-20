# lp3-nx t27: NRO (push, old one kept as sd-antigo-teste26-...) and the bnx5 DKSH cache (put, read back).
$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
$nro = "<local-path> criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste28.nro"
& $py tools\lp3_switch.py push $nro teste27
if ($LASTEXITCODE -ne 0) { exit 1 }
exit $LASTEXITCODE
