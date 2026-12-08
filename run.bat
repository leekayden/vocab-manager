@echo off
setlocal
cd /d "%~dp0"

taskkill /F /IM VocabManager-dev.exe >nul 2>&1

call "%~dp0build.bat" build\VocabManager-dev.exe
if errorlevel 1 exit /b 1

start "" "%~dp0build\VocabManager-dev.exe"
endlocal
