@echo off
rem Builds ..\DpiTray.exe with MSVC (AVX2, no C runtime).  Pass "test" for a non-elevated build.
setlocal
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
set "OUT=..\DpiTray.exe"
set "UAC=level='requireAdministrator'"
set "DEF="
if /i "%~1"=="test" set "OUT=%~2" & set "UAC=level='asInvoker'" & set "DEF=/DTEST_BUILD"
cl /nologo %DEF% /W3 /O1 /Oi /arch:AVX2 /GS- /Gy /utf-8 /c dpitray.c /Fo:dpitray.obj || exit /b 1
link /nologo dpitray.obj /OUT:"%OUT%" /NODEFAULTLIB /ENTRY:Start_ /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MERGE:.rdata=.text ^
  /MANIFEST:EMBED /MANIFESTINPUT:app.manifest /MANIFESTUAC:"%UAC%" ^
  kernel32.lib user32.lib gdi32.lib shell32.lib advapi32.lib || exit /b 1
del dpitray.obj
