# lp3-nx: the Switch build as one queue task (usogeral\fila\fila.ps1 runs it):
#   fila.ps1 -Nome "Lost Planet 3: build <test>" -Sessao "Port Lost Planet 3" -Comando "& '<this file>' [-Shaders]"
# -Shaders first translates out/renut_shader_dump (tools/switch_shaders.ps1). The parallelism is the queue's
# FILA_JOBS (never a fixed number). Prints only the summary lines.
param([switch]$Shaders)
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
if ($Shaders) {
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\switch_shaders.ps1 2>&1 |
        Select-String -Pattern "shaders:|did not compile|failed|renut_switch_shader_cache:" | ForEach-Object { $_.Line }
    if ($LASTEXITCODE -ne 0) { Write-Output "switch_shaders.ps1 failed ($LASTEXITCODE)"; exit 1 }
}
$env:JOBS = if ($env:FILA_JOBS) { $env:FILA_JOBS } else { "4" }
Write-Output "build: JOBS=$env:JOBS"
$out = cmd /c "tools\build_switch.bat" 2>&1
$code = $LASTEXITCODE
$out | Select-String -Pattern "error:|FAILED|Packaging|ninja: build stopped" | ForEach-Object { $_.Line }
Write-Output "build exit $code"
exit $code
