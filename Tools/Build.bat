@echo off
rem Builds from the command line. Prints only warnings and errors.
rem   Tools\Build.bat                    the whole solution in Debug
rem   Tools\Build.bat Release            ... in Release (or Production)
rem   Tools\Build.bat Debug Game1Editor  one project and what it needs
setlocal
cd /d "%~dp0.."
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"

set "MSBUILD="
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do if not defined MSBUILD set "MSBUILD=%%i"
if not defined MSBUILD (
    echo MSBuild was not found. Install Visual Studio with C++.
    exit /b 1
)

set "TARGET=Runestone.slnx"
if not "%~2"=="" (
    set "TARGET="
    for /f "delims=" %%i in ('dir /s /b "Projects\%~2.vcxproj" "Tools\%~2.vcxproj" 2^>nul') do set "TARGET=%%i"
)
if not defined TARGET (
    echo There is no project "%~2". Run "premake5.exe vs2026" if it is new.
    exit /b 1
)
if not exist "%TARGET%" (
    echo There is no %TARGET%. Run "premake5.exe vs2026" first.
    exit /b 1
)

"%MSBUILD%" "%TARGET%" -m -v:q -nologo -p:Configuration=%CONFIG% -p:Platform=x64 "-p:SolutionDir=%CD%\\"
if errorlevel 1 (
    echo Build failed: %CONFIG% %~2
    exit /b 1
)
echo Build succeeded: %CONFIG% %~2
