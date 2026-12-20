# lp3-nx t88 profile: the t59 training (pgo-inplace, used up to t87) + the training NRO sessions (pgo-treino), summed with
# gcov-tool merge, then the OBJECT_SUMMARY fixed (LP2 pgo_fix_summary.py: runs=0 crashes lto1). Output <local-path> Queue task.
$g = "<local-path>"
$py = "<local-path>"
$a = "<local-path>"; $b = "<local-path>"; $m = "<local-path>"; $o = "<local-path>"
if (Test-Path $m) { Remove-Item -Recurse -Force $m }; if (Test-Path $o) { Remove-Item -Recurse -Force $o }
$log = & $g merge $a $b -o $m 2>&1
"merge exit $LASTEXITCODE; lines $($log.Count)"
$log | ForEach-Object { "$_" -replace "F:[^ ]*#", "" } | ForEach-Object { ($_ -split ":")[-1].Trim() } | Group-Object | Sort-Object Count -Descending | Select-Object -First 8 | ForEach-Object { "{0} x {1}" -f $_.Count, $_.Name }
"merged files: $((Get-ChildItem $m -Filter *.gcda).Count) (t59 $((Get-ChildItem $a -Filter *.gcda).Count), treino $((Get-ChildItem $b -Filter *.gcda).Count))"
& $py -I "<local-path> Planet 2\trabalho\scripts\pgo_fix_summary.py" $m $o
Remove-Item -Recurse -Force $m
"out files: $((Get-ChildItem $o -Filter *.gcda).Count)"
