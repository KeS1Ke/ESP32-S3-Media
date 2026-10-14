/* sim_main.c — the simulator's entry point.
   Boot order matches main/main.c on the board: board_init(), media_start(),
   ui_start(). After that the real UI runs on its own LVGL thread and this thread
   only pumps the browser's input/host commands out of events.jsonl and answers
   host_sim_status() for the frame writer. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_os.h"

#ifdef _WIN32
#include <mmsystem.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

#include "board.h"
#include "media.h"
#include "sim_vfs.h"
#include "host_sim.h"
#include "ui.h"      /* ui_start(): without this it is implicitly declared as int */
#include "ui_priv.h"
#include "wifi.h"
#include "plan_monitor.h"

int host_wifi_bars(const wifi_status_t *st);

static char s_dir[MAX_PATH];
static volatile LONG s_quit;
static long long s_events_offset = -1; /* -1 = 还没读过一次，见 pump_events() */

void host_sim_set_dir(const char *dir) { snprintf(s_dir, sizeof(s_dir), "%s", dir ? dir : "."); }
const char *host_sim_dir(void) { return s_dir; }

void host_sim_request_quit(void) { InterlockedExchange(&s_quit, 1); }
bool host_sim_should_quit(void) { return InterlockedCompareExchange(&s_quit, 0, 0) != 0; }

/* The frame header carries UI state the board would not know about; reading the
   UI's own globals here keeps that knowledge out of host_board.c. */
void host_sim_status(int *page, int *orientation, int *mode, int *flags)
{
    if (page) *page = (int)ui_page;
    if (orientation) *orientation = (int)ui_orientation;
    if (mode) *mode = (int)media_view_get();
    if (flags) {
        int bits = 0;
        if (media_sd_ready()) bits |= 1;
        if (media_audio_hw_ready()) bits |= 2;
        /* PROTOCOL v1.1: bits 2-4 wifi_state_t, bits 5-6 signal bars (0-3). */
        wifi_status_t ws;
        wifi_get_status(&ws);
        bits |= ((int)ws.state & 7) << 2;
        bits |= (host_wifi_bars(&ws) & 3) << 5;
        /* v1.2: bits 7-9 wifi_prov_state_t */
        wifi_prov_status_t ps;
        wifi_prov_get_status(&ps);
        bits |= ((int)ps.state & 7) << 7;
        *flags = bits;
    }
}

