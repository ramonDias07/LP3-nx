# lp3-nx t68 (netplay client): logs and prints off the SD (diagnostico\logs-t68), then the two test keys go away
# (netplay_api_address removed, log_level = "off"). Through the queue with -Leve.
$ErrorActionPreference = "Continue"
$py = "<local-path>"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
& $py -I $tool pull logs-t68
& $py -I (Join-Path $PSScriptRoot "lp3_toml_netplay.py") off
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") off
