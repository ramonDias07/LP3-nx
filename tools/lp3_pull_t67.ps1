# lp3-nx t67 (netplay client): logs and prints off the SD (diagnostico\logs-t67), then the two test keys go away
# (netplay_api_address removed, log_level = "off"). Through the queue with -Leve.
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
& $py -I $tool pull logs-t67
& $py -I (Join-Path $PSScriptRoot "lp3_toml_netplay.py") off
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") off
