@echo off
rem Runs the unit tests of a configuration that is built (Tools\Build.bat). The output is in Build\TestResults.
rem   Tools\Test.bat                    all tests in Debug, in three processes at a time
rem   Tools\Test.bat Release            ... in Release (or Production)
rem   Tools\Test.bat Debug "[Prefab]"   only some: a name, a tag, or anything else Catch2 takes
setlocal
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"
cd /d "%~dp0..\Projects\UnitTests"
set "EXE=..\..\Build\bin\%CONFIG%-windows-x86_64-x64\UnitTests\UnitTests.exe"
set "OUT=..\..\Build\TestResults"
if not exist "%EXE%" (
    echo The tests are not built: Tools\Build.bat %CONFIG%
    exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"
set "FAILED="

if not "%~2"=="" (
    "%EXE%" "%~2" > "%OUT%\%CONFIG%.txt" 2>&1 || set "FAILED=1"
    call :Show "%OUT%\%CONFIG%.txt"
    goto :End
)

del "%OUT%\%CONFIG%*.txt" "%OUT%\%CONFIG%*.done" >nul 2>&1
for %%i in (0 1 2) do start "" /b cmd /c ""%EXE%" "~Remote profiler commands" --shard-count 3 --shard-index %%i > "%OUT%\%CONFIG%%%i.txt" 2>&1 && (echo passed> "%OUT%\%CONFIG%%%i.done") || (echo failed> "%OUT%\%CONFIG%%%i.done")"
:Wait
ping -n 2 127.0.0.1 >nul
for %%i in (0 1 2) do if not exist "%OUT%\%CONFIG%%%i.done" goto :Wait
for %%i in (0 1 2) do (
    findstr /b "passed" "%OUT%\%CONFIG%%%i.done" >nul || set "FAILED=1"
    call :Show "%OUT%\%CONFIG%%%i.txt"
)
rem Alone, as it measures time. Production has no remote control.
if /i not "%CONFIG%"=="Production" (
    "%EXE%" "Remote profiler commands" > "%OUT%\%CONFIG%Remote.txt" 2>&1 || set "FAILED=1"
    call :Show "%OUT%\%CONFIG%Remote.txt"
)

:End
if defined FAILED (
    echo TESTS FAILED: %CONFIG%. See Build\TestResults.
    exit /b 1
)
echo Tests passed: %CONFIG%
exit /b 0

:Show
findstr /c:"FAILED:" /c:"All tests passed" /c:"test cases:" /c:"assertions:" /c:"No test" "%~1"
exit /b 0
