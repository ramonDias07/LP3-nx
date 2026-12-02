# lp3-nx t52 (PGO generate): logs + album as usual, then the counts folder /switch/lp3-nx/pgo/ (banjo_pgo_<N>.stream)
# into pgo-raw\t52 (then: tools\pgo_merge.py pgo-raw\t52 [--gen-build <the instrumented NRO>]).
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& $py tools\lp3_switch.py pgo pgo-raw\t52
$p = $LASTEXITCODE
& $py tools\lp3_switch.py pull teste52
$a = $LASTEXITCODE
& $py tools\lp3_album_pull.py logs-teste52 2026/11
exit ([math]::Max([math]::Max($p, $a), $LASTEXITCODE))
