@echo off
rem Build the bundled LuaJIT as a static library with MSVC.
rem
rem Usage: build_luajit.cmd <build directory> <Debug|Release>
rem
rem msvcbuild.bat of LuaJIT builds in its source directory. To keep the
rem source tree clean, the sources are copied to the build directory first.
rem The script must run in an environment with the MSVC x64 tools (cl, lib).

setlocal

rem msvcbuild.bat starts minilua.exe and buildvm.exe from the current
rem directory by name. This variable would stop cmd.exe from finding them.
set "NoDefaultCurrentDirectoryInExePath="

set "SRC=%~dp0..\..\third_party\luajit\luajit"
set "DST=%~1"
set "CFG=%~2"

if "%DST%"=="" (
  echo build_luajit.cmd: the build directory argument is missing
  exit /b 1
)

if exist "%DST%\src\lua51.lib" (
  echo LuaJIT is up to date: %DST%\src\lua51.lib
  exit /b 0
)

where cl >nul 2>&1
if errorlevel 1 (
  echo build_luajit.cmd: cl.exe is not in PATH. Use a Developer Command Prompt.
  exit /b 1
)

robocopy "%SRC%\src" "%DST%\src" /E /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (
  echo build_luajit.cmd: cannot copy %SRC%\src
  exit /b 1
)
robocopy "%SRC%\dynasm" "%DST%\dynasm" /E /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (
  echo build_luajit.cmd: cannot copy %SRC%\dynasm
  exit /b 1
)

rem msvcbuild.bat has no option for the C runtime of a static build. The CL
rem variable adds options to each compiler call. sysbench.exe uses the DLL
rem runtime; LuaJIT must use the same one, also because ffi.C looks for C
rem library functions in the runtime that LuaJIT is linked with.
set "LJARGS=static"
set "CL=/MD"
if /i "%CFG%"=="Debug" (
  set "LJARGS=debug static"
  set "CL=/MDd"
)

pushd "%DST%\src"
call msvcbuild.bat %LJARGS%
popd

if not exist "%DST%\src\lua51.lib" (
  echo build_luajit.cmd: LuaJIT build failed
  exit /b 1
)

exit /b 0
