#ifndef PRPC_GRAPHITE_FONT_H
#define PRPC_GRAPHITE_FONT_H
#include <stdint.h>
#include <stddef.h>
typedef struct { const unsigned char *bytes; size_t size; } font_file;
int font_table(const font_file *, uint32_t tag, uint32_t *offset, uint32_t *length);
#endif
