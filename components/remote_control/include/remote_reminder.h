#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char id[65];
    char title[129];
    char message[385];
    bool sound;
} remote_reminder_t;

typedef enum { REMINDER_INVALID, REMINDER_ACCEPTED, REMINDER_DUPLICATE, REMINDER_BUSY } reminder_result_t;
/* Parse/queue on HTTP task; consume/display only on the LVGL task. Bounded RAM,
   four pending items and sixteen recent ids. No allocation or task when idle. */
bool remote_reminder_parse(const char *body, size_t length, remote_reminder_t *out);
reminder_result_t remote_reminder_submit(const remote_reminder_t *item);
bool remote_reminder_take(remote_reminder_t *out);
void remote_reminder_clear(void);
