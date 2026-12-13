@echo off
rem lp3-nx: local toolchain in usogeral (no C:, no D:). Called by pc_env.bat and build_switch.bat.
set "U=G:\Games\Emuladores\Nintendo\NintendoSwitch\Jogos\usogeral"
set "U_FWD=G:/Games/Emuladores/Nintendo/NintendoSwitch/Jogos/usogeral"
rem MSVC 14.52 + Windows SDK 10.0.28000 (portable)
call "%U%\compilacao\msvc-portable\msvc\setup_x64.bat" >nul || exit /b 1
rem Python, CMake, Ninja in front of PATH
set "PYTHON_EXE=%U_FWD%/python-3.13.16/python.exe"
set "PATH=%U%\python-3.13.16;%U%\compilacao\cmake\cmake-4.4.4-windows-x86_64\bin;%U%\compilacao\ninja;%PATH%"
rem clang (MSYS2 clang64) driving the MSVC ABI
set "LLVM_BIN=%U_FWD%/compilacao/msys2-portable/msys2/msys64/clang64/bin"
rem devkitPro and Mesa NVK SDK for the Switch build
set "DEVKITPRO=%U_FWD%/devkitpro"
set "NVK_SDK=%U_FWD%/mesa-horizon-26.2.4/opt/devkitpro/portlibs/switch"
rem TEMP without spaces, inside usogeral
set "TEMP=%U%\work\tmp"
set "TMP=%U%\work\tmp"
rem 13/12: GCC runs the LTRANS parts in parallel (-flto=N) only through make; with no make it runs them one at a time
set "MAKE=%U_FWD%/compilacao/llvm/llvm-mingw-20261020-ucrt-x86_64/bin/mingw32-make.exe"
set REX_CMAKE_COMPILERS=-DCMAKE_C_COMPILER=%LLVM_BIN%/clang.exe -DCMAKE_CXX_COMPILER=%LLVM_BIN%/clang++.exe -DCMAKE_C_COMPILER_TARGET=x86_64-pc-windows-msvc -DCMAKE_CXX_COMPILER_TARGET=x86_64-pc-windows-msvc -DCMAKE_LINKER_TYPE=LLD -DCMAKE_RC_COMPILER=%LLVM_BIN%/llvm-rc.exe -DCMAKE_AR=%LLVM_BIN%/llvm-ar.exe "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" -DPYTHON_EXECUTABLE=%PYTHON_EXE% -DPython3_EXECUTABLE=%PYTHON_EXE%
exit /b 0
