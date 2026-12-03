# lp3-nx: copy the SD's grown DKSH cache (deko3d_shaders.bin + .idx + pipeline_list.bin) as the new release reference.
#   --out G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\diagnostico\sd-cache-20261202
$py = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\python-3.13.16\python.exe"
Set-Location (Split-Path -Parent $PSScriptRoot)
$out = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\Meuprojeto360\Lost Planet 3\trabalho\diagnostico\sd-cache-20261202"
& $py -I tools\lp3_switch.py get $out deko3d_shaders.bin deko3d_shaders.bin.idx pipeline_list.bin
if ($LASTEXITCODE -ne 0) { exit 1 }
Get-ChildItem $out -File | ForEach-Object { "{0} {1} {2}" -f $_.Name, $_.Length, (Get-FileHash $_.FullName -Algorithm SHA256).Hash }
