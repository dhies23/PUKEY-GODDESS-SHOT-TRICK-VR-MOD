@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0."
if not defined XRI set "XRI=%OPENXR_INCLUDE%"
set OUT=%~dp0..\build
cl /nologo /O2 /MT /EHsc /utf-8 /I"%XRI%" check_runtime_profiles.cpp /Fo"%OUT%\check_runtime_profiles.obj" /Fe"%OUT%\check_runtime_profiles.exe" /link user32.lib
