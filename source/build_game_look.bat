@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
cd /d "%~dp0."
if not defined XRI set "XRI=%OPENXR_INCLUDE%"
set OUT=%~dp0..\build
cl /nologo /O2 /MT /EHsc /utf-8 /I"%XRI%" test_input_delivery.cpp /Fo"%OUT%\test_input_delivery.obj" /Fe"%OUT%\test_input_delivery.exe" /link user32.lib
if errorlevel 1 exit /b 1
"%OUT%\test_input_delivery.exe"
if not "%errorlevel%"=="0" exit /b 1
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /W3 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /I"%XRI%" /Dmain=xrpres_cli_main /Fo"%OUT%\input_cli.obj" xrpresent_test.cpp
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /W3 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /I"%XRI%" /Fo"%OUT%\input_main.obj" panelrecv.cpp
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /W3 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /I"%XRI%" /Fo"%OUT%\input_wgc.obj" wgc_capture.cpp
if errorlevel 1 exit /b 1
link /nologo /OUT:"%OUT%\panelrecv.exe" /RELEASE "%OUT%\input_main.obj" "%OUT%\input_cli.obj" "%OUT%\input_wgc.obj" windowsapp.lib runtimeobject.lib d3d11.lib dxgi.lib d3dcompiler.lib winmm.lib user32.lib gdi32.lib
exit /b %errorlevel%
