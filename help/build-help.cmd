@echo off
setlocal
set "HHC=C:\Program Files (x86)\HTML Help Workshop\hhc.exe"
if not exist "%HHC%" (
    echo hhc.exe not found: install HTML Help Workshop.
    exit /b 1
)
if exist ext4lab-build.chm del /q ext4lab-build.chm
"%HHC%" ext4lab.hhp
if not exist ext4lab-build.chm (
    echo BUILD FAILED
    exit /b 1
)
if not exist ..\dist mkdir ..\dist
move /y ext4lab-build.chm ..\dist\ext4lab-ru.chm >nul
if errorlevel 1 (
    echo MOVE FAILED
    exit /b 1
)
echo OK: dist\ext4lab-ru.chm
