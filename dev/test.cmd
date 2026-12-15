@echo off
setlocal
cd /d "%~dp0"
if not exist ".build\tests" mkdir ".build\tests"
rem Run the real hub logic with a stub for ESP32-only register sampling.
copy /y firmware\input_board\HubHotplug.h .build\tests\HubHotplug.h >nul
if errorlevel 1 exit /b 1
type nul >.build\tests\UsbDiagnostics.h
call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
for %%T in (test keyboard mouse stall) do (
    cl /nologo /utf-8 /std:c++17 /EHsc /Itests\usb /I.build\tests tests\usb\%%T.cpp /Fo:.build\tests\%%T.obj /Fe:.build\tests\%%T.exe
    if errorlevel 1 exit /b 1
    .build\tests\%%T.exe
    if errorlevel 1 exit /b 1
)
javac --release 17 -encoding UTF-8 -cp android\sdk\platforms\android-36\android.jar -d .build\tests android\src\local\phonemirror\viewer\Keymap.java tests\WireCheck.java
if errorlevel 1 exit /b 1
java -ea -cp ".build\tests;android\sdk\platforms\android-36\android.jar" local.phonemirror.viewer.WireCheck .build\tests
if errorlevel 1 exit /b 1
echo PASS USB and keymap tests
