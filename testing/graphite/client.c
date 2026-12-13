#include "target.h"
#include "font.h"
#include "shape_reply.h"
#include <string.h>

extern const unsigned char font_bytes[], font_end[], paragraph[], paragraph_end[], expected[], expected_end[];
static graphite_font_source source = {.window = (void *)(PRPC_CALLER_SHARED + TABLE_WINDOW),
                                      .capacity = TABLE_WINDOW};
static prpc_blackparrot binding = {.capability=1, .shared=(void *)PRPC_CALLER_SHARED,
    .shared_size=TABLE_WINDOW, .callback=graphite_table_callback, .callback_cookie=&source};
static volatile uint64_t *const report = (void *)PRPC_CALLER_REPORT;
static inline uint64_t cycles(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) :: "memory");
    return value;
}
static void __attribute__((noreturn)) finish(uint64_t code)
{
    report[0] = code;
    __asm__ volatile("ecall\n1: j 1b" ::: "memory");
    __builtin_unreachable();
}
static prpc_packet lifecycle;
static glyph output[MAX_GLYPHS];
void __attribute__((section(".text.prpc_image_entry"), noreturn)) prpc_image_entry(void)
{
    source.font = (font_file){font_bytes, font_end-font_bytes};
    unsigned font_glyphs = graphite_font_glyphs(&source.font);
    if (!font_glyphs) finish(__LINE__);
    lifecycle = (prpc_packet){.abi=PRPC_WIRE_ABI,.kind=PRPC_INIT};
    uint64_t start = cycles();
    int rc = prpc_blackparrot_exchange(&binding, &lifecycle);
    report[1] = cycles()-start; report[2] = source.requests; report[3] = source.table_starts;
    report[4] = rc; report[5] = lifecycle.service_status;
    if (rc || lifecycle.service_status) finish(__LINE__);
    prpc_client client = prpc_blackparrot_client(&binding);
    for (unsigned i=0; i<21; ++i) {
        start = cycles();
        graphite_shape_reply reply = graphite_call_shape(&client, (const uint16_t *)paragraph,
            paragraph_end-paragraph, output, MAX_GLYPHS, font_glyphs);
        report[8+i] = cycles()-start;
        report[4] = reply.status; report[6] = reply.count;
        size_t bytes = reply.count * sizeof(glyph);
        if (reply.status || bytes != (size_t)(expected_end-expected) ||
            memcmp(output, expected, bytes)) finish(__LINE__);
    }
    report[7] = source.requests;
#ifdef GRAPHITE_PROFILE_CALLBACKS
    prpc_result profile;
    if (prpc_invoke(&client, 2, NULL, NULL, 0, &profile) || profile.service_status)
        finish(__LINE__);
    report[29] = profile.words[0];
#endif
    lifecycle = (prpc_packet){.abi=PRPC_WIRE_ABI,.kind=PRPC_CLOSE};
    if (prpc_blackparrot_exchange(&binding,&lifecycle) || lifecycle.service_status) finish(__LINE__);
    finish(UINT64_C(0x4752415048495445));
}
