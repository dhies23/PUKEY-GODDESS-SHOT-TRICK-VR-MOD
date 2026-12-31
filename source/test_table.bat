@echo off
setlocal EnableDelayedExpansion
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\build" || exit /b 1
for %%i in (test_table test_near_targets test_props) do (
    cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS ..\source\%%i.cpp /Fe:%%i.exe
    if not "!errorlevel!"=="0" exit /b 1
    %%i.exe
    if not "!errorlevel!"=="0" exit /b 1
)

cl /nologo /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /DPVR_PAIR_REPLAY /LD ..\source\test_table.cpp /Fo:test_pair_bridge.obj /Fe:test_pair_bridge.dll
if errorlevel 1 exit /b 1
python ..\test_selection.py --pair
if errorlevel 1 exit /b 1
