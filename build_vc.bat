@echo off
@setlocal enableextensions
cd /d "%~dp0"

rem Builds NapWall (Release x64) with Visual Studio 2026 or 2022.
rem Output: bin\64\NapWall.exe. Needs internet once to restore the NuGet package.

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

if not exist "%VSWHERE%" (
	echo Visual Studio not found...
	goto end
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%i"

if not defined MSBUILD (
	echo MSBuild not found...
	goto end
)

rem VS 2026 (18.x) ships toolset v145, VS 2022 (17.x) ships v143
set "TOOLSET=v143"
for /f "usebackq tokens=1 delims=." %%v in (`"%VSWHERE%" -latest -property installationVersion`) do if "%%v"=="18" set "TOOLSET=v145"

"%MSBUILD%" simplewall.vcxproj -restore -p:RestorePackagesConfig=true -p:Configuration=Release -p:Platform=x64 -p:PlatformToolset=%TOOLSET% "-p:OutDir=%~dp0bin\64\\" "-p:SolutionDir=%~dp0\" -verbosity:minimal -nologo
if %ERRORLEVEL% neq 0 goto end

echo.
echo Built bin\64\NapWall.exe
echo To make the installer: powershell -ExecutionPolicy Bypass -File installer\build_installer.ps1

:end

pause
