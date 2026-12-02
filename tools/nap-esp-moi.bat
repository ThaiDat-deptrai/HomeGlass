@echo off
rem Bam dup de nap ESP moi (xem tools\nap-esp-moi.ps1)
chcp 65001 >nul
set "SO=%~1"
if "%SO%"=="" set /p SO=So ESP (0 = trung tam, 1-250 = ESP phong):
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0nap-esp-moi.ps1" %SO%
echo.
pause
