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
set /p "SURE=Is it the account of versusfcl? Write Y to deploy there, anything else to stop: "
if /i not "%SURE%"=="Y" goto other

echo.
echo [3/3] Deploying...
echo If it asks for a workers.dev subdomain, write a short name. It is for the whole account.
call npx wrangler deploy
if errorlevel 1 goto fail

echo.
echo Done. Its address is the https://....workers.dev above. Open it with /v1/ping at the end: it has to say ok=1
pause
exit /b 0

:other
echo.
echo Nothing was deployed. To go in with the other account:
echo     npx.cmd wrangler logout
echo and open deploy.cmd again. The browser has to be in the account of versusfcl.
pause
exit /b 1

:fail
echo.
echo It did not work. The reason is above.
pause
exit /b 1
