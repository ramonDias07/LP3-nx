$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste23
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste23 2026/11/27
exit ([math]::Max($a, $LASTEXITCODE))
