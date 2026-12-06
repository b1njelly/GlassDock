@echo off
rem Notfall: beendet GlassDock und startet den Explorer neu.
rem Danach ist die Windows-Taskbar garantiert wieder da.

echo GlassDock beenden ...
taskkill /f /im GlassDock.exe >nul 2>&1

rem Taskleisten-Einstellung ("automatisch ausblenden") auf den Stand vor GlassDock zurueck
if exist "%~dp0build\Release\GlassDock.exe" "%~dp0build\Release\GlassDock.exe" --restore-taskbar
if exist "%~dp0GlassDock.exe" "%~dp0GlassDock.exe" --restore-taskbar

echo Explorer neu starten ...
taskkill /f /im explorer.exe >nul 2>&1
timeout /t 1 /nobreak >nul
start "" explorer.exe

echo Fertig - die Taskbar sollte wieder sichtbar sein.
timeout /t 3 >nul
