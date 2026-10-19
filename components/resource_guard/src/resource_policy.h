#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct { size_t internal_free, internal_largest, psram_free, psram_largest; } resource_memory_t;
/* Conservative admission estimates, not a guarantee about third-party allocators.
   MultiNet6 benchmark: ~32 KiB internal + 4100 KiB PSRAM. Include startup headroom. */
/* Protect a small emergency block while starting. Requiring a contiguous 32 KiB
   reserve rejected HTTP even with 84 KiB free; drivers already own their DMA. */
#define RESOURCE_RESERVE (8u * 1024u)
static inline bool resource_memory_allows(resource_memory_t m, bool voice)
{
    size_t internal = voice ? 64u * 1024u : 24u * 1024u;
    return m.internal_free >= internal + RESOURCE_RESERVE &&
           m.internal_largest >= RESOURCE_RESERVE &&
           (!voice || (m.psram_free >= 4608u * 1024u && m.psram_largest >= 2048u * 1024u));
}
