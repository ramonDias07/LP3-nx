$py = "<local-path>"
$d = "<local-path> Planet 3/trabalho/diagnostico"
$f = @(Get-ChildItem "$d/logs-teste24/album","$d/logs-teste25/album" -Filter "*E8BBB3E691C4ADD0910E38F77A8FAC3D.jpg" | ForEach-Object FullName)
& $py "$PSScriptRoot\lp3_album_restore.py" 2026/11/27 @f
exit $LASTEXITCODE
