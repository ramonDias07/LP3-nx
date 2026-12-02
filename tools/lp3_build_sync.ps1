# lp3-nx: the build of the ultimate-base sync (ports 264-393), in a build folder of its own (never the main tree's):
#   fila.ps1 -Nome "Lost Planet 3: build sync 393" -Sessao "Port Lost Planet 3" -Limite 600 -RamPorJob 3 -Comando "& '<this file>'"
# build_switch.bat takes BUILD_DIR and JOBS from the environment; the parallelism is the queue's FILA_JOBS.
# The NRO goes to the package folder as lp3-nx_teste54_sync.nro (size and SHA256 printed).
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$env:BUILD_DIR = "F:\ClaudeAUX\lp3\app-out\switch-sync"
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
Write-Output "build: BUILD_DIR=$env:BUILD_DIR JOBS=$env:JOBS"
$sw = [Diagnostics.Stopwatch]::StartNew()
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Set-Content -Path "out\build_sync.log"
$out | Select-String -Pattern "error|warning:|FAILED|Packaging|ninja: build stopped|undefined reference" | ForEach-Object { $_.Line } | Select-Object -First 400
Write-Output ("build exit {0} after {1:N1} min" -f $code, $sw.Elapsed.TotalMinutes)
if ($code -ne 0) { exit $code }
$nro = Join-Path $env:BUILD_DIR "renut.nro"
$dst = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste54_sync.nro"
Copy-Item $nro $dst -Force
Write-Output ("package: {0} {1:N0} bytes ({2:N1} MB) sha256 {3}" -f $dst, (Get-Item $dst).Length, ((Get-Item $dst).Length / 1MB), (Get-FileHash $dst -Algorithm SHA256).Hash)
exit 0
