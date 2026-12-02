# Monta dist\portsetup\ : portsetup.exe + tools\ + data\ + receitas\ + licenses\ (NAO gera zip de release).
#   powershell -NoProfile -ExecutionPolicy Bypass -File empacotar.ps1 [-Out <pasta>]
# As ferramentas externas vem de instalacoes que ja existem (nada e baixado):
#   B3 : Meuprojeto360\Dragon Ball Z Budokai HD Collection\trabalho\instalador\stage\tools\bin  (XenosRecomp, dxcompiler.dll, spirv-cross, uam)
#   LP3: Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\app\out\pc-renut\xenos_recomp\build\XenosRecomp  (XenosRecomp renut + DLLs)
# Os dados (shader_common_*.h, shader_layout) ficam em data\ deste projeto.
param([string]$Out = "$PSScriptRoot\dist\portsetup")
$ErrorActionPreference = 'Stop'
$J = 'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos'
$b3 = "$J\Meuprojeto360\Dragon Ball Z Budokai HD Collection\trabalho\instalador\stage\tools\bin"
$lp3 = "$J\Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\app\out\pc-renut\xenos_recomp\build\XenosRecomp"
$exe = "$PSScriptRoot\bin\portsetup.exe"
if (-not (Test-Path $exe)) { throw "bin\portsetup.exe missing: run build.ps1 first" }
if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }
New-Item -ItemType Directory -Force "$Out\tools\renut", "$Out\data", "$Out\receitas", "$Out\licenses" | Out-Null
Copy-Item $exe $Out
foreach ($f in 'XenosRecomp.exe', 'dxcompiler.dll', 'spirv-cross.exe', 'uam.exe', 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll') {
    if (-not (Test-Path "$b3\$f")) { throw "missing $b3\$f" }
    Copy-Item "$b3\$f" "$Out\tools\"
}
foreach ($f in 'XenosRecomp.exe', 'dxcompiler.dll', 'dxil.dll') {
    if (Test-Path "$lp3\$f") { Copy-Item "$lp3\$f" "$Out\tools\renut\" } else { Write-Warning "LP3 tool not found: $lp3\$f (receitas\lp3.toml will not run)" }
}
Copy-Item "$PSScriptRoot\data\*" "$Out\data\" -Recurse
Copy-Item "$PSScriptRoot\receitas\*.toml" "$Out\receitas\"
Copy-Item "$PSScriptRoot\src\LICENSE" "$Out\licenses\portsetup-GPL-3.0.txt"
Copy-Item "$PSScriptRoot\src\third_party\xxhash\LICENSE" "$Out\licenses\xxhash-BSD-2-Clause.txt"
Copy-Item "$PSScriptRoot\src\third_party\zstd\LICENSE" "$Out\licenses\zstd-BSD.txt"
Copy-Item "$PSScriptRoot\src\third_party\libmspack\COPYING.LIB" "$Out\licenses\libmspack-LGPL-2.1.txt"
Copy-Item "$PSScriptRoot\README.md" "$Out\LEIA-ME-portsetup.md" -ErrorAction SilentlyContinue
$n = (Get-ChildItem $Out -Recurse -File | Measure-Object).Count
$mb = [Math]::Round(((Get-ChildItem $Out -Recurse -File | Measure-Object Length -Sum).Sum / 1MB), 1)
Write-Output "OK: $Out ($n files, $mb MB). The tools come from the existing B3/LP3 installs; see README (third-party licenses)."
