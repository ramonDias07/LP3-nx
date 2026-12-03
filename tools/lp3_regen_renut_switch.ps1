# lp3-nx (2026-12-03): app\out\renut_switch again from what is left of the shader pipeline, after the folder was deleted
# in a cleanup (it looked like an old build folder; it holds the NRO's generated shader inputs).
#   1. tools\deko3d_shader_package.py from out\deko3d_shaders\glsl_opt (the NRO's base set) -> deko3d_glsl*.{bin,cpp}
#   2. the PC-style table: out\deko3d_shaders\shader_cache_deko3d.cpp is XenosRecomp's table of the same dump with the
#      same HLSL override (tools\switch_shaders.ps1), copied as out\lp3_pc_cache\renut_gpu\shader_cache.cpp
#   3. tools\renut_switch_shader_cache.py --pc out\lp3_pc_cache -> shader_cache_switch.cpp, spirv_cache.zst
#   4. check: each binary output must be found, byte for byte, inside the NRO given by -Nro (built from the old folder)
# Through the queue: fila.ps1 -Nome "Lost Planet 3: refazer renut_switch" -Sessao "Port Lost Planet 3" -Comando "& '<this file>'"
param([string]$Nro = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\ports criados\Lost Planet 3\switch\lp3-nx\lp3-nx_teste63.nro")
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Push-Location $root
try {
    & $py -I tools\deko3d_shader_package.py --glsl out\deko3d_shaders\glsl_opt --out app\out\renut_switch
    if ($LASTEXITCODE -ne 0) { throw "deko3d_shader_package.py failed" }
    $pc = Join-Path $root "out\lp3_pc_cache\renut_gpu"
    New-Item -ItemType Directory -Force $pc | Out-Null
    Copy-Item out\deko3d_shaders\shader_cache_deko3d.cpp (Join-Path $pc "shader_cache.cpp") -Force
    foreach ($e in "dxil.zst", "spirv.zst") {
        Copy-Item "out\deko3d_shaders\shader_cache_deko3d.cpp.$e" (Join-Path $pc "shader_cache.cpp.$e") -Force
    }
    & $py -I tools\renut_switch_shader_cache.py --pc out\lp3_pc_cache
    if ($LASTEXITCODE -ne 0) { throw "renut_switch_shader_cache.py failed" }
    Get-ChildItem app\out\renut_switch | ForEach-Object { "{0,-36} {1,12}" -f $_.Name, $_.Length }
    if (Test-Path $Nro) {
        & $py -I -c @'
import os, sys
nro = open(sys.argv[1], 'rb').read()
d = sys.argv[2]
for f in sorted(os.listdir(d)):
    if f.endswith(('.bin', '.zst')):
        b = open(os.path.join(d, f), 'rb').read()
        print('%-36s %s' % (f, 'FOUND in the NRO, byte for byte' if b and b in nro else 'NOT in the NRO'))
'@ $Nro (Join-Path $root "app\out\renut_switch")
    }
} finally { Pop-Location }
