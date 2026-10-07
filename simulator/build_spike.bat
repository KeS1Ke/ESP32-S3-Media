@echo off
rem Build the LVGL host spike with MSVC. LVGL sources come from the firmware's
rem own managed component, so the simulator renders with the same LVGL version
rem the board runs (9.2.0).
rem
rem Two cmd/MSVC details this script has to respect:
rem   * the workspace path contains a space, so every path must be quoted AND the
rem     trailing backslash of %~dp0 must be stripped -- "dir\" escapes the quote;
rem   * @rsp entries must be quoted too, or cl splits each path at the space.
setlocal
rem MSVC toolchain. BX3_VCVARS pins it; otherwise vswhere finds a VS / Build Tools
rem install. This file used to hardcode one machine's path.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not defined BX3_VCVARS if exist "%VSWHERE%" for /f "usebackq delims=" %%v in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if exist "%%v\VC\Auxiliary\Build\vcvars64.bat" set "BX3_VCVARS=%%v\VC\Auxiliary\Build\vcvars64.bat"
if not defined BX3_VCVARS (
  echo ERROR: cannot find vcvars64.bat. Install the Visual Studio C++ build tools,
  echo        or point BX3_VCVARS at it, e.g.
  echo        set BX3_VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat
  exit /b 1
)
call "%BX3_VCVARS%" >nul
set HERE=%~dp0
set HERE=%HERE:~0,-1%
for %%i in ("%HERE%\..") do set PARENT=%%~fi
if exist "%PARENT%\components\ui\src\ui_state.c" (set ROOT=%PARENT%) else (set ROOT=%PARENT%\00-build\box3_template)
if not exist "%ROOT%\components\ui\src\ui_state.c" (
  echo ERROR: cannot find the firmware tree. Looked at "%ROOT%".
  exit /b 1
)
set LVGL=%ROOT%\managed_components\lvgl__lvgl

if not exist "%HERE%\obj" mkdir "%HERE%\obj"
( for /r "%LVGL%\src" %%f in (*.c) do @echo "%%f" ) > "%HERE%\lvgl_srcs.rsp"

cl /nologo /std:c11 /O2 /W0 /MD /MP /Fe:"%HERE%\spike.exe" /Fo:"%HERE%\obj\\" ^
   /I"%HERE%" /I"%LVGL%" /I"%LVGL%\src" ^
   "%HERE%\spike_main.c" @"%HERE%\lvgl_srcs.rsp"
if errorlevel 1 exit /b 1
echo BUILD OK
