@echo off
rem Partida en red local, lado del anfitrion (P1). Ver docs/NETPLAY_GEKKONET.md
setlocal
cd /d "%~dp0"
if not exist Street_Fighter_EX2_Plus.exe echo Street_Fighter_EX2_Plus.exe is not in this folder. & pause & exit /b 1
echo You are the host (P1). Tell the other player one of these addresses:
echo.
ipconfig | findstr /c:"IPv4"
echo.
echo If Windows Firewall asks, allow access on private networks (UDP port 7845).
echo In the game, go to MODE SELECT: the match starts there, and P1 moves the menus.
echo.
pause
start "" Street_Fighter_EX2_Plus.exe --no-launcher --net-host %*
