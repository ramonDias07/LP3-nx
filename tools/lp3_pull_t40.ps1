$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste40
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste40 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
