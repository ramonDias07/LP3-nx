$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste21
exit $LASTEXITCODE
