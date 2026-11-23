@echo off
REM Upload DeadOps.sprx to the PS4. Set DEADOPS_PS4_HOST to your console's
REM address, optionally DEADOPS_PS4_HOST2 for a second one. Never fails a build.
setlocal
set "SPRX=%~1"
if "%SPRX%"=="" exit /b 0
if not exist "%SPRX%" exit /b 0
if "%DEADOPS_PS4_HOST%"=="" (
  echo [upload] DEADOPS_PS4_HOST not set - skipping
  exit /b 0
)
set "PORT=%DEADOPS_PS4_FTP_PORT%"
if "%PORT%"=="" set "PORT=2121"

for %%H in (%DEADOPS_PS4_HOST% %DEADOPS_PS4_HOST2%) do (
  echo [upload] trying %%~H ...
  curl -T "%SPRX%" --user "anonymous:" --ftp-create-dirs --disable-epsv ^
       --connect-timeout 5 --max-time 30 --silent --show-error ^
       "ftp://%%~H:%PORT%/data/DeadOps/DeadOps.sprx"
  if not errorlevel 1 (
    echo [upload] succeeded on %%~H
    exit /b 0
  )
)
echo [upload] console offline - skipping
exit /b 0
