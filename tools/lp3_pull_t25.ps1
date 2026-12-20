$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste25
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste25 2026/11/27
exit ([math]::Max($a, $LASTEXITCODE))
