$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\lp3_build_queue.ps1"
if ($LASTEXITCODE -ne 0) { Write-Output "build failed"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste23.nro"
Copy-Item "F:\ClaudeAUX\lp3\app-out\switch\renut.nro" $dst -Force
Write-Output ("package: {0} {1:N0} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
& $py tools\lp3_switch.py push $dst teste22
if ($LASTEXITCODE -ne 0) { exit 1 }
& $py tools\lp3_switch.py toml lp3_renut_occlusion_min=0 lp3_renut_occlusion_empty_zero=false
exit $LASTEXITCODE
