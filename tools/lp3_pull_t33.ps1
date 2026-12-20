$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste33
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste33 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
