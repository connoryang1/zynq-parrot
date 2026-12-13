#include "target.h"
#include "font.h"
#include "shape_reply.h"
#include <string.h>

extern const unsigned char font_bytes[], font_end[], paragraph[], paragraph_end[], expected[], expected_end[];
static unsigned callbacks, tables;
static int lookup(void *cookie, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    (void)cookie;
    uint32_t off, len;
    font_file font = {font_bytes, (size_t)(font_end-font_bytes)};
    if (op != TABLE_METHOD || in[0] > UINT32_MAX) return PRPC_UNSUPPORTED;
    ++callbacks;
    if (!in[1]) ++tables;
    if (!font_table(&font, in[0], &off, &len) || in[1] >= len) return PRPC_INVALID;
    size_t chunk = len - in[1];
    if (chunk > TABLE_WINDOW) chunk = TABLE_WINDOW;
    memcpy((void *)(PRPC_CALLER_SHARED + TABLE_WINDOW), font.bytes + off + in[1], chunk);
    out[0] = len; out[1] = chunk;
    return PRPC_OK;
}
static prpc_blackparrot binding = {.capability=1, .shared=(void *)PRPC_CALLER_SHARED,
                                   .shared_size=TABLE_WINDOW, .callback=lookup};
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
    lifecycle = (prpc_packet){.abi=PRPC_WIRE_ABI,.kind=PRPC_INIT};
    uint64_t start = cycles();
    int rc = prpc_blackparrot_exchange(&binding, &lifecycle);
    report[1] = cycles()-start; report[2] = callbacks; report[3] = tables;
    report[4] = rc; report[5] = lifecycle.service_status;
    if (rc || lifecycle.service_status) finish(__LINE__);
    prpc_client client = prpc_blackparrot_client(&binding);
    prpc_buffer buf[2] = {prpc_input(paragraph, paragraph_end-paragraph),prpc_output(output,sizeof(output))};
    for (unsigned i=0; i<21; ++i) {
        start = cycles();
        graphite_shape_reply reply = graphite_call_shape(&client, buf);
        size_t count;
        int valid = graphite_verify_count(reply, sizeof(output), &count);
        report[8+i] = cycles()-start;
        report[4] = reply.transport_status; report[5] = reply.service_status; report[6] = count;
        if (!valid || reply.output_bytes != (size_t)(expected_end-expected) ||
            memcmp(output, expected, reply.output_bytes)) finish(__LINE__);
    }
    report[7] = callbacks;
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
