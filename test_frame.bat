@echo off
cd /d "%~dp0"
echo Start SteamVR and press your controller buttons for 30 seconds.
PukeVRInput.exe --test-controls
pause
