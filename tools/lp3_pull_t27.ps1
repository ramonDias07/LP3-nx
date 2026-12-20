$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste27
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste27 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
