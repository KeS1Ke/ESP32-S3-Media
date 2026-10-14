/* Host-side API shared by the simulator's pieces:
   sim_main.c (event loop + status), host_board.c (display/touch/accel),
   host_media.c (fake media task). Not part of the firmware. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Queued by sim_main when the browser sends an input event. */
void host_sim_post_touch(int x, int y, bool down);

/* Pulse a physical-key press edge (BOARD_KEY_MASK). Raw pulse only — no long-press; shell treats as short. */
void host_sim_post_key(uint32_t mask);

/* The orientation the simulated accelerometer reports from now on (0 landscape,
   1 portrait, 2 landscape inverted, 3 portrait inverted). The real rotation
   debounce stays where it belongs: ui_shell.c. */
void host_sim_set_orientation(int orientation);

/* Read by the frame writer, implemented in sim_main.c because it reads the UI's
   own globals (page, orientation, media mode, readiness flags). */
void host_sim_status(int *page, int *orientation, int *mode, int *flags);

/* Presentation lock: publish at most <fps> frames per second, on a fixed grid.
   0 disables the pacing (publish every finished refresh). Default 60. Must be
   called before ui_start(), which is where the presenter thread starts. */
void host_sim_set_fps(int fps);

/* Test mode: publish on every grid slot even when the pixels did not change, and
   stamp a moving counter into the corner so the stream is visibly live. Used to
   verify the lock itself (a wedged UI has no other way to produce 60 frames/s).
   Same ordering rule as host_sim_set_fps(). */
void host_sim_set_fps_probe(bool on);

void host_sim_request_quit(void);
bool host_sim_should_quit(void);

/* Release the waveOut device (host_audio.c). The board never tears its codec down,
   but the simulator must not leave the machine's output device open on exit. */
void host_audio_shutdown(void);

/* Directory the simulator writes frame.bin and reads events.jsonl from. */
void host_sim_set_dir(const char *dir);
const char *host_sim_dir(void);

/* How many times a second the host's 2 ms timer actually fires (host_platform.c).
   Only interesting when explaining an LVGL time base that drifts; the simulator
   does not depend on it because LVGL's tick comes from lv_tick_set_cb(). */
int host_platform_tick_rate(void);

/* How many times a second the firmware's tasks call vTaskDelay -- i.e. how often
   ui_shell.c's loop can call lv_timer_handler(), which is the ceiling on the display
   refresh rate. Only used by the --fps-probe report. */
int host_platform_loop_rate(void);

/* Hold a physical key for hold_ms milliseconds. board_keys_level stays set until
   the deadline; board_keys_released then reports the falling edge. Short pulses
   still go through host_sim_post_key (level never held → shell short click). */
void host_sim_post_key_hold(uint32_t mask, uint32_t hold_ms);

/* Simulate DVP/GC0308 not-ready / recovery. host_camera.c maps these to CAMERA_STATE_NO_DEVICE
   and recovery. Safe no-ops when the camera was never opened. */
void host_sim_cam_unplug(void);
void host_sim_cam_plug(void);


/* host_wifi.c: simulator back end of components/wifi (wifi.h v1.0) + sim hooks. */
int host_wifi_set_aps(const char *json_or_path); /* entries, or -1 */
void host_wifi_drop(void);
void host_wifi_set_rssi(int rssi);
void host_wifi_dump_status(void);
void host_wifi_prov_seed(unsigned n);
void host_wifi_clock_advance(int seconds);
/* Safe test snapshot: contains flags and usage numbers, never API key material. */
void host_plan_monitor_dump_status(void);
