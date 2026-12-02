# lp3-nx: copies the extracted shaders of the given package prefixes into out/renut_shader_dump (tools/lp3_shader_stage.py)
# and translates the whole dump for the Switch (tools/switch_shaders.ps1). One queue task; summary lines only.
#   fila.ps1 -Nome "Lost Planet 3: shaders <set>" -Sessao "Port Lost Planet 3" -Limite 600 -Comando "& '<this file>' PodCrash NPH"
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Prefixes)
$ErrorActionPreference = "Continue"
Set-Location (Split-Path -Parent $PSScriptRoot)
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$from = Join-Path (Split-Path -Parent (Get-Location)) "diagnostico\shaders-extraidos"
& $py -I tools\lp3_shader_stage.py --from $from --dump out\renut_shader_dump @Prefixes
if ($LASTEXITCODE -ne 0) { Write-Output "lp3_shader_stage.py failed ($LASTEXITCODE)"; exit 1 }
$t = Get-Date
powershell -NoProfile -ExecutionPolicy Bypass -File tools\switch_shaders.ps1 2>&1 |
    Select-String -Pattern "shaders:|did not compile|failed|renut_switch_shader_cache:" | Select-Object -Last 40 | ForEach-Object { $_.Line }
$code = $LASTEXITCODE
Write-Output ("switch_shaders.ps1 exit {0} in {1:N0} min" -f $code, ((Get-Date) - $t).TotalMinutes)
exit $code
