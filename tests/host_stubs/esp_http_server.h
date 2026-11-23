#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

typedef void *httpd_handle_t;
typedef enum { HTTP_GET, HTTP_POST } httpd_method_t;
typedef struct {
    const char *host, *origin, *auth, *body, *uri, *upload_id, *upload_offset;
    size_t content_len, offset;
    int recv_limit;
    char code[40], response[768];
} httpd_req_t;
typedef struct {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *);
} httpd_uri_t;
typedef struct {
    int server_port, ctrl_port, max_open_sockets, max_uri_handlers;
    int stack_size, recv_wait_timeout, send_wait_timeout;
    bool lru_purge_enable;
    bool (*uri_match_fn)(const char *, const char *, size_t);
} httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {0}

bool httpd_uri_match_wildcard(const char *route, const char *actual, size_t length);
esp_err_t httpd_start(httpd_handle_t *server, const httpd_config_t *config);
esp_err_t httpd_register_uri_handler(httpd_handle_t server, const httpd_uri_t *route);
esp_err_t httpd_stop(httpd_handle_t server);
size_t httpd_req_get_hdr_value_len(httpd_req_t *req, const char *name);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *name, char *out, size_t length);
int httpd_req_recv(httpd_req_t *req, char *out, size_t length);
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *code);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key, const char *value);
esp_err_t httpd_resp_sendstr(httpd_req_t *req, const char *body);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, size_t length);
