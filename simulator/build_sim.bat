@echo off
rem Build the BOX3 host simulator: the firmware's real UI + LVGL 9.2 + the real
rem picture/text/audio decoders, plus this directory's board/media/speaker
rem stand-ins (host_board.c, host_media.c, host_audio.c).
rem
rem Notes:
rem   * the workspace path contains a space: strip %~dp0's trailing backslash and
rem     quote every path, including @rsp entries;
rem   * /FI sim_vfs_prefix.h maps the firmware's "/sdcard/..." opens into this
rem     folder's sdcard/ (sim_vfs.c undefines it for its own fopen).
rem     It is deliberately NOT applied to LVGL, which has its own file APIs;
rem   * LVGL is compiled once into obj\lvgl.lib, so editing simulator or firmware
rem     code relinks in seconds instead of rebuilding 300 LVGL objects;
rem   * that cache keys on the library's timestamp, so lv_conf.h is checked here
rem     explicitly: a stale lv_conf.h silently keeps the old LVGL configuration
rem     (how LV_DEF_REFR_PERIOD=16 once failed to take effect). Changing files
rem     inside managed_components\lvgl__lvgl\src still needs BX3_LVGL_REBUILD=1
rem     or deleting obj\lvgl.lib by hand.
rem   * the firmware tree is found relative to this script, so this folder can be
rem     moved or renamed without editing the script. Two layouts are supported:
rem     <repo>\simulator (firmware tree = this script's parent) and
rem     <workspace>\simulator sitting beside <workspace>\00-build\box3_template.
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

rem Rebuild LVGL when the library is missing, when lv_conf.h is newer than it, or when
rem BX3_LVGL_REBUILD=1 is set. dir /o-d lists newest first, so the first name printed
rem is the newer of the two files. ASCII only in this file: cmd decodes it in the OEM
rem code page and non-ASCII comment bytes get split into stray commands.
set NEED_LVGL=0
if not exist "%HERE%\obj\lvgl.lib" (
  set NEED_LVGL=1
) else if defined BX3_LVGL_REBUILD (
  set NEED_LVGL=1
) else (
  for /f "delims=" %%i in ('dir /b /o-d "%HERE%\lv_conf.h" "%HERE%\obj\lvgl.lib" 2^>nul') do (
    if /i "%%i"=="lv_conf.h" set NEED_LVGL=1
    goto :lvgl_done
  )
)
:lvgl_done

if "%NEED_LVGL%"=="1" (
  echo [1/2] compiling LVGL into obj\lvgl.lib ...
  if not exist "%HERE%\obj\lvgl" mkdir "%HERE%\obj\lvgl"
  ( for /r "%LVGL%\src" %%f in (*.c) do @echo "%%f" ) > "%HERE%\lvgl_srcs.rsp"
  cl /nologo /std:c11 /O2 /W0 /MD /MP /c /Fo:"%HERE%\obj\lvgl\\" ^
     /I"%HERE%" /I"%LVGL%" /I"%LVGL%\src" @"%HERE%\lvgl_srcs.rsp" > "%HERE%\build-lvgl.log" 2>&1
  if errorlevel 1 (
    echo LVGL build failed, see build-lvgl.log
    exit /b 1
  )
  lib /nologo /OUT:"%HERE%\obj\lvgl.lib" "%HERE%\obj\lvgl\*.obj" > nul
  if errorlevel 1 exit /b 1
)

echo [2/2] compiling simulator and firmware sources ...

rem /W3 is on for these sources: at /W0 MSVC silently assumes an undeclared
rem function returns int, which truncated heap pointers to 32 bits once already.
rem /utf-8 matches how GCC compiles the same sources on the board and drops the
rem C4819 code-page warnings for their Chinese comments.
rem _CRT_SECURE_NO_WARNINGS silences only the sscanf/fopen deprecation notices.
rem The remaining C4267 (size_t -> int) notices come from the firmware and
rem third-party decoders, which the xtensa build compiles with its own flag set.
rem ui_settings.c: Plan A forward stub; still listed in components/ui/CMakeLists.txt
cl /nologo /std:c11 /O2 /W3 /MD /MP /Zi /utf-8 /D_CRT_SECURE_NO_WARNINGS ^
   /Fe:"%HERE%\box3_sim.exe" /Fo:"%HERE%\obj\\" ^
   /Fm:"%HERE%\box3_sim.map" /Fd:"%HERE%\box3_sim.pdb" /DEBUG ^
   /FI"%HERE%\sim_vfs_prefix.h" ^
   /I"%HERE%" /I"%HERE%\shim" /I"%HERE%\host" ^
   /I"%LVGL%" /I"%LVGL%\src" ^
   /I"%ROOT%\components\plan_monitor\include" /I"%HERE%\third_party\cJSON" /I"%ROOT%\components\ui\include" /I"%ROOT%\components\ui\src" /I"%ROOT%\components\wifi\include" /I"%ROOT%\components\settings_store\include" ^
   /I"%ROOT%\components\board\include" ^
   /I"%ROOT%\components\media\include" /I"%ROOT%\components\media\src" ^
   /I"%ROOT%\components\media\third_party" ^
   /I"%ROOT%\components\media\third_party\tjpgd" ^
   /I"%ROOT%\components\media\third_party\pngle" ^
   /I"%ROOT%\components\media\third_party\font" ^
   /I"%ROOT%\components\camera\include" /I"%HERE%\include" ^
   "%HERE%\host\sim_main.c" "%HERE%\host\host_board.c" "%HERE%\host\host_media.c" ^
   "%HERE%\host\host_camera.c" ^
   "%HERE%\host\host_audio.c" ^
   "%HERE%\host\host_platform.c" "%HERE%\sim_vfs.c" "%HERE%\host_assets.c" ^
   "%ROOT%\components\ui\src\ui_state.c" "%ROOT%\components\ui\src\ui_widgets.c" ^
   "%ROOT%\components\ui\src\ui_menu.c" "%ROOT%\components\ui\src\ui_home.c" ^
   "%ROOT%\components\ui\src\ui_gallery.c" "%ROOT%\components\ui\src\ui_audio.c" ^
   "%ROOT%\components\ui\src\ui_camera.c" "%ROOT%\components\ui\src\ui_settings.c" ^
   "%ROOT%\components\media\src\camera_control.c" ^
   "%ROOT%\components\ui\src\ui_wifi.c" ^
   "%HERE%\host\host_wifi.c" "%HERE%\host\host_wifi_portal.c" "%HERE%\host\host_settings_store.c" ^
   "%ROOT%\components\wifi\src\wifi_plan_portal.c" "%ROOT%\components\wifi\src\wifi_util.c" ^
   "%ROOT%\components\wifi\src\wifi_control.c" "%ROOT%\components\settings_store\src\settings_control.c" ^
   "%ROOT%\components\ui\src\ui_plans.c" "%ROOT%\components\ui\src\ui_usage.c" ^
   "%ROOT%\components\plan_monitor\src\plan_control.c" "%ROOT%\components\plan_monitor\src\opencode_go_parse.c" ^
   "%HERE%\host\host_plan_monitor.c" "%HERE%\host\host_usage_store.c" "%HERE%\third_party\cJSON\cJSON.c" ^
   "%ROOT%\components\ui\src\ui_shell.c" ^
   "%ROOT%\components\media\src\picture.c" "%ROOT%\components\media\src\text_draw.c" ^
   "%ROOT%\components\media\src\audio_dec.c" ^
   "%ROOT%\components\media\src\media_command_queue.c" ^
   "%ROOT%\components\media\third_party\pngle\pngle.c" ^
   "%ROOT%\components\media\third_party\pngle\miniz.c" ^
   "%ROOT%\components\media\third_party\tjpgd\tjpgd.c" ^
   "%HERE%\obj\lvgl.lib" winmm.lib
if errorlevel 1 exit /b 1
echo BUILD OK
