# Compila o portsetup.exe (estatico) com o llvm-mingw de usogeral (o mesmo do instalador do X-Men).
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 [-Clean] [-Jobs N]
# Saida: bin\portsetup.exe. Objetos em obj\ (os de third_party so refazem se faltarem ou se -Clean).
# Para longa duracao use a fila:  fila.ps1 -Nome "instalador-generico: build" -Sessao "Instalador Generico" -Comando "& '<este arquivo>'"
param([switch]$Clean, [int]$Jobs = 0)
$ErrorActionPreference = 'Stop'
$L = 'G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral\compilacao\llvm\llvm-mingw-20261020-ucrt-x86_64\bin'
$cc = "$L\clang.exe"; $cxx = "$L\clang++.exe"
$root = $PSScriptRoot; $src = "$root\src"; $tp = "$src\third_party"; $obj = "$root\obj"; $bin = "$root\bin"
if ($Jobs -le 0) { $Jobs = if ($env:FILA_JOBS) { [int]$env:FILA_JOBS } else { [Math]::Max(1, [Environment]::ProcessorCount - 1) } }
if ($Clean -and (Test-Path $obj)) { Remove-Item -Recurse -Force $obj }
New-Item -ItemType Directory -Force "$obj\c", "$obj\cpp", $bin | Out-Null

function Invoke-Parallel($jobs, $items) {
    # items: lista de @{Exe=..; Args=[string[]]; Out=..}
    $running = @()
    foreach ($it in $items) {
        while (@($running | Where-Object { -not $_.P.HasExited }).Count -ge $jobs) { Start-Sleep -Milliseconds 100 }
        $errf = "$($it.Out).err"
        $q = @($it.Args | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } })
        $p = Start-Process -FilePath $it.Exe -ArgumentList $q -NoNewWindow -PassThru -RedirectStandardError $errf
        $null = $p.Handle
        $running += [pscustomobject]@{ P = $p; Item = $it; Err = $errf }
    }
    $bad = 0
    foreach ($r in $running) {
        $r.P.WaitForExit()
        if ($r.P.ExitCode -ne 0) { $bad++; Write-Output "FAILED: $($r.Item.Out)"; Get-Content $r.Err | Select-Object -First 40 | Write-Output }
        elseif ((Get-Item $r.Err).Length -gt 0) { Get-Content $r.Err | Select-Object -First 15 | Write-Output }
        Remove-Item $r.Err -ErrorAction SilentlyContinue
    }
    if ($bad) { throw "$bad compilation(s) failed" }
}

# ---- C: zstd (compress, decompress, dictBuilder, common) e o lzxd do libmspack
$zdefs = @('-DZSTD_MULTITHREAD', '-DZSTD_DISABLE_ASM', '-DDEBUGLEVEL=0', '-DZSTD_LEGACY_SUPPORT=0', '-DXXH_NAMESPACE=ZSTD_')
$citems = @()
foreach ($d in 'common', 'compress', 'decompress', 'dictBuilder') {
    foreach ($f in Get-ChildItem "$tp\zstd\$d" -Filter *.c) {
        $o = "$obj\c\zstd_$d`_$($f.BaseName).o"
        if (-not (Test-Path $o)) {
            $citems += @{ Exe = $cc; Out = $o; Args = @('-O2', '-c', '-w', '-I', "$tp\zstd", '-I', "$tp\zstd\common", $zdefs, '-o', $o, $f.FullName) | ForEach-Object { $_ } }
        }
    }
}
$o = "$obj\c\mspack_lzxd.o"
if (-not (Test-Path $o)) { $citems += @{ Exe = $cc; Out = $o; Args = @('-O2', '-c', '-w', '-I', "$tp\libmspack", '-o', $o, "$tp\libmspack\lzxd.c") } }
if ($citems.Count) { Write-Output "C objects: $($citems.Count)"; Invoke-Parallel $Jobs $citems }

# ---- C++
$cppfiles = Get-ChildItem $src -Filter *.cpp
$cxxflags = @('-std=c++20', '-O2', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-missing-field-initializers', '-Wno-unused-function',
              '-I', $src, '-I', "$tp\xxhash", '-I', "$tp\zstd", '-I', "$tp\libmspack", '-DUNICODE', '-D_UNICODE')
$headers = Get-ChildItem $src -Filter *.h | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$items = @()
foreach ($f in $cppfiles) {
    $o = "$obj\cpp\$($f.BaseName).o"
    $stale = (-not (Test-Path $o)) -or ((Get-Item $o).LastWriteTime -lt $f.LastWriteTime) -or ((Get-Item $o).LastWriteTime -lt $headers.LastWriteTime)
    if ($stale) { $items += @{ Exe = $cxx; Out = $o; Args = @($cxxflags + @('-c', '-o', $o, $f.FullName)) } }
}
if ($items.Count) { Write-Output "C++ objects: $($items.Count)"; Invoke-Parallel $Jobs $items }

# ---- link
$objs = @(Get-ChildItem "$obj\cpp" -Filter *.o | ForEach-Object { $_.FullName }) + @(Get-ChildItem "$obj\c" -Filter *.o | ForEach-Object { $_.FullName })
& $cxx -static -municode -O2 $objs -o "$bin\portsetup.exe" -lpsapi
if ($LASTEXITCODE) { throw "link failed ($LASTEXITCODE)" }
Write-Output ("OK: {0} ({1:N1} MB)" -f "$bin\portsetup.exe", ((Get-Item "$bin\portsetup.exe").Length / 1MB))
