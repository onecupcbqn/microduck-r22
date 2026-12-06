@echo off
setlocal
cd /d "%~dp0"
if exist "D:\Python38\pythonw.exe" (
  start "" "D:\Python38\pythonw.exe" "%~dp0serve.py" --open
  exit /b
)
where pythonw.exe >nul 2>nul
if not errorlevel 1 (
  start "" pythonw.exe "%~dp0serve.py" --open
  exit /b
)
py -3 "%~dp0serve.py" --open
if errorlevel 1 pause
