@echo off
title JSU-MIRAGE v2.0 Derleyici
color 0B

if not exist "..\build" mkdir "..\build"

echo [1/4] MirageUI.exe (64-bit Kontrol Merkezi) derleniyor...
g++.exe MirageUI.cpp -o ..\build\MirageUI.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32 -lshell32 -ladvapi32 -lcomdlg32 -static-libgcc

echo [2/4] MirageHook64.dll (64-bit GDI+DXGI Kanca Cekirdegi) derleniyor...
g++.exe MirageHook.cpp -o ..\build\MirageHook64.dll -shared -std=c++17 -O2 -DUNICODE -D_UNICODE -static -lgdi32 -luser32

echo [3/4] DummyAgent.exe (64-bit Test Tezgahi) derleniyor...
g++.exe DummyAgent.cpp -o ..\build\DummyAgent.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32

echo [4/4] 32-bit hedef bilesenler kontrol ediliyor (MirageHook32.dll)...
g++.exe MirageHook.cpp -o ..\build\MirageHook32.dll -shared -m32 -std=c++17 -O2 -DUNICODE -D_UNICODE -static -lgdi32 -luser32 >nul 2>&1
if %errorlevel% equ 0 (
    echo       -> Basarili: MirageHook32.dll olusturuldu!
    g++.exe DummyAgent.cpp -o ..\build\DummyAgent32.exe -m32 -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32 >nul 2>&1
) else (
    echo       -> Bilgi: Kurulum sadece 64-bit destekliyor, 32-bit adimi atlandi.
)

echo.
echo ====================================================
echo Derleme tamamlandi! Dosyalar 'build' klasorunde.
echo ====================================================
pause