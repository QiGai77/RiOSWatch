@echo off
setlocal
cd /d "%~dp0"
echo RiOS Connect - choose an existing project workspace.
echo Do NOT start as Administrator.
set /p "WORKDIR=Workspace path: "
if "%WORKDIR%"=="" goto end
py -3 bridge.py --workspace "%WORKDIR%"
:end
pause
