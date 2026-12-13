#include "shape_reply.h"
#include "target.h"
#include <assert.h>
#include <math.h>
#include <string.h>

static uint64_t raw_count;
static size_t raw_bytes;
static int transport, service;

int prpc_invoke(const prpc_client *client, uint32_t method, const uint64_t words[4],
                const prpc_buffer *buf, size_t nb, prpc_result *r)
{
    (void)client; (void)words;
    assert(method == 1 && nb == 2 && buf[1].flags == PRPC_OUT);
    r->service_status = service;
    r->words[0] = raw_count;
    r->sizes[1] = raw_bytes;
    return transport;
}

static graphite_shape_reply call(glyph *out, unsigned capacity)
{
    uint16_t text = 'x';
    return graphite_call_shape(NULL, &text, sizeof(text), out, capacity, 10);
}

static void rejected(glyph *out, unsigned capacity)
{
    graphite_shape_reply r = call(out, capacity);
    assert(r.status != PRPC_OK && r.count == 0);
}

int main(void)
{
    glyph out[760] = {{0}};
    raw_count = 760;
    raw_bytes = sizeof(out);
    graphite_shape_reply r = call(out, 760);
    assert(r.status == PRPC_OK && r.count == 760);
#ifdef OMIT_CHECK
    unsigned unchecked = r;
    (void)unchecked;
#endif
    ++raw_count; raw_bytes += sizeof(glyph); rejected(out,760);
    raw_bytes = sizeof(out); rejected(out,760);
    raw_count = 0; raw_bytes = 0; rejected(out,760);
    raw_bytes = sizeof(out);
    raw_count = UINT64_MAX; rejected(out,760);
    raw_count = 760; --raw_bytes; rejected(out,760);
    ++raw_bytes; transport = PRPC_NOT_STARTED; rejected(out,760);
    transport = 0; service = 1; rejected(out,760);
    service = 0; out[759].id = 10; rejected(out,760);
    out[759].id = 9; out[0].x = NAN; rejected(out,760);
    out[0].x = -15; out[0].y = INFINITY; rejected(out,760);
    out[0].y = 0; assert(call(out,760).count == 760);

    /* One table containing the four literal bytes ABCD. */
    const unsigned char bytes[32] = {[5]=1, [12]='T', [13]='E', [14]='S', [15]='T',
                                     [23]=28, [27]=4, [28]='A', 'B', 'C', 'D'};
    unsigned char window[3] = {0};
    graphite_font_source source = {{bytes,sizeof(bytes)}, window, 3, 0, 0};
    uint64_t args[4] = {UINT32_C(0x54455354)}, reply[4];
    assert(!graphite_table_callback(&source,TABLE_METHOD,args,reply));
    assert(!memcmp(window,"ABC",3) && reply[0]==4 && reply[1]==3);
    args[1]=3;
    assert(!graphite_table_callback(&source,TABLE_METHOD,args,reply));
    assert(window[0]=='D' && reply[1]==1);
    memcpy(window,"XYZ",3);
    args[1]=4;
    assert(graphite_table_callback(&source,TABLE_METHOD,args,reply)==PRPC_INVALID);
    args[1]=UINT64_MAX;
    assert(graphite_table_callback(&source,TABLE_METHOD,args,reply)==PRPC_INVALID);
    args[1]=0; args[0]=UINT64_C(0x154455354);
    assert(graphite_table_callback(&source,TABLE_METHOD,args,reply)==PRPC_UNSUPPORTED);
    args[0]=0;
    assert(graphite_table_callback(&source,TABLE_METHOD,args,reply)==PRPC_INVALID);
    assert(graphite_table_callback(&source,0,args,reply)==PRPC_UNSUPPORTED);
    assert(!memcmp(window,"XYZ",3) && !reply[0] && !reply[1]);
    assert(source.table_starts==1 && source.requests==2);
}
