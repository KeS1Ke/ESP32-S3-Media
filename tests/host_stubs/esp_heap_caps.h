#pragma once
#include <stddef.h>

#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_SPIRAM 4

#ifdef __cplusplus
extern "C" {
#endif

void *heap_caps_malloc(size_t bytes, unsigned caps);
void *heap_caps_calloc(size_t count, size_t bytes, unsigned caps);
void *heap_caps_realloc(void *buffer, size_t bytes, unsigned caps);
void heap_caps_free(void *buffer);
size_t heap_caps_get_free_size(unsigned caps);
size_t heap_caps_get_largest_free_block(unsigned caps);

#ifdef __cplusplus
}
#endif
