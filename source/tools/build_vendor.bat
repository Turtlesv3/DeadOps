@echo off
REM Build the vendored static libraries from source so a fresh clone needs no
REM prebuilt binaries. Requires the ORBIS SDK (SCE_ORBIS_SDK_DIR) and MSBuild.
setlocal
set "ROOT=%~dp0.."
set "MSB=C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSB%" set "MSB=msbuild"

for %%P in (liborbisrender liborbisutil minhook) do (
  echo [vendor] building %%P ...
  "%MSB%" "%ROOT%\source\vendor\%%P\%%P.vcxproj" /t:Build /p:Configuration=Release /p:Platform=ORBIS /m /v:minimal
  if errorlevel 1 exit /b 1
  copy /Y "%ROOT%\source\vendor\%%P\ORBIS_Release\%%P.a" "%ROOT%\source\vendor\lib\%%P.a" >nul
  if errorlevel 1 exit /b 1
)
echo [vendor] done
exit /b 0