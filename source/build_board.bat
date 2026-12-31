@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0"
set "OUT=..\build"
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS test_board.cpp /Fo"%OUT%\test_board.obj" /Fe"%OUT%\test_board.exe"
if errorlevel 1 exit /b 1
"%OUT%\test_board.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS test_slate_hand_mask.cpp /Fo"%OUT%\test_slate_hand_mask.obj" /Fe"%OUT%\test_slate_hand_mask.exe"
if errorlevel 1 exit /b 1
"%OUT%\test_slate_hand_mask.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS pukevr.cpp /Fo"%OUT%\pukevr.obj" /link /DLL /OUT:"%OUT%\pukevr.dll"
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS pukevr_aim.cpp /Fo"%OUT%\aim.obj" /link /DLL /OUT:"%OUT%\pukevr_aim.dll" user32.lib gdi32.lib
exit /b %errorlevel%
