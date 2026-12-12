#include "font.h"
static uint32_t be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

int font_table(const font_file *f, uint32_t tag, uint32_t *offset, uint32_t *length)
{
    if (f->size < 12) return 0;
    unsigned n = ((unsigned)f->bytes[4] << 8) | f->bytes[5];
    if (n > (f->size - 12) / 16) return 0;
    for (unsigned i = 0; i < n; i++) {
        const unsigned char *row = f->bytes + 12 + 16*i;
        if (be32(row) != tag) continue;
        uint32_t pos = be32(row + 8), len = be32(row + 12);
        if (pos > f->size || len > f->size - pos) return 0;
        *offset = pos;
        *length = len;
        return 1;
    }
    return 0;
}
