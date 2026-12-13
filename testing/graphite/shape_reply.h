#ifndef PRPC_GRAPHITE_SHAPE_REPLY_H
#define PRPC_GRAPHITE_SHAPE_REPLY_H
#include "prpc.h"
#include "shape.h"
#include "font.h"

typedef struct {
    font_file font;
    unsigned char *window;
    size_t capacity;
    unsigned requests, table_starts;
} graphite_font_source;

int graphite_table_callback(void *, uint32_t, const uint64_t[4], uint64_t[4]);
unsigned graphite_font_glyphs(const font_file *);

/* A caller can consume only the validated prefix. Errors publish a zero count. */
typedef struct {
    int status;
    size_t count;
} graphite_shape_reply;

graphite_shape_reply graphite_call_shape(const prpc_client *, const uint16_t *, size_t text_bytes,
                                         glyph *, size_t capacity, unsigned font_glyphs);
#endif