#ifdef _WIN32
/* A crash inside firmware code must not leave the browser window showing a stale
   frame with no explanation: resolve the faulting address against the PDB the
   link writes next to the exe (/DEBUG) and print function plus source line. */
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *info)
{
    const DWORD64 address = (DWORD64)info->ExceptionRecord->ExceptionAddress;
    const char *name = "?";
    char symbol_buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO *symbol = (SYMBOL_INFO *)symbol_buf;
    DWORD64 displacement = 0;

    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    if (SymInitialize(GetCurrentProcess(), NULL, TRUE)) {
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        if (SymFromAddr(GetCurrentProcess(), address, &displacement, symbol)) name = symbol->Name;
    }
    fprintf(stderr, "box3_sim CRASH code=0x%08lx address=%p rva=0x%llx %s+0x%llx",
            (unsigned long)info->ExceptionRecord->ExceptionCode, info->ExceptionRecord->ExceptionAddress,
            (unsigned long long)address - (unsigned long long)GetModuleHandleA(NULL), name,
            (unsigned long long)displacement);

    IMAGEHLP_LINE64 line = { 0 };
    line.SizeOfStruct = sizeof(line);
    DWORD line_displacement = 0;
    if (SymGetLineFromAddr64(GetCurrentProcess(), address, &line_displacement, &line)) {
        fprintf(stderr, " at %s:%lu", line.FileName, (unsigned long)line.LineNumber);
    }
    fprintf(stderr, "\n");
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif /* _WIN32 */

static void clamp_touch(int *x, int *y){
    const int w = ui_screen_w > 0 ? ui_screen_w : BOARD_LCD_WIDTH;
    const int h = ui_screen_h > 0 ? ui_screen_h : BOARD_LCD_HEIGHT;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
    if (*x > w - 1) *x = w - 1;
    if (*y > h - 1) *y = h - 1;
}

static void handle_command(char *line)
{
    for (char *p = line; *p; p++) {
        if (*p == '\r' || *p == '\n') *p = '\0';
    }
    if (line[0] == '\0' || line[0] == '#') return;

    char verb[16] = { 0 };
    int a = 0;
    int b = 0;
    if (sscanf(line, "%15s %d %d", verb, &a, &b) < 1) return;

    if (strcmp(verb, "down") == 0 || strcmp(verb, "move") == 0) {
        clamp_touch(&a, &b);
        host_sim_post_touch(a, b, true);
    } else if (strcmp(verb, "up") == 0) {
        host_sim_post_touch(0, 0, false);
    } else if (strcmp(verb, "orient") == 0) {
        host_sim_set_orientation(a);
    } else if (strcmp(verb, "key") == 0) {
        char name[16] = { 0 };
        char hold_tok[16] = { 0 };
        int hold_ms = 0;
        const int n = sscanf(line, "%*s %15s %15s %d", name, hold_tok, &hold_ms);
        if (n >= 1) {
            /* Map to BOX3 physical keys so ui_keys_tick() sees the same path as hardware.
               esc/k0 = K0 (back), k1 = prev/focus-up, k2 = next/confirm.
               Optional: "key k0 hold 600" keeps level set for long-press. */
            uint32_t mask = 0;
            if (strcmp(name, "esc") == 0 || strcmp(name, "k0") == 0) mask = BOARD_KEY_MASK(BOARD_KEY_K0);
            else if (strcmp(name, "k1") == 0) mask = BOARD_KEY_MASK(BOARD_KEY_K1);
            else if (strcmp(name, "k2") == 0) mask = BOARD_KEY_MASK(BOARD_KEY_K2);
            if (mask != 0) {
                if (n >= 3 && strcmp(hold_tok, "hold") == 0 && hold_ms > 0) {
                    host_sim_post_key_hold(mask, (uint32_t)hold_ms);
                } else {
                    host_sim_post_key(mask);
                }
            }
        }
    } else if (strcmp(verb, "cam") == 0) {
        char what[16] = { 0 };
        if (sscanf(line, "%*s %15s", what) == 1) {
            if (strcmp(what, "unplug") == 0) host_sim_cam_unplug();
            else if (strcmp(what, "plug") == 0) host_sim_cam_plug();
        }
    } else if (strcmp(verb, "wifi") == 0) {
        char sub[16] = { 0 };
        int off = 0;
        if (sscanf(line, "%*s %15s %n", sub, &off) < 1) return;
        const char *rest = off > 0 ? line + off : "";
        if (strcmp(sub, "aps") == 0) host_wifi_set_aps(rest);
        else if (strcmp(sub, "drop") == 0) host_wifi_drop();
        else if (strcmp(sub, "rssi") == 0) host_wifi_set_rssi(atoi(rest));
        /* Sim-only drivers for the harness until the Wi-Fi page is wired up. */
        else if (strcmp(sub, "scan") == 0) wifi_scan_start();
        else if (strcmp(sub, "status") == 0) host_wifi_dump_status();
        else if (strcmp(sub, "forget") == 0) wifi_forget();
        else if (strcmp(sub, "prov") == 0) {
            char act[16] = { 0 };
            unsigned n = 0;
            if (sscanf(rest, "%15s %u", act, &n) >= 1) {
                if (strcmp(act, "start") == 0) wifi_prov_start();
                else if (strcmp(act, "stop") == 0) wifi_prov_stop();
                else if (strcmp(act, "seed") == 0) host_wifi_prov_seed(n);
                /* Same queue the UI's Set key uses: the command is only
                   accepted here; the wifi worker applies it afterwards. */
                else if (strcmp(act, "newsession") == 0) {
                    if (wifi_request(WIFI_CMD_PROV_NEW_SESSION) != ESP_OK)
                        printf("wifi: newsession rejected\n");
                }
            }
        } else if (strcmp(sub, "seed") == 0) host_wifi_prov_seed((unsigned)strtoul(rest, NULL, 10));
        else if (strcmp(sub, "clock") == 0) host_wifi_clock_advance(atoi(rest[0] == '+' ? rest + 1 : rest));
        else if (strcmp(sub, "enable") == 0) wifi_set_enabled(atoi(rest) != 0);
    } else if (strcmp(verb, "quit") == 0) {
        host_sim_request_quit();
    } else if (strcmp(verb, "usage") == 0) {
        host_plan_monitor_dump_status();
    }
}

static void pump_events(void)
{
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s/events.jsonl", s_dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;

    host_fseek64(f, 0, SEEK_END);
    const long long size = host_ftell64(f);
    /* First pass: a command written before this process started was addressed to the
       previous instance (the browser appends only while one is running), so start at
       the end instead of replaying history -- a stale `quit` would otherwise kill a
       freshly started simulator on its first pass. */
    if (s_events_offset < 0) s_events_offset = size;
    if (size < s_events_offset) s_events_offset = 0; /* the server truncated it */
    if (size == s_events_offset) {
        fclose(f);
        return;
    }
    host_fseek64(f, s_events_offset, SEEK_SET);
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        /* A line without its terminator may still be mid-write: leave it for the
           next pass instead of acting on half a command. */
        if (!strchr(line, '\n')) break;
        handle_command(line);
    }
    s_events_offset = host_ftell64(f);
    fclose(f);
}

