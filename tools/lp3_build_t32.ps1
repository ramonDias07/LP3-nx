# lp3-nx t27: build only, then the package copy (sent later by lp3_send_t27.ps1 with the bnx5 cache).
Set-Location (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\lp3_build_queue.ps1"
if ($LASTEXITCODE -ne 0) { Write-Output "build failed"; exit 1 }
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste32.nro"
Copy-Item "F:\ClaudeAUX\lp3\app-out\switch\renut.nro" $dst -Force
Write-Output ("package: {0} {1:N0} MB sha256 {2}" -f $dst, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
