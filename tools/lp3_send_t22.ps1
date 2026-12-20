$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
$dst = "<local-path> criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste22.nro"
Copy-Item "<local-path>" $dst -Force
Write-Output ("package: {0} {1:N0} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
& $py tools\lp3_switch.py push $dst teste21
exit $LASTEXITCODE
