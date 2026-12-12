#include "target.h"
#include "shape.h"
#include <stdlib.h>
#include <string.h>

static shaper sh;
#ifdef GRAPHITE_PROFILE_CALLBACKS
static uint64_t callback_cycles;
static uint64_t read_cycles(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) :: "memory");
    return value;
}
#endif
static const void *table(const void *owner, unsigned tag, size_t *length)
{
    prpc_context *ctx = (prpc_context *)owner;
    uint64_t in[4] = {tag}, out[4];
    size_t copied = 0, total = 0;
    unsigned char *data = NULL;
    do {
        in[1] = copied;
#ifdef GRAPHITE_PROFILE_CALLBACKS
        uint64_t start = read_cycles();
#endif
        int rc = prpc_callback(ctx, TABLE_METHOD, in, out);
#ifdef GRAPHITE_PROFILE_CALLBACKS
        callback_cycles += read_cycles() - start;
#endif
        if (rc) goto fail;
        if (!copied) {
            if (!out[0] || out[0] > 422420) goto fail;
            total = out[0];
            data = malloc(total);
            if (!data) goto fail;
        }
        size_t chunk = total - copied;
        if (chunk > TABLE_WINDOW) chunk = TABLE_WINDOW;
        if (out[0] != total || out[1] != chunk) goto fail;
        memcpy(data + copied, (const void *)(PRPC_SERVER_SHARED + TABLE_WINDOW), chunk);
        copied += chunk;
    } while (copied < total);
    *length = total;
    return data;
fail:
    free(data);
    return NULL;
}

static void release(const void *owner, const void *data)
{
    (void)owner;
    free((void *)data);
}

static int init(prpc_context *ctx, const void *config, size_t n)
{
    (void)config;
    return n || !shaper_open(&sh, ctx, table, release);
}

static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buf, size_t n, uint64_t results[4])
{
    (void)ctx; (void)words;
#ifdef GRAPHITE_PROFILE_CALLBACKS
    if (method == 2 && n == 0) {
        results[0] = callback_cycles;
        return 0;
    }
#endif
    if (method != 1 || n != 2 || buf[0].flags != PRPC_IN || buf[1].flags != PRPC_OUT ||
        buf[0].size % 2 || buf[0].size > 2048 || buf[1].size > MAX_GLYPHS*sizeof(glyph))
        return PRPC_INVALID;
    int count = shaper_run(&sh, buf[0].data, buf[0].size/2, buf[1].data, buf[1].size/sizeof(glyph));
    if (count <= 0) return PRPC_INVALID;
    results[0] = count;
    buf[1].size = count*sizeof(glyph);
    return 0;
}

static void fini(prpc_context *ctx) { (void)ctx; shaper_close(&sh); }
static const prpc_plugin plugin = {PRPC_ABI, init, invoke, fini};
static prpc_server server = {.plugin = &plugin, .context = {.callback = prpc_blackparrot_callback}};
static prpc_packet packet;
static prpc_blackparrot_server binding = {&server, (void *)PRPC_SERVER_SHARED, PRPC_SHARED_SIZE, &packet};
prpc_blackparrot_server *prpc_blackparrot_current = &binding;
__attribute__((section(".text.prpc_image_entry"), naked)) void prpc_image_entry(void)
{
    __asm__ volatile("j prpc_blackparrot_callback_entry");
}
