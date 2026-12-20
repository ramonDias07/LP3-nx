$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste46
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste46 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
