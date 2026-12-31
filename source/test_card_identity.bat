@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\build" || exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 ..\source\test_card_identity.cpp /Fe:test_card_identity.exe
if errorlevel 1 exit /b 1
test_card_identity.exe
exit /b %errorlevel%
