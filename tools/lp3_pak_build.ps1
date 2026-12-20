$py = "<local-path>"
$R = Split-Path -Parent $PSScriptRoot
& $py -I (Join-Path $R "tools\lp3_shader_pak.py") --expect 81969 --check-table (Join-Path $R "out\lp3_pc_cache\renut_gpu\shader_cache.cpp")
exit $LASTEXITCODE
