#!/usr/bin/env bash
# Build the BOX3 host simulator on Linux (gcc/clang): real components/ui + LVGL 9.2
# + picture/text/audio decoders + host_*.c shims. Mirrors build_sim.bat.
#
# Usage:
#   ./build_sim.sh              # incremental; rebuilds LVGL if missing/stale
#   BX3_LVGL_REBUILD=1 ./build_sim.sh
#
# Output: ./box3_sim
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
PARENT="$(cd "$HERE/.." && pwd)"
if [[ -f "$PARENT/components/ui/src/ui_state.c" ]]; then
  ROOT="$PARENT"
elif [[ -f "$PARENT/00-build/box3_template/components/ui/src/ui_state.c" ]]; then
  ROOT="$PARENT/00-build/box3_template"
else
  echo "ERROR: cannot find the firmware tree under $PARENT" >&2
  exit 1
fi

LVGL="$ROOT/managed_components/lvgl__lvgl"
if [[ ! -f "$LVGL/lvgl.h" ]]; then
  echo "ERROR: LVGL not found at $LVGL" >&2
  echo "  Clone it, e.g.:" >&2
  echo "  git clone --depth 1 --branch v9.2.0 https://github.com/lvgl/lvgl.git \"$LVGL\"" >&2
  echo "  Or run: idf.py reconfigure  (ESP-IDF component manager)" >&2
  exit 1
fi

CC="${CC:-gcc}"
CFLAGS_COMMON=(-std=gnu11 -O2 -Wall -Wno-unused-parameter -Wno-sign-compare -Wno-format-truncation
  -D_GNU_SOURCE -pthread
  -I"$HERE" -I"$HERE/shim" -I"$HERE/host"
  -I"$LVGL" -I"$LVGL/src"
  -I"$ROOT/components/plan_monitor/include" -I"$HERE/third_party/cJSON"
  -I"$ROOT/components/ui/include" -I"$ROOT/components/ui/src" -I"$ROOT/components/wifi/include" -I"$ROOT/components/settings_store/include"
  -I"$ROOT/components/board/include"
  -I"$ROOT/components/media/include" -I"$ROOT/components/media/src"
  -I"$ROOT/components/media/third_party"
  -I"$ROOT/components/media/third_party/tjpgd"
  -I"$ROOT/components/media/third_party/pngle"
  -I"$ROOT/components/media/third_party/font")
# Prefer firmware camera.h when 艾拉 lands it; otherwise simulator/include/camera.h.
if [[ -f "$ROOT/components/camera/include/camera.h" ]]; then
  CFLAGS_COMMON+=(-I"$ROOT/components/camera/include")
fi
CFLAGS_COMMON+=(-I"$HERE/include")

mkdir -p "$HERE/obj/lvgl"

NEED_LVGL=0
if [[ ! -f "$HERE/obj/liblvgl.a" ]]; then
  NEED_LVGL=1
elif [[ -n "${BX3_LVGL_REBUILD:-}" ]]; then
  NEED_LVGL=1
elif [[ "$HERE/lv_conf.h" -nt "$HERE/obj/liblvgl.a" ]]; then
  NEED_LVGL=1
fi

