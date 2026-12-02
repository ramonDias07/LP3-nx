$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
$R = Split-Path -Parent $PSScriptRoot
& $py -I (Join-Path $R "tools\lp3_shader_pak.py") --expect 81969 --check-table (Join-Path $R "out\lp3_pc_cache\renut_gpu\shader_cache.cpp")
exit $LASTEXITCODE
