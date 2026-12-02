$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pull teste48
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste48 2026/11
exit ([math]::Max($a, $LASTEXITCODE))
