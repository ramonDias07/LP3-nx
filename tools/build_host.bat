@echo off
call "%~dp0pc_env.bat" || exit /b 1
rem lp3-nx: local toolchain in usogeral (tools\lp3_env.bat)
cmake --build "%~dp0..\out\host" --target %1 -j 14
