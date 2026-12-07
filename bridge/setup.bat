@echo off
cd /d "%~dp0"
title MatrixOS Bridge setup
echo Setting up the MatrixOS Bridge (real Chrome for MatrixOS Web)...
echo.
where py >nul 2>nul
if errorlevel 1 (
  echo Python is not installed. Installing it now...
  winget install -e --id Python.Python.3.12 --accept-source-agreements --accept-package-agreements
  echo.
  echo Python is installed. Close this window and double-click setup.bat again.
  pause
  exit /b
)
py -m pip install --upgrade playwright
if errorlevel 1 goto failed
py -m playwright install chromium
if errorlevel 1 goto failed
echo.
echo All set. Now double-click start-bridge.bat, then open Web in MatrixOS.
pause
exit /b
:failed
echo.
echo Something went wrong (see above). Check your internet and try again.
pause
