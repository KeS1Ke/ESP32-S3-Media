/* Minimal lv_conf.h for the Windows host simulator.
   Only the options the BOX3 UI actually needs are pinned; everything else keeps
   LVGL's own defaults from src/lv_conf_internal.h. */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH 16

/* Refresh period, and the one knob that has to be *below* the locked rate rather than
   on it. LVGL runs the display refresh timer, the indev read timer and the anim timer
   off this period (src/display/lv_display.c, src/indev/lv_indev.c, src/misc/lv_anim.c).
   ui_shell.c's loop clamps its own sleep to [10, 100] ms, so on the host a timer is
   serviced about every 10 ms; with a 16 ms period the refresh lands on the 20 ms mark
   (~48 fps, measured) and the 60 Hz presenter would have nothing new to show in a
   third of its slots. 10 ms keeps LVGL able to supply frames faster than the panel is
   locked to; the lock itself is the presenter in host_board.c (--fps, default 60).
   Host-only: the firmware keeps CONFIG_LV_DEF_REFR_PERIOD=33 out of sdkconfig. */
#define LV_DEF_REFR_PERIOD 10

/* The board runs English-only strings, exactly like the firmware build. */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

#define LV_USE_LOG 0

/* Wi-Fi provisioning page draws the SoftAP join QR (WIFI:T:WPA;S:..;P:..;;). */
#define LV_USE_QRCODE 1

#endif /* LV_CONF_H */
