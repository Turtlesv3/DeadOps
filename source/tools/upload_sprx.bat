@echo off
REM Upload DeadOps.sprx to the PS4, trying each known console IP in turn.
REM Never fails the build if the console is offline.
setlocal
set "SPRX=%~1"
if "%SPRX%"=="" exit /b 0
if not exist "%SPRX%" exit /b 0

for %%H in (10.0.0.240 10.0.0.153) do (
  echo [upload] trying %%~H ...
  curl -T "%SPRX%" --user "anonymous:" --ftp-create-dirs --disable-epsv ^
       --connect-timeout 5 --max-time 30 --silent --show-error ^
       "ftp://%%~H:2121/data/DeadOps/DeadOps.sprx"
  if not errorlevel 1 (
    echo [upload] succeeded on %%~H
    exit /b 0
  )
)
echo [upload] console offline - skipping
exit /b 0