if [[ "$NEED_LVGL" == "1" ]]; then
  echo "[1/2] compiling LVGL into obj/liblvgl.a ..."
  mapfile -t LVGL_SRCS < <(find "$LVGL/src" -name '*.c' | sort)
  if [[ ${#LVGL_SRCS[@]} -eq 0 ]]; then
    echo "ERROR: no LVGL sources under $LVGL/src" >&2
    exit 1
  fi
  rm -rf "$HERE/obj/lvgl"
  mkdir -p "$HERE/obj/lvgl"
  : >"$HERE/build-lvgl.log"
  i=0
  for src in "${LVGL_SRCS[@]}"; do
    base="$(basename "$src" .c)"
    # Disambiguate duplicate basenames across subdirs
    rel="${src#"$LVGL/src/"}"
    objname="${rel//\//__}.o"
    "$CC" "${CFLAGS_COMMON[@]}" -c "$src" -o "$HERE/obj/lvgl/$objname" \
      >>"$HERE/build-lvgl.log" 2>&1 &
    i=$((i+1))
    if (( i % $(nproc) == 0 )); then wait; fi
  done
  wait
  OBJ_COUNT=$(find "$HERE/obj/lvgl" -name '*.o' | wc -l)
  if [[ "$OBJ_COUNT" -eq 0 ]]; then
    echo "LVGL build failed, see build-lvgl.log" >&2
    exit 1
  fi
  if grep -E 'error:' "$HERE/build-lvgl.log" >/dev/null 2>&1; then
    echo "LVGL build had errors, see build-lvgl.log" >&2
    tail -40 "$HERE/build-lvgl.log" >&2
    exit 1
  fi
  rm -f "$HERE/obj/liblvgl.a"
  ar rcs "$HERE/obj/liblvgl.a" "$HERE/obj/lvgl"/*.o
  echo "  LVGL objects: $OBJ_COUNT"
fi

echo "[2/2] compiling simulator and firmware sources ..."
AUDIO_SRC="$HERE/host/host_audio_stub.c"
if [[ "$(uname -s)" == "MINGW"* ]] || [[ "$(uname -s)" == "MSYS"* ]] || [[ "$(uname -s)" == CYGWIN* ]]; then
  AUDIO_SRC="$HERE/host/host_audio.c"
fi
# Prefer stub on Linux / Darwin; waveOut only on Windows.
case "$(uname -s)" in
  Linux*|Darwin*) AUDIO_SRC="$HERE/host/host_audio_stub.c" ;;
  *) AUDIO_SRC="$HERE/host/host_audio.c" ;;
esac

SIM_SRCS=(
  "$HERE/host/sim_main.c"
  "$HERE/host/host_board.c"
  "$HERE/host/host_media.c"
  "$HERE/host/host_camera.c"
  "$AUDIO_SRC"
  "$HERE/host/host_platform.c"
  "$HERE/host/host_wifi.c"
  "$HERE/host/host_wifi_portal.c"
  "$HERE/host/host_settings_store.c"
  "$ROOT/components/wifi/src/wifi_plan_portal.c"
  "$ROOT/components/wifi/src/wifi_util.c"
  "$ROOT/components/wifi/src/wifi_control.c"
  "$ROOT/components/settings_store/src/settings_control.c"
  "$HERE/sim_vfs.c"
  "$HERE/host_assets.c"
  "$ROOT/components/ui/src/ui_state.c"
  "$ROOT/components/ui/src/ui_widgets.c"
  "$ROOT/components/ui/src/ui_menu.c"
  "$ROOT/components/ui/src/ui_home.c"
  "$ROOT/components/ui/src/ui_gallery.c"
  "$ROOT/components/ui/src/ui_audio.c"
  "$ROOT/components/ui/src/ui_camera.c"
  "$ROOT/components/ui/src/ui_plans.c"
  "$ROOT/components/ui/src/ui_usage.c"
  "$ROOT/components/plan_monitor/src/plan_control.c"
  "$ROOT/components/plan_monitor/src/opencode_go_parse.c"
  "$HERE/host/host_plan_monitor.c"
  "$HERE/host/host_usage_store.c"
  "$HERE/third_party/cJSON/cJSON.c"
  "$ROOT/components/media/src/camera_control.c"
  "$ROOT/components/ui/src/ui_settings.c"
  "$ROOT/components/ui/src/ui_shell.c"
  "$ROOT/components/ui/src/ui_wifi.c"
  "$ROOT/components/media/src/picture.c"
  "$ROOT/components/media/src/text_draw.c"
  "$ROOT/components/media/src/audio_dec.c"
  "$ROOT/components/media/src/media_command_queue.c"
  "$ROOT/components/media/third_party/pngle/pngle.c"
  "$ROOT/components/media/third_party/pngle/miniz.c"
  "$ROOT/components/media/third_party/tjpgd/tjpgd.c"
)

if [[ ! -f "$HERE/host_assets.c" ]]; then
  echo "ERROR: host_assets.c missing — run: python3 gen_assets.py" >&2
  exit 1
fi

"$CC" "${CFLAGS_COMMON[@]}" \
  -include "$HERE/sim_vfs_prefix.h" \
  -o "$HERE/box3_sim" \
  "${SIM_SRCS[@]}" \
  "$HERE/obj/liblvgl.a" \
  -lm -lpthread \
  >"$HERE/build-sim.log" 2>&1 || {
    echo "simulator build failed, see build-sim.log" >&2
    tail -60 "$HERE/build-sim.log" >&2
    exit 1
  }

echo "BUILD OK -> $HERE/box3_sim"

# Exercise the firmware parser against host fixtures and malformed windows.
"$CC" -std=gnu11 -O2 -I"$HERE/shim" -I"$ROOT/components/plan_monitor/include" \
  -I"$HERE/third_party/cJSON" "$HERE/host/test_opencode_parse.c" \
  "$ROOT/components/plan_monitor/src/opencode_go_parse.c" "$HERE/third_party/cJSON/cJSON.c" \
  -lm -o "$HERE/test_opencode_parse"
"$HERE/test_opencode_parse" "$HERE/fixtures"
