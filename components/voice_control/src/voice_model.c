#include "voice_model.h"
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

bool voice_model_valid(const uint8_t *data, size_t size)
{
    if (!data || size < 4) return false;
    uint32_t models = le32(data);
    if (models == 0 || models > 16) return false;
    size_t cursor = 4, first_payload = size;
    bool chinese = false;
    for (uint32_t m = 0; m < models; ++m) {
        if (size - cursor < 36 || !memchr(data + cursor, 0, 32) || !data[cursor]) return false;
        if (strcmp((const char *)data + cursor, "mn6_cn") == 0) chinese = true;
        uint32_t files = le32(data + cursor + 32);
        cursor += 36;
        if (!files || files > 64 || files > (size - cursor) / 40) return false;
        for (uint32_t f = 0; f < files; ++f, cursor += 40) {
            if (!memchr(data + cursor, 0, 32) || !data[cursor]) return false;
            uint32_t offset = le32(data + cursor + 32), length = le32(data + cursor + 36);
            if (offset > size || !length || length > size - offset) return false;
            if (offset < first_payload) first_payload = offset;
        }
    }
    return chinese && cursor <= first_payload;
}
