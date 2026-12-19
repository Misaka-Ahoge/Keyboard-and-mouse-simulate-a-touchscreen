@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
if not exist ".build\tests" mkdir ".build\tests"
rem Run the real hub logic with a stub for ESP32-only register sampling.
copy /y firmware\input_board\HubHotplug.h .build\tests\HubHotplug.h >nul
if not "!errorlevel!"=="0" exit /b 1
type nul >.build\tests\UsbDiagnostics.h
call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul
if not "!errorlevel!"=="0" exit /b 1
for %%T in (test keyboard mouse stall) do (
    cl /nologo /utf-8 /std:c++17 /EHsc /Itests\usb /I.build\tests tests\usb\%%T.cpp /Fo:.build\tests\%%T.obj /Fe:.build\tests\%%T.exe
    if not "!errorlevel!"=="0" exit /b 1
    .build\tests\%%T.exe
    if not "!errorlevel!"=="0" exit /b 1
)
rem Compile the real sketch with host USB, time, storage and BLE substitutes.
copy /y firmware\touch_board\touch_board.ino .build\tests\touch_board.inc >nul
if not "!errorlevel!"=="0" exit /b 1
cl /nologo /utf-8 /std:c++17 /EHsc /Itests\touch /I.build\tests /Ifirmware\touch_board tests\touch\owners.cpp /Fo:.build\tests\owners.obj /Fe:.build\tests\owners.exe
if not "!errorlevel!"=="0" exit /b 1
javac --release 17 -encoding UTF-8 -cp android\sdk\platforms\android-36\android.jar -d .build\tests android\src\local\phonemirror\viewer\Keymap.java tests\WireCheck.java
if not "!errorlevel!"=="0" exit /b 1
java -ea -cp ".build\tests;android\sdk\platforms\android-36\android.jar" local.phonemirror.viewer.WireCheck .build\tests
if not "!errorlevel!"=="0" exit /b 1
javac --release 17 -encoding UTF-8 -d .build\tests shared\UsbPreset.java cursor\src\local\phonemirror\cursor\CursorSpeed.java cursor\src\local\phonemirror\cursor\CursorWire.java tests\CursorSpeedCheck.java
if not "!errorlevel!"=="0" exit /b 1
java -ea -cp .build\tests local.phonemirror.cursor.CursorSpeedCheck write
if not "!errorlevel!"=="0" exit /b 1
.build\tests\owners.exe
if not "!errorlevel!"=="0" exit /b 1
java -ea -cp .build\tests local.phonemirror.cursor.CursorSpeedCheck
if not "!errorlevel!"=="0" exit /b 1
echo PASS USB, touch, keymap and cursor tests
