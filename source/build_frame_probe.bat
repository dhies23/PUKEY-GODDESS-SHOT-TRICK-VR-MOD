@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0."
cl /nologo /O2 /MT /W3 /EHsc /utf-8 frame_input_probe.cpp /Fo"%~dp0..\build\frame_input_probe.obj" /Fe"%~dp0..\build\frame_input_probe.exe" /link user32.lib
exit /b %errorlevel%
