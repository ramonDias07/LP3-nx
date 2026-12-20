# lp3-nx t38: the SD's caches (deko3d_shaders.bin, pipeline_list.bin, deko3d_variants.txt) -> diagnostico\sd-cache-teste37,
# then the DKSH variant cache rebuilt from them plus every runtime log (explosion pipelines built on the render thread in t37).
$py = "<local-path>"
Set-Location (Split-Path -Parent $PSScriptRoot)
$from = "<local-path> Planet 3\trabalho\diagnostico\sd-cache-teste37"
& $py -I tools\lp3_switch.py get $from deko3d_shaders.bin pipeline_list.bin deko3d_variants.txt
if ($LASTEXITCODE -ne 0) { exit 1 }
$v = "<local-path> Planet 3\trabalho\diagnostico\logs-teste37\deko3d_variants.txt"
if (-not (Test-Path "$from\deko3d_variants.txt") -and (Test-Path $v)) { Copy-Item $v $from }
& "$PSScriptRoot\lp3_variant_cache.ps1" -From $from
exit $LASTEXITCODE
