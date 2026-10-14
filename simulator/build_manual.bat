@echo off
rem build_manual.bat - same compile+link as build_sim.bat step [2/2], but sets the
rem MSVC/SDK environment directly instead of calling vcvars64.bat (which needs
rem reg.exe, blocked by the agent sandbox policy). LVGL is NOT rebuilt here:
rem obj\lvgl.lib must already exist (touch it if build_sim.bat wants to redo it).
setlocal
rem Fallback for environments where vcvars64.bat cannot run (it needs reg.exe, which
rem a restricted sandbox may block). Override MSVC / SDK / SDKV if yours live elsewhere.
if not defined MSVC set "MSVC=D:\VS Build Tools\VC\Tools\MSVC\14.51.36231"
if not defined SDK  set "SDK=C:\Program Files (x86)\Windows Kits\10"
if not defined SDKV set "SDKV=10.0.26100.0"
set "PATH=%MSVC%\bin\Hostx64\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%SDK%\Include\%SDKV%\ucrt;%SDK%\Include\%SDKV%\um;%SDK%\Include\%SDKV%\shared;%SDK%\Include\%SDKV%\winrt"
set "LIB=%MSVC%\lib\x64;%SDK%\Lib\%SDKV%\um\x64;%SDK%\Lib\%SDKV%\ucrt\x64"
set HERE=%~dp0
set HERE=%HERE:~0,-1%
for %%i in ("%HERE%\..") do set PARENT=%%~fi
if exist "%PARENT%\components\ui\src\ui_state.c" (set ROOT=%PARENT%) else (set ROOT=%PARENT%\00-build\box3_template)
if not exist "%ROOT%\components\ui\src\ui_state.c" (
  echo ERROR: cannot find the firmware tree. Looked at "%ROOT%".
  exit /b 1
)
set LVGL=%ROOT%\managed_components\lvgl__lvgl

if not exist "%HERE%\obj\lvgl.lib" (
  echo obj\lvgl.lib missing - run build_sim.bat once in a normal terminal
  exit /b 1
)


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
   "%ROOT%\components\media\third_party\pngle\pngle.c" ^
   "%ROOT%\components\media\third_party\pngle\miniz.c" ^
   "%ROOT%\components\media\third_party\tjpgd\tjpgd.c" ^
   "%HERE%\obj\lvgl.lib" winmm.lib
if errorlevel 1 exit /b 1
echo BUILD OK
