@echo off
rem Host unit test for the firmware captive-portal handlers (R1/R3 evidence).
rem Compiles components/wifi/src/wifi_portal.c + wifi_util.c against the test
rem shims. It is deliberately separate from build_sim.bat: this test has its
rem own main() and must never be linked into box3_sim.exe.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not defined BX3_VCVARS if exist "%VSWHERE%" for /f "usebackq delims=" %%v in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if exist "%%v\VC\Auxiliary\Build\vcvars64.bat" set "BX3_VCVARS=%%v\VC\Auxiliary\Build\vcvars64.bat"
if not defined BX3_VCVARS (
  echo ERROR: cannot find vcvars64.bat. Set BX3_VCVARS or install the C++ build tools.
  exit /b 1
)
call "%BX3_VCVARS%" >nul
set HERE=%~dp0
set HERE=%HERE:~0,-1%
for %%i in ("%HERE%\..\..\..") do set ROOT=%%~fi
if not exist "%ROOT%\components\wifi\src\wifi_portal.c" (
  echo ERROR: cannot find the firmware tree. Looked at "%ROOT%".
  exit /b 1
)
if not exist "%HERE%\obj" mkdir "%HERE%\obj"
cl /nologo /std:c11 /O2 /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS ^
   /Fe:"%HERE%\portal_unit_test.exe" /Fo:"%HERE%\obj\\" ^
   /I"%HERE%\shim" /I"%HERE%" ^
   /I"%ROOT%\components\wifi\include" /I"%ROOT%\components\wifi\src" ^
   "%HERE%\portal_unit_test.c" "%HERE%\portal_fakes.c" ^
   "%ROOT%\components\wifi\src\wifi_portal.c" "%ROOT%\components\wifi\src\wifi_util.c" ^
   "%ROOT%\components\wifi\src\wifi_plan_portal.c"
if errorlevel 1 exit /b 1
echo BUILD OK
