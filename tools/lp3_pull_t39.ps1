$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste39
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste39 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
