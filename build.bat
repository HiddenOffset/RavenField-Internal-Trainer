@echo off
rem Builds the trainer without opening Visual Studio.
rem   build.bat            Release x64 (default)
rem   build.bat Debug      Debug x64
rem   build.bat Release rebuild
setlocal
set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Release
set TARGET=Build
if /i "%~2"=="rebuild" set TARGET=Rebuild

set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -prerelease -find "MSBuild\**\Bin\MSBuild.exe"`) do set MSBUILD=%%i
if not defined MSBUILD (
    echo MSBuild not found. Is Visual Studio installed?
    exit /b 1
)

"%MSBUILD%" "%~dp0RavenFieldInternal.vcxproj" -t:%TARGET% -p:Configuration=%CONFIG% -p:Platform=x64 -m -v:minimal -nologo
if errorlevel 1 (
    echo.
    echo BUILD FAILED. If it says it cannot open the .dll, the trainer is still injected: press END in game, then build again.
    exit /b 1
)
echo.
echo Built x64\%CONFIG%\RavenFieldInternal.dll
