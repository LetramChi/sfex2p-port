@echo off
rem Mide el rollback en este PC con la ultima repeticion guardada (docs/NETPLAY_GEKKONET.md).
rem Copiar junto a Street_Fighter_EX2_Plus.exe y ejecutar; el resultado queda en rollback-result.txt
setlocal
cd /d "%~dp0"
if not exist Street_Fighter_EX2_Plus.exe echo Copy this file next to Street_Fighter_EX2_Plus.exe & pause & exit /b 1
set "REPLAY=%~1"
if not defined REPLAY for /f "delims=" %%f in ('dir /b /s /a-d /o-d *.psxrpl 2^>nul') do if not defined REPLAY set "REPLAY=%%f"
if not defined REPLAY echo No replays found. Record a fight first, or drop a .psxrpl file on this one. & pause & exit /b 1
del rollback-result.txt 2>nul
echo %COMPUTERNAME% - %PROCESSOR_IDENTIFIER% - %NUMBER_OF_PROCESSORS% threads> rollback-result.txt
echo %REPLAY%>> rollback-result.txt
echo The same fight will play 5 times. Do not touch the keyboard or the mouse.
call :run --rollback-stress 1
call :run --rollback-stress 3
call :run --rollback-stress 5
call :run --rollback-stress 7
call :run --rollback-test 7
findstr /c:"OpenGL" /c:"adelantado" sfex_port.log >> rollback-result.txt
type rollback-result.txt
echo.
echo Done: send rollback-result.txt
pause
exit /b 0

:run
echo %1 %2
start "" /wait Street_Fighter_EX2_Plus.exe --no-launcher --replay "%REPLAY%" %1 %2
exit /b 0
