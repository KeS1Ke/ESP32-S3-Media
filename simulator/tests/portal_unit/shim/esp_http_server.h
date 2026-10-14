/* Test-only esp_http_server shim.
 *
 * It is deliberately small: the captive-portal handlers are driven directly,
 * with a scripted socket feed and a controlled clock, so the firmware
 * transport paths (Host gate, bounded body receive, response status) can be
 * exercised on the host without an ESP32. Never linked into the firmware or
 * into box3_sim.exe. */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"

/* ESP-IDF's esp_http_server.h uses ssize_t; MSVC has no such type. */
#ifdef _MSC_VER
#include <basetsd.h>
typedef SSIZE_T ssize_t;
#endif

#define HTTPD_SOCK_ERR_TIMEOUT (-1)
#define HTTPD_SOCK_ERR_FAIL    (-2)

typedef enum { HTTP_GET = 1, HTTP_POST = 3 } httpd_method_t;
typedef void *httpd_handle_t;

typedef struct httpd_req {
    size_t content_len;   /* request body length declared by the client */
    const char *host;     /* injected "Host" header; NULL = header absent */
} httpd_req_t;

typedef esp_err_t (*httpd_uri_handler_func_t)(httpd_req_t *req);
typedef struct {
    const char *uri;
    httpd_method_t method;
    httpd_uri_handler_func_t handler;
    void *user_ctx;
    int is_websocket;
} httpd_uri_t;

typedef enum { HTTPD_404_NOT_FOUND = 404 } httpd_err_code_t;
typedef esp_err_t (*httpd_err_handler_func_t)(httpd_req_t *req, httpd_err_code_t err);

typedef struct {
    int server_port;
    int max_open_sockets;
    int lru_purge_enable;
    int max_uri_handlers;
    int stack_size;
    int recv_wait_timeout;   /* seconds, as in ESP-IDF */
    int send_wait_timeout;
} httpd_config_t;

#define HTTPD_DEFAULT_CONFIG()                     \
    ((httpd_config_t){                             \
        .server_port = 80,                         \
        .max_open_sockets = 4,                     \
        .lru_purge_enable = 0,                     \
        .max_uri_handlers = 8,                     \
        .stack_size = 4096,                        \
        .recv_wait_timeout = 5,                    \
        .send_wait_timeout = 5,                    \
    })

esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t httpd_stop(httpd_handle_t handle);
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri);
esp_err_t httpd_register_err_handler(httpd_handle_t handle, httpd_err_code_t code, httpd_err_handler_func_t fn);
int httpd_req_recv(httpd_req_t *req, char *buf, size_t len);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *field, char *val, size_t val_size);
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *field, const char *value);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *buf, ssize_t buf_len);
esp_err_t httpd_resp_sendstr(httpd_req_t *req, const char *str);
esp_err_t httpd_resp_send_chunk(httpd_req_t *req, const char *buf, ssize_t buf_len);
esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *req, const char *str);

/* ---------------- capture surface used by the test ---------------- */

#define PU_ROUTES_MAX 32
typedef struct {
    const char *uri;
    httpd_method_t method;
    httpd_uri_handler_func_t handler;
} pu_route_t;

extern pu_route_t g_routes[PU_ROUTES_MAX];
extern int g_route_count;
extern httpd_err_handler_func_t g_err_handler;
extern httpd_config_t g_config;         /* config the handler asked for */
extern int g_httpd_stopped;

#define PU_RESP_CAP 8192
extern char g_resp[PU_RESP_CAP];
extern size_t g_resp_len;
extern char g_resp_status[48];
extern char g_resp_type[64];
extern char g_resp_location[160];
extern char g_resp_cache[64];

/* Scripted socket feed and clock. */
extern const char *g_feed;         /* bytes the client will deliver */
extern size_t g_feed_len;
extern size_t g_feed_pos;
extern size_t g_chunk_max;         /* max bytes per successful read; 0 = unlimited */
extern int64_t g_delay_us;         /* virtual time each successful read consumes */
extern int64_t g_timeout_us;       /* virtual time each timeout consumes */
extern int g_stop_on_timeout;      /* on the next stall, call wifi_portal_stop() once */
extern int g_peer_mode;            /* 0 = stall (timeout), 1 = close (recv 0), 2 = fail (recv <0) */
extern int g_recv_calls;
extern int g_timeout_calls;
extern int g_timeout_limit;        /* safety valve: 0 = unlimited, else fail the read */
extern int64_t g_now_us;           /* virtual monotonic clock */

void pu_reset(void);                                  /* clear capture + script */
void pu_begin_response(void);                         /* per-request defaults, like init_req_aux */
pu_route_t *pu_route(const char *uri, httpd_method_t method);
const char *pu_status_code(void);                     /* numeric part of g_resp_status */
void pu_clock_advance_us(int64_t us);
