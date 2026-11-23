#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct { size_t internal_free, internal_largest, psram_free, psram_largest; } resource_memory_t;
/* Conservative admission estimates, not a guarantee about third-party allocators.
   MultiNet6 benchmark: ~32 KiB internal + 4100 KiB PSRAM. Include startup headroom. */
static inline bool resource_memory_allows(resource_memory_t m, bool voice)
{
    size_t internal = voice ? 72u * 1024u : 32u * 1024u;
    return m.internal_free >= internal &&
           m.internal_largest >= 8u * 1024u &&
           (!voice || (m.psram_free >= 4608u * 1024u && m.psram_largest >= 2048u * 1024u));
}
