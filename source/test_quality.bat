@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\build"
if not defined XRI set "XRI=%OPENXR_INCLUDE%"
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /I"%XRI%" ..\source\test_quality.cpp ..\source\wgc_capture.cpp /Fe:test_quality.exe /link windowsapp.lib runtimeobject.lib d3d11.lib dxgi.lib d3dcompiler.lib winmm.lib user32.lib gdi32.lib
if errorlevel 1 exit /b 1
test_quality.exe %*
exit /b %errorlevel%
