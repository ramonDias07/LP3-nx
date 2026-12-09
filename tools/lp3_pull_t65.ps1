# lp3-nx t65 (online probe): logs and prints off the SD (diagnostico\logs-t65), then the two test keys go away
# (xam_fake_live removed, log_level back to "off"). Through the queue with -Leve.
$ErrorActionPreference = "Continue"
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$tool = Join-Path $PSScriptRoot "lp3_switch.py"
& $py -I $tool pull logs-t65
if ($LASTEXITCODE -ne 0) { throw "pull failed" }
& $py -I $tool toml xam_fake_live=
if ($LASTEXITCODE -ne 0) { throw "toml failed" }
& $py -I (Join-Path $PSScriptRoot "lp3_toml_log.py") off
if ($LASTEXITCODE -ne 0) { throw "log level failed" }
