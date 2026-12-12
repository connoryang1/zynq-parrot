#ifndef PRPC_GRAPHITE_SHAPE_H
#define PRPC_GRAPHITE_SHAPE_H
#include <graphite2/Font.h>
#include <graphite2/Segment.h>
#include <stdint.h>
typedef struct { uint32_t id; float x, y; } glyph;
typedef struct { gr_face *face; gr_font *font; } shaper;
int shaper_open(shaper *, void *, gr_get_table_fn, gr_release_table_fn);
int shaper_run(shaper *, const uint16_t *, unsigned, glyph *, unsigned);
void shaper_close(shaper *);
#endif
