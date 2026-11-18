@echo off
setlocal
cd /d "%~dp0"
if exist "%~dp0.cache\runtime\bun-windows-x64\bun.exe" (
    set "PATH=%~dp0.cache\runtime\bun-windows-x64;%PATH%"
)
where bun >nul 2>&1
if errorlevel 1 (
    echo Bun is missing. Install Bun or restore the project runtime in .cache\runtime.
    pause
    exit /b 1
)
bun run start:local
set "SERVER_EXIT_CODE=%ERRORLEVEL%"
if not "%SERVER_EXIT_CODE%"=="0" pause
exit /b %SERVER_EXIT_CODE%
