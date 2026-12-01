@echo off
REM Build the vendored static libraries from source so a fresh clone needs no
REM prebuilt binaries. Requires the ORBIS SDK (SCE_ORBIS_SDK_DIR) and MSBuild.
setlocal
set "ROOT=%~dp0..\.."
set "MSB=msbuild"
where msbuild >nul 2>nul
if errorlevel 1 (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSB=%%i"
)

call :build liborbisrender liborbisrender liborbisrender
if errorlevel 1 exit /b 1
call :build liborbisutil liborbisutil liborbisutil
if errorlevel 1 exit /b 1
call :build minhook libMinhook libMinhook
if errorlevel 1 exit /b 1
echo [vendor] done
exit /b 0

:build
set "DIR=%~1"
set "PROJ=%~2"
set "OUT=%~3"
echo [vendor] building %PROJ% ...
"%MSB%" "%ROOT%\source\vendor\%DIR%\%PROJ%.vcxproj" /t:Build /p:Configuration=Release /p:Platform=ORBIS /m /v:minimal
if errorlevel 1 exit /b 1
copy /Y "%ROOT%\source\vendor\%DIR%\ORBIS_Release\%OUT%.a" "%ROOT%\source\vendor\lib\%OUT%.a" >nul
if errorlevel 1 exit /b 1
exit /b 0
