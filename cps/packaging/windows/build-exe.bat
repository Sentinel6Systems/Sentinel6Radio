@echo off
rem Makes Sentinel6-CPS-<version>.exe. Run it on Windows, in the folder s6cps of the project.
rem It installs nothing and gets nothing from the Internet (see packaging\README.md).
setlocal
if "%S6_BUILD%"=="" set S6_BUILD=%USERPROFILE%\s6-build\cps
if "%S6_TOOLS%"=="" set S6_TOOLS=%USERPROFILE%\s6-build\tools
set PY=%S6_TOOLS%\cps-python\Scripts\python.exe
set WORK=%S6_BUILD%\exe-work
if not exist "%PY%" (
    echo The Python environment is not in %S6_TOOLS%\cps-python. Do the preparations of packaging\README.md first.
    exit /b 1
)
rem PyInstaller refuses to run from a system folder.
cd /d "%~dp0..\.."
if exist "%WORK%" rmdir /S /Q "%WORK%"
"%PY%" -m PyInstaller --noconfirm --distpath "%WORK%\dist" --workpath "%WORK%\pyinstaller" "%~dp0..\s6cps.spec"
if errorlevel 1 exit /b 1
move /Y "%WORK%\dist\Sentinel6-CPS-*.exe" "%S6_BUILD%" >nul
if errorlevel 1 exit /b 1
rmdir /S /Q "%WORK%"
echo.
echo Made:
dir /b "%S6_BUILD%\Sentinel6-CPS-*.exe"
for %%f in ("%S6_BUILD%\Sentinel6-CPS-*.exe") do certutil -hashfile "%%f" SHA256
