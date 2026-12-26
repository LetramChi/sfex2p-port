@echo off
rem Partida en red local, lado del invitado (P2). Ver docs/NETPLAY_GEKKONET.md
setlocal
cd /d "%~dp0"
if not exist Street_Fighter_EX2_Plus.exe echo Street_Fighter_EX2_Plus.exe is not in this folder. & pause & exit /b 1
set "IP="
if exist netplay-ip.txt set /p IP=<netplay-ip.txt
echo You are the guest (P2). Start the host first.
if defined IP echo Press Enter to use the last address: %IP%
set "NEW="
set /p "NEW=Host address: "
if not "%NEW%"=="" set "IP=%NEW%"
if not defined IP echo No address. & pause & exit /b 1
>netplay-ip.txt echo %IP%
start "" Street_Fighter_EX2_Plus.exe --no-launcher --net-join %IP% %*
