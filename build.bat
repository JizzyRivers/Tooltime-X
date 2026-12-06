@echo off
rem Tooltime-X: one double-click from your ROM to Tooltime-X.iso.
rem   1. put your Home Improvement (US) ROM in this folder, named baserom.sfc
rem   2. run this file; extra arguments go to setup.py (--check, --skip-build, --rom FILE)
setlocal EnableExtensions
cd /d "%~dp0"
title Tooltime-X build
set "PY="
py -3 --version >nul 2>&1 && set "PY=py -3"
if not defined PY python --version >nul 2>&1 && set "PY=python"
if not defined PY ( echo Python 3 not found. & pause & exit /b 1 )
%PY% setup.py %*
if errorlevel 1 ( echo. & echo Build failed. & pause & exit /b 1 )
echo.
pause
