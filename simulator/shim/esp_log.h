/* Minimal ESP-IDF log shim: same call shape as ESP_LOGI/W/E/D, printed to stdout
   so the simulator's whole trace ends up in sim.log. */
#pragma once

#include <stdio.h>

#define ESP_LOGE(tag, ...)                     \
    do {                                       \
        printf("E (%s) %s: ", tag, __func__);  \
        printf(__VA_ARGS__);                   \
        printf("\n");                          \
        fflush(stdout);                        \
    } while (0)

#define ESP_LOGW(tag, ...)                     \
    do {                                       \
        printf("W (%s) %s: ", tag, __func__);  \
        printf(__VA_ARGS__);                   \
        printf("\n");                          \
        fflush(stdout);                        \
    } while (0)

#define ESP_LOGI(tag, ...)                     \
    do {                                       \
        printf("I (%s) %s: ", tag, __func__);  \
        printf(__VA_ARGS__);                   \
        printf("\n");                          \
        fflush(stdout);                        \
    } while (0)

#define ESP_LOGD(tag, ...)                     \
    do {                                       \
        printf("D (%s) %s: ", tag, __func__);  \
        printf(__VA_ARGS__);                   \
        printf("\n");                          \
        fflush(stdout);                        \
    } while (0)

#define ESP_LOGV(tag, ...) ((void)0)
