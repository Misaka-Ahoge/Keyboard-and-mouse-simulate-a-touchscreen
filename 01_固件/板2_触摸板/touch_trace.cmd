@echo off
setlocal
python -B "%~dp0touch_trace.py" %1
pause
