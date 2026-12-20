$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste28
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste28 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
