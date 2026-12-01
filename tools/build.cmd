@echo off
rem SPDX-License-Identifier: AGPL-3.0-only
rem Copyright (C) 2026 VerkCoding
rem
rem Configure, build and test MixDome with the Visual Studio Build Tools' compiler, CMake and Ninja.
rem   tools\build.cmd [Release^|Debug]         everything, in build\<config>: core, tests, plug-in
rem   tools\build.cmd [Release^|Debug] core    the core, its tests and tools alone, in
rem                                           build\core-<config> (the VST3 SDK is not needed)
rem The core's tests run after the build, and with the plug-in tools\activation_test, which hosts it
rem with no DAW; the plug-in's validator runs as part of the build.
rem Close every host that has MixDome loaded first: Windows keeps a loaded plug-in locked.

setlocal
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Release"
set "ROOT=%~dp0.."
set "OUT=%ROOT%\build\%CONFIG%"
set "PLUGIN=ON"
if /i "%~2"=="core" set "OUT=%ROOT%\build\core-%CONFIG%"
if /i "%~2"=="core" set "PLUGIN=OFF"
set "VSDIR=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools"
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto novs
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

cmake -S "%ROOT%" -B "%OUT%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% -DMIXDOME_BUILD_PLUGIN=%PLUGIN% || exit /b 1
cmake --build "%OUT%" || exit /b 1
ctest --test-dir "%OUT%" --output-on-failure || exit /b 1
endlocal
exit /b 0

:novs
echo Visual Studio Build Tools 2026 not found
exit /b 1
