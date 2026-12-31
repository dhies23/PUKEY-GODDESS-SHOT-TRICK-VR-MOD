@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0..\build"
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS ..\source\test_spatial.cpp /link d3d11.lib d3dcompiler.lib
if errorlevel 1 exit /b 1
test_spatial.exe
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS ..\source\test_fam.cpp
if errorlevel 1 exit /b 1
test_fam.exe
