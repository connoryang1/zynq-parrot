#include "shape.h"
#include <assert.h>
#include <stdio.h>
int main(int argc, char **argv) {
    assert(argc==2);
    gr_face *face=gr_make_file_face(argv[1],0);
    assert(face);
    shaper s={face,gr_make_font(24,face)};
    assert(s.font);
    uint16_t text[]={0xd834,0xdd10,0x41,0xd834,0xdd13};
    uint32_t scalar[]={0x1d110,0x41,0x1d113};
    glyph output[16];
    int n=shaper_run(&s,text,5,output,16);
    gr_segment *ref=gr_make_seg(s.font,face,0,NULL,gr_utf32,scalar,3,gr_nobidi);
    assert(ref && n>0 && (unsigned)n==gr_seg_n_slots(ref));
    const gr_slot *slot=gr_seg_first_slot(ref);
    for(int i=0;i<n;i++,slot=gr_slot_next_in_segment(slot))
        assert(slot && output[i].id==gr_slot_gid(slot) && output[i].x==gr_slot_origin_X(slot) &&
               output[i].y==gr_slot_origin_Y(slot));
    assert(shaper_run(&s,text,1,output,16)<0);
    gr_seg_destroy(ref);
    shaper_close(&s);
    puts("PASS: supplementary-plane UTF-16 matches direct UTF-32 for upstream charis2.");
}
