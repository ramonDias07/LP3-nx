$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste49
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste49 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
