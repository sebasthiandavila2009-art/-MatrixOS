@echo off
cd /d "%~dp0"
title MatrixOS Bridge
echo MatrixOS Bridge: keep this window open while you use Web in MatrixOS.
echo.
py matrix_bridge.py
echo.
echo The bridge stopped.
pause
