@echo off
rem Makes Sentinel6-CPS-<version>.exe. Run it on Windows, in the folder s6cps of the project.
rem It installs nothing and gets nothing from the Internet (see packaging\README.md).
setlocal
if "%S6_BUILD%"=="" set S6_BUILD=%USERPROFILE%\build-s6cps
if not exist "%S6_BUILD%\venv\Scripts\pyinstaller.exe" (
    echo The Python environment is not in %S6_BUILD%\venv. Do the preparations of packaging\README.md first.
    exit /b 1
)
"%S6_BUILD%\venv\Scripts\pyinstaller.exe" --noconfirm --distpath "%S6_BUILD%\dist" --workpath "%S6_BUILD%\work" "%~dp0..\s6cps.spec"
if errorlevel 1 exit /b 1
echo.
echo Made:
dir /b "%S6_BUILD%\dist\Sentinel6-CPS-*.exe"
for %%f in ("%S6_BUILD%\dist\Sentinel6-CPS-*.exe") do certutil -hashfile "%%f" SHA256
