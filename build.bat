@echo off
setlocal
cd /d "%~dp0"

rem Locate Visual Studio via vswhere, with a fallback to the known path.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSDIR if exist "%ProgramFiles%\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat" set "VSDIR=%ProgramFiles%\Microsoft Visual Studio\18\Insiders"
if not defined VSDIR (
    echo Could not find Visual Studio with C++ build tools. Install the "Desktop development with C++" workload.
    exit /b 1
)

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo Failed to initialize the MSVC environment.
    exit /b 1
)

if not exist build mkdir build

set "VER_DEFS="
if defined APP_VERSION_MAJOR if defined APP_VERSION_MINOR if defined APP_VERSION_PATCH (
    set "VER_DEFS=/DAPP_VERSION_MAJOR=%APP_VERSION_MAJOR% /DAPP_VERSION_MINOR=%APP_VERSION_MINOR% /DAPP_VERSION_PATCH=%APP_VERSION_PATCH%"
)

rc /nologo %VER_DEFS% /fo build\resource.res src\vocabmanager.rc
if errorlevel 1 exit /b 1

set "OUT_EXE=%~1"
if not defined OUT_EXE set "OUT_EXE=VocabManager.exe"

cl /nologo /std:c++17 /utf-8 /W3 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN %VER_DEFS% ^
    /Fo"build/" src\main.cpp src\app.cpp src\api.cpp src\config.cpp src\exports.cpp src\json.cpp src\updater.cpp ^
    build\resource.res ^
    /link /SUBSYSTEM:WINDOWS /OUT:"%OUT_EXE%" ^
    user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib winhttp.lib advapi32.lib shlwapi.lib ole32.lib bcrypt.lib

if errorlevel 1 (
    echo Build failed.
    exit /b 1
)
echo Build succeeded: %OUT_EXE%
endlocal
