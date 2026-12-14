@echo off
cd /d "%~dp0"
echo Checking OpenXR bindings only. Zero means accepted.
build\check_runtime_profiles.exe
pause
