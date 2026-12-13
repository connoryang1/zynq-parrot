#include "shape.h"

int shaper_open(shaper *s, void *owner, gr_get_table_fn table, gr_release_table_fn release)
{
    gr_face_ops ops = {sizeof(ops), table, release};
    s->face = gr_make_face_with_ops(owner, &ops, gr_face_default);
    if (!s->face) return 0;
    s->font = gr_make_font(24, s->face);
    if (s->font) return 1;
    gr_face_destroy(s->face);
    s->face = 0;
    return 0;
}

int shaper_run(shaper *s, const uint16_t *text, unsigned units, glyph *out, unsigned capacity)
{
    unsigned chars = 0;
    for (unsigned i = 0; i < units; ++i) {
        uint16_t unit = text[i];
        if (unit >= 0xd800 && unit <= 0xdbff) {
            if (++i == units || text[i] < 0xdc00 || text[i] > 0xdfff) return -1;
        } else if (!unit || (unit >= 0xdc00 && unit <= 0xdfff)) {
            return -1;
        }
        ++chars;
    }
    if (!chars) return -1;
    gr_feature_val *features = gr_face_featureval_for_lang(s->face, 0);
    gr_segment *seg = gr_make_seg(s->font, s->face, 0, features, gr_utf16, text, chars, gr_nobidi);
    gr_featureval_destroy(features);
    if (!seg) return -1;
    unsigned n = gr_seg_n_slots(seg), i = 0;
    if (n <= capacity) {
        for (const gr_slot *slot = gr_seg_first_slot(seg); slot && i < n;
             slot = gr_slot_next_in_segment(slot)) {
            out[i++] = (glyph){gr_slot_gid(slot), gr_slot_origin_X(slot), gr_slot_origin_Y(slot)};
        }
    }
    gr_seg_destroy(seg);
    return n && i == n ? (int)n : -1;
}

void shaper_close(shaper *s)
{
    gr_font_destroy(s->font);
    gr_face_destroy(s->face);
}
