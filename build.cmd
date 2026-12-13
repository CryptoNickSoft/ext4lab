@echo off
setlocal
set CXX=g++
set SRC=src\crc32c.cpp src\blockdev.cpp src\ext4fs.cpp src\main.cpp
if not exist dist mkdir dist
%CXX% -Os -std=c++17 -Wall -Wextra -fno-rtti -ffunction-sections -fdata-sections -flto -static -static-libgcc -static-libstdc++ -Wl,--gc-sections -s %SRC% -o dist\ext4lab.exe -lshell32
if errorlevel 1 goto :err
echo OK: dist\ext4lab.exe
exit /b 0
:err
echo BUILD FAILED
exit /b 1