@echo off
cd /d "%~dp0"
setlocal
set "PYTHONPATH=%~dp0.deps;%PYTHONPATH%"
python -B -c "import av, PIL, cryptography, tkinter" 2>nul
if errorlevel 1 (
    echo Installing viewer dependencies in this project...
    python -m pip install --target "%~dp0.deps" -r "%~dp0requirements.txt"
    if errorlevel 1 goto failed
)
python -B viewer.py
if errorlevel 1 goto failed
exit /b 0
:failed
echo The viewer could not start. Check Python and the error above.
pause
exit /b 1