int main(int argc, char **argv)
{
    char exe_dir[MAX_PATH];
    GetModuleFileNameA(NULL, exe_dir, sizeof(exe_dir));
    char *slash = strrchr(exe_dir, '/');
    char *slash2 = strrchr(exe_dir, '\\');
    if (slash2 && (!slash || slash2 > slash)) slash = slash2;
    if (slash) *slash = '\0';
    host_sim_set_dir(exe_dir);

    char sdcard[MAX_PATH];
    snprintf(sdcard, sizeof(sdcard), "%s/sdcard", s_dir);

    int fps_lock = 60;
    bool fps_probe = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dir") == 0 && i + 1 < argc) {
            host_sim_set_dir(argv[++i]);
        } else if (strcmp(argv[i], "--sdcard") == 0 && i + 1 < argc) {
            snprintf(sdcard, sizeof(sdcard), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--fps") == 0 && i + 1 < argc) {
            fps_lock = atoi(argv[++i]); /* 0 = unpaced */
            if (fps_lock < 0) fps_lock = 0;
        } else if (strcmp(argv[i], "--fps-probe") == 0) {
            fps_probe = true;
        } else if (strcmp(argv[i], "--help") == 0) {
            printf("usage: box3_sim [--dir <frame+events dir>] [--sdcard <virtual card dir>] [--fps <n>]\n"
                   "                 [--fps-probe]\n"
                   "  --fps <n>    locked presentation rate, default 60 (0 = publish every refresh)\n"
                   "  --fps-probe  test mode: keep publishing even when nothing changed and stamp a\n"
                   "               running counter in the corner, so the lock itself can be measured\n");
            return 0;
        }
    }

    /* 1 ms Sleep granularity (Windows); stdout unbuffered so a fail-fast keeps its trail. */
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

#ifdef _WIN32
    /* timeBeginPeriod alone is not enough on Windows 11: a process with no foreground
       window has its timer resolution throttled again after a few seconds. */
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x00000004 /* Windows 11 SDK */
#endif
    {
        PROCESS_POWER_THROTTLING_STATE power = { 0 };
        power.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        power.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
        power.StateMask = 0;
        if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &power, sizeof(power))) {
            fprintf(stderr, "box3_sim: SetProcessInformation(ProcessPowerThrottling) failed, "
                            "timer resolution stays subject to throttling\n");
        }
    }
#endif

    sim_vfs_init(sdcard);

    char frame[MAX_PATH];
    snprintf(frame, sizeof(frame), "%s/frame.bin", s_dir);
    DeleteFileA(frame);

    char fps_text[16];
    if (fps_lock > 0) snprintf(fps_text, sizeof(fps_text), "%d", fps_lock);
    else snprintf(fps_text, sizeof(fps_text), "unlocked");
    printf("box3_sim: dir=%s sdcard=%s card=%s fps=%s probe=%s\n", s_dir, sdcard,
           sim_vfs_card_present() ? "present" : "absent", fps_text, fps_probe ? "on" : "off");

#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_filter);
#endif
    printf("box3_sim: board_init\n");
    board_init();
    printf("box3_sim: media_start\n");
    media_start(NULL, NULL);
    /* main.c calls wifi_init() after media; with no saved credentials it starts
       SoftAP provisioning (wifi.h v2). */
    printf("box3_sim: wifi_init\n");
    wifi_init();
    printf("box3_sim: ui_start\n");
    host_sim_set_fps(fps_lock); /* before ui_start(): the presenter starts with the display */
    host_sim_set_fps_probe(fps_probe);
    if (plan_monitor_start() != ESP_OK) fprintf(stderr, "plan monitor not started\n");
    ui_start();
    printf("box3_sim: running\n");

    while (!host_sim_should_quit()) {
        pump_events();
        Sleep(10);
    }

    printf("box3_sim: quit\n");
    host_audio_shutdown();
#ifdef _WIN32
    timeEndPeriod(1);
#endif
    return 0;
}
