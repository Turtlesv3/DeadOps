@echo off
REM Upload the built SPRX to the PS4 after a successful build.
REM Settings come from upload_local.conf next to this script (gitignored), or
REM from DEADOPS_PS4_HOST / DEADOPS_PS4_HOST2 / DEADOPS_PS4_FTP_PORT.
REM With no console configured the step is a no-op, so a fresh clone builds fine.
setlocal
set "SPRX=%~1"
if "%SPRX%"=="" exit /b 0
if not exist "%SPRX%" (
  echo [upload] ERROR: SPRX not found: %SPRX%
  exit /b 1
)

set "HOST1=%DEADOPS_PS4_HOST%"
set "HOST2=%DEADOPS_PS4_HOST2%"
set "PORT=%DEADOPS_PS4_FTP_PORT%"

set "CONF=%~dp0upload_local.conf"
if exist "%CONF%" (
  for /f "usebackq tokens=1,* delims==" %%A in ("%CONF%") do (
    if /i "%%A"=="HOST"  if not defined HOST1 set "HOST1=%%B"
    if /i "%%A"=="HOST2" if not defined HOST2 set "HOST2=%%B"
    if /i "%%A"=="PORT"  if not defined PORT  set "PORT=%%B"
  )
)
if not defined PORT set "PORT=2121"
if not defined HOST1 (
  echo [upload] no console configured - skipping
  exit /b 0
)

for %%H in (%HOST1% %HOST2%) do (
  echo [upload] trying %%~H ...
  curl -T "%SPRX%" --user "anonymous:" --ftp-create-dirs --disable-epsv ^
       --connect-timeout 5 --max-time 30 --silent --show-error ^
       "ftp://%%~H:%PORT%/data/DeadOps/DeadOps.sprx"
  if errorlevel 1 goto :next_host

  REM Ship the GUI assets alongside the module.
  for %%F in ("%~dp0..\..\assets\*.png") do (
    curl -T "%%~fF" --user "anonymous:" --ftp-create-dirs --disable-epsv ^
         --connect-timeout 5 --max-time 30 --silent --show-error ^
         "ftp://%%~H:%PORT%/data/DeadOps/assets/%%~nxF"
  )
  for %%F in ("%~dp0..\..\sfx\*.wav") do (
    curl -T "%%~fF" --user "anonymous:" --ftp-create-dirs --disable-epsv ^
         --connect-timeout 5 --max-time 30 --silent --show-error ^
         "ftp://%%~H:%PORT%/data/DeadOps/sfx/%%~nxF"
  )
  echo [upload] succeeded on %%~H
  exit /b 0
  :next_host
)
echo [upload] ERROR: all configured hosts failed
exit /b 1
