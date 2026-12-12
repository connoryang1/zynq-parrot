#include "shape.h"
#include <stdlib.h>
#include <string.h>

static shaper instance;
#ifdef GRAPHITE_BROWSER_TABLES
int session_open(gr_get_table_fn get, gr_release_table_fn release)
{
    return shaper_open(&instance, &instance, get, release);
}
#else
typedef unsigned (*read_table_fn)(unsigned, unsigned, unsigned char *);
static read_table_fn read_table;
static unsigned char window[32768];

static const void *table(const void *owner, unsigned tag, size_t *length)
{
    (void)owner;
    size_t total = read_table(tag, 0, window);
    if (!total || total > 422420) return NULL;
    unsigned char *bytes = malloc(total);
    if (!bytes) return NULL;
    for (size_t offset = 0; offset < total; offset += sizeof(window)) {
        if (offset && read_table(tag, offset, window) != total) {
            free(bytes);
            return NULL;
        }
        size_t chunk = total - offset;
        if (chunk > sizeof(window)) chunk = sizeof(window);
        memcpy(bytes + offset, window, chunk);
    }
    *length = total;
    return bytes;
}

static void release(const void *owner, const void *data)
{
    (void)owner;
    free((void *)data);
}

int session_open(read_table_fn fn)
{
    read_table = fn;
    return shaper_open(&instance, &instance, table, release);
}
#endif
int session_shape(const uint16_t *text, unsigned n, unsigned char *output, unsigned capacity)
{
    return shaper_run(&instance, text, n, (glyph *)output, capacity/sizeof(glyph));
}
void session_close(void) { shaper_close(&instance); }
