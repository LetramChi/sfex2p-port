@echo off
setlocal
cd /d "%~dp0"
title Deploy sfex2p to Cloudflare

where node >nul 2>nul
if errorlevel 1 (
  echo Node.js is not installed. Get the Windows Installer of the LTS version from https://nodejs.org
  pause
  exit /b 1
)

echo [1/3] Cloudflare's tools (only the first time is long)...
call npm ci --no-fund --no-audit
if errorlevel 1 goto fail

echo.
echo [2/3] Signing in to Cloudflare. If the browser opens, go in with your account and press "Allow".
call npx wrangler whoami | find /i "You are logged in" >nul
if errorlevel 1 (
  call npx wrangler login
  if errorlevel 1 goto fail
)

:account
echo.
echo ------------------------------------------------------------------
echo  This is the server of SFEX2 Plus: https://sfex2p.versusfcl.workers.dev
echo  It goes to the account of versusfcl, NOT to the one of KOF XI.
echo  The account that is open now:
echo ------------------------------------------------------------------
call npx wrangler whoami
if errorlevel 1 goto fail
echo.
set "SURE="
echo   Y = yes, it is the account of versusfcl: deploy there
echo   N = no: go in with another account
echo   Enter = stop, without deploying
set /p "SURE=Is it the account of versusfcl? [Y/N] "
if /i "%SURE%"=="Y" goto deploy
if /i "%SURE%"=="N" goto change
echo.
echo Nothing was deployed.
pause
exit /b 1

:change
echo.
echo Closing that account in this PC...
call npx wrangler logout
echo.
echo ------------------------------------------------------------------
echo  The browser remembers the account too. Before going on:
echo   1. Open https://dash.cloudflare.com in your browser.
echo   2. If it shows the account of KOF XI, sign out there.
echo   3. Sign in with the account of versusfcl.
echo  Then come back here: the page to press "Allow" opens by itself.
echo ------------------------------------------------------------------
pause
call npx wrangler login
if errorlevel 1 goto fail
goto account

:deploy
echo.
echo [3/3] Deploying...
echo If it asks for a workers.dev subdomain, write a short name. It is for the whole account.
call npx wrangler deploy
if errorlevel 1 goto fail

echo.
echo Done. Its address is the https://....workers.dev above. Open it with /v1/ping at the end: it has to say ok=1
pause
exit /b 0

:fail
echo.
echo It did not work. The reason is above.
pause
exit /b 1
