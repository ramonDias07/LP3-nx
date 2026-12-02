$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\lp3_build_queue.ps1"
if ($LASTEXITCODE -ne 0) { Write-Output "build failed"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste25.nro"
Copy-Item "F:\ClaudeAUX\lp3\app-out\switch\renut.nro" $dst -Force
Write-Output ("package: {0} {1:N0} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
& $py tools\lp3_switch.py push $dst teste24
if ($LASTEXITCODE -ne 0) { exit 1 }
$pak = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\out\shader_pak\shaders_all.pak"
$pakDst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\shaders_all.pak"
& $py -I tools\lp3_shader_pak.py --verify $pak
if ($LASTEXITCODE -ne 0) { Write-Output "pak verify failed"; exit 1 }
Copy-Item $pak $pakDst -Force
& $py tools\lp3_switch.py put $pakDst shaders_all.pak
exit $LASTEXITCODE
