# lp3-nx t88 profile: the t59 training (pgo-inplace, used up to t87) + the training NRO sessions (pgo-treino), summed with
# gcov-tool merge, then the OBJECT_SUMMARY fixed (LP2 pgo_fix_summary.py: runs=0 crashes lto1). Output F:\ClaudeAUX\lp3\pgo-t88. Queue task.
$g = "G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\devkitpro\devkitA64\bin\aarch64-none-elf-gcov-tool.exe"
$py = "F:\ClaudeAUX\usogeral\python-3.13.16\python.exe"
$a = "F:\ClaudeAUX\lp3\pgo-inplace"; $b = "F:\ClaudeAUX\lp3\pgo-treino"; $m = "F:\ClaudeAUX\lp3\pgo-t88-m"; $o = "F:\ClaudeAUX\lp3\pgo-t88"
if (Test-Path $m) { Remove-Item -Recurse -Force $m }; if (Test-Path $o) { Remove-Item -Recurse -Force $o }
$log = & $g merge $a $b -o $m 2>&1
"merge exit $LASTEXITCODE; lines $($log.Count)"
$log | ForEach-Object { "$_" -replace "F:[^ ]*#", "" } | ForEach-Object { ($_ -split ":")[-1].Trim() } | Group-Object | Sort-Object Count -Descending | Select-Object -First 8 | ForEach-Object { "{0} x {1}" -f $_.Count, $_.Name }
"merged files: $((Get-ChildItem $m -Filter *.gcda).Count) (t59 $((Get-ChildItem $a -Filter *.gcda).Count), treino $((Get-ChildItem $b -Filter *.gcda).Count))"
& $py -I "F:\ClaudeAUX\Meuprojeto360\Lost Planet 2\trabalho\scripts\pgo_fix_summary.py" $m $o
Remove-Item -Recurse -Force $m
"out files: $((Get-ChildItem $o -Filter *.gcda).Count)"
