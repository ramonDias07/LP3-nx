# lp3-nx: pull the second t27 run (logs + LP3 album), then send t28's NRO.
Set-Location (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\lp3_pull_t27b.ps1"
$a = $LASTEXITCODE
& "$PSScriptRoot\lp3_send_t28.ps1"
exit ([math]::Max($a, $LASTEXITCODE))
