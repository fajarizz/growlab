@echo off
setlocal
if not exist "%~dp0.local-client\Growtopia.exe" (
    echo The workspace client is missing from .local-client.
    pause
    exit /b 1
)
cd /d "%~dp0.local-client"
start "" /d "%~dp0.local-client" "%~dp0.local-client\Growtopia.exe"
exit /b %ERRORLEVEL%
