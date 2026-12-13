@echo off
setlocal EnableExtensions
chcp 1251 >nul
cd /d "%~dp0"

set "TOOL=..\dist\ext4lab.exe"
if /i "%PROCESSOR_ARCHITECTURE%"=="x86" if exist "..\dist\ext4lab-x86.exe" set "TOOL=..\dist\ext4lab-x86.exe"
if not exist "%TOOL%" set "TOOL=ext4lab.exe"

echo ============================================================
echo  Ext4Lab - демонстрация работы с образом ext4
echo  Инструмент: %TOOL%
echo ============================================================
if not exist "%TOOL%" (
    echo.
    echo Не найден ext4lab.exe. Положите папку example рядом
    echo с программой или добавьте её в PATH.
    goto :end
)

echo.
echo [1] Сведения об образе demo.ext4
"%TOOL%" info demo.ext4 || goto :err

echo.
echo [2] Подробный список корня
"%TOOL%" ls demo.ext4 / -l || goto :err

echo.
echo [3] Дерево каталогов
"%TOOL%" tree demo.ext4 / || goto :err

echo.
echo [4] Рабочая копия: оригинал demo.ext4 не изменяется
if exist _work rmdir /s /q _work
mkdir _work
copy /y demo.ext4 _work\work.img >nul
"%TOOL%" info _work\work.img || goto :err

echo.
echo [5] Извлекаем каталог /docs на диск
"%TOOL%" get _work\work.img /docs _work\docs -r || goto :err
echo     Содержимое _work\docs:
dir /b _work\docs
echo     Содержимое _work\docs\sub:
dir /b _work\docs\sub

echo.
echo [6] Удаляем каталог /docs вместе с содержимым
"%TOOL%" rm _work\work.img /docs -r || goto :err
"%TOOL%" tree _work\work.img / || goto :err

echo.
echo [7] Удаляем индексированный каталог /bigdir
"%TOOL%" rm _work\work.img /bigdir -r || goto :err
"%TOOL%" ls _work\work.img / || goto :err

echo.
echo [8] Проверка структуры после удалений
"%TOOL%" check _work\work.img || goto :err

echo.
echo [9] Упаковка образа в sparse
"%TOOL%" sparsify _work\work.img _work\work.sparse.img || goto :err
"%TOOL%" info _work\work.sparse.img || goto :err

echo.
echo [10] Удаление из sparse-образа невозможно - ожидаемый отказ
"%TOOL%" rm _work\work.sparse.img /hello.txt
echo      Код возврата: %errorlevel% (так и должно быть)

echo.
echo Готово. Результаты работы - в папке _work.
goto :end

:err
echo.
echo ОШИБКА. Код возврата: %errorlevel%
echo Сценарий остановлен.

:end
if /i not "%~1"=="-y" pause
endlocal
