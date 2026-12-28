@echo off
rem On the disk that make-disk.sh makes: builds the program from this disk, copies it to the USB disk, and starts it.
setlocal
set S6_BUILD=%USERPROFILE%\s6-build\cps
set S6_RELEASE=%~dp0release
set SRC=%S6_BUILD%\source
echo Building the new version. Please wait.
if exist "%SRC%" rmdir /S /Q "%SRC%"
if exist "%S6_BUILD%\Sentinel6-CPS-*.exe" del /Q "%S6_BUILD%\Sentinel6-CPS-*.exe"
xcopy "%~dp0src" "%SRC%" /E /I /Y /Q >nul
attrib -R "%SRC%\*" /S
call "%SRC%\packaging\windows\build-exe.bat" > "%S6_BUILD%\build.log" 2>&1
if errorlevel 1 goto bad
rmdir /S /Q "%SRC%"
for %%d in (D E F G H I) do if exist %%d:\S6CPS.TAG copy /Y "%S6_BUILD%\Sentinel6-CPS-*.exe" %%d:\ >nul
for %%f in ("%S6_BUILD%\Sentinel6-CPS-*.exe") do start "" "%%f"
echo DONE
goto end
:bad
echo STOPPED. The log is %S6_BUILD%\build.log
:end
pause
