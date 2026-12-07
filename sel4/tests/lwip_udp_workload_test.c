/* Host functional checks for the real lwIP raw packet operation. No timings
 * from this host test represent seL4, FPGA, a NIC, or wire performance. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "workload.h"

static unsigned operations;
static uint8_t request[BP_LWIP_UDP_MAX_PACKET + 16];
static uint8_t reply[BP_LWIP_UDP_MAX_PACKET + 16];
static uint8_t previous[BP_LWIP_UDP_MAX_PACKET];

static void one_packet(size_t payload, uint32_t sequence, uint16_t *last_id,
                        int check_id)
{
    size_t request_length = 999, reply_length = 999;
    uint16_t id;
    memset(request, 0xa6, sizeof(request));
    memset(reply, 0x5b, sizeof(reply));
    assert(bp_lwip_udp_build_request(request, BP_LWIP_UDP_MAX_PACKET,
                                      payload, sequence, &request_length) == 0);
    assert(request_length == 28 + payload);
    assert(bp_lwip_udp_process(request, request_length, reply,
                                BP_LWIP_UDP_MAX_PACKET, &reply_length) == 0);
    assert(reply_length == request_length);
    assert(bp_lwip_udp_verify_reply(request, request_length, reply,
                                     reply_length, &id) == 0);
    if (check_id) {
        assert(id == (uint16_t)(*last_id + 1));
        assert(memcmp(reply + 28, previous + 28, payload) != 0);
    }
    *last_id = id;
    memcpy(previous, reply, reply_length);
    /* One synchronous packet consumes neither caller input nor its spare
     * output bytes. A second/stale output must not be published. */
    for (size_t i = reply_length; i < sizeof(reply); ++i) {
        assert(reply[i] == 0x5b);
    }
    for (size_t i = request_length; i < sizeof(request); ++i) {
        assert(request[i] == 0xa6);
    }
    ++operations;
}

static void verifier_checks(void)
{
    size_t length, output_length;
    uint8_t saved;
    assert(bp_lwip_udp_build_request(request, sizeof(request), 64, 0x12345678,
                                      &length) == 0);
    assert(bp_lwip_udp_process(request, length, reply, sizeof(reply),
                                &output_length) == 0);
    assert(bp_lwip_udp_verify_reply(request, length, reply, output_length,
                                     NULL) == 0);
    /* Exercise the test oracle with altered returned payload, header, length,
     * and checksum fields; these copies are never sent to the stack. */
    const size_t positions[] = {28, 12, 20, 26, 10};
    for (size_t i = 0; i < sizeof(positions) / sizeof(positions[0]); ++i) {
        saved = reply[positions[i]];
        reply[positions[i]] ^= 1;
        assert(bp_lwip_udp_verify_reply(request, length, reply, output_length,
                                         NULL) == BP_LWIP_UDP_VERIFY);
        reply[positions[i]] = saved;
    }
    assert(bp_lwip_udp_verify_reply(request, length, reply, output_length - 1,
                                     NULL) == BP_LWIP_UDP_VERIFY);
    /* A completely checksum-valid stale reply is also rejected: it contains
     * the preceding request's payload instead of the new sequence. */
    assert(bp_lwip_udp_build_request(request, sizeof(request), 64, 0x12345679,
                                      &length) == 0);
    assert(bp_lwip_udp_verify_reply(request, length, reply, output_length,
                                     NULL) == BP_LWIP_UDP_VERIFY);
    ++operations;
}

static void no_stale_reply(void)
{
    size_t length, output_length = 999;
    assert(bp_lwip_udp_build_request(request, sizeof(request), 512, 9900,
                                      &length) == 0);
    memset(reply, 0x42, sizeof(reply));
    assert(bp_lwip_udp_process(request, length, reply, length - 1,
                                &output_length) == BP_LWIP_UDP_CAPACITY);
    assert(output_length == 0);
    for (size_t i = 0; i < sizeof(reply); ++i) {
        assert(reply[i] == 0x42);
    }
    assert(bp_lwip_udp_process(request, length, reply, sizeof(reply),
                                &output_length) == 0);
    assert(bp_lwip_udp_verify_reply(request, length, reply, output_length,
                                     NULL) == 0);
    ++operations;
    bp_lwip_udp_close();
    output_length = 999;
    assert(bp_lwip_udp_process(request, length, reply, sizeof(reply),
                                &output_length) == BP_LWIP_UDP_STATE);
    assert(output_length == 0);
    bp_lwip_udp_close();
}

int main(void)
{
    const size_t payloads[] = {64, 512, 1400, 65};
    uint16_t id = 0;
    size_t output_length = 99;
    assert(bp_lwip_udp_process(request, 28, reply, sizeof(reply),
                                &output_length) == BP_LWIP_UDP_STATE);
    assert(output_length == 0);
    for (unsigned lifecycle = 0; lifecycle < 32; ++lifecycle) {
        assert(bp_lwip_udp_init() == 0);
        assert(bp_lwip_udp_init() == 0);
        for (size_t size = 0; size < sizeof(payloads) / sizeof(payloads[0]);
             ++size) {
            for (uint32_t sequence = 0; sequence < 64; ++sequence) {
                one_packet(payloads[size], lifecycle * 1024 + sequence,
                           &id, sequence != 0);
            }
        }
        verifier_checks();
        no_stale_reply();
    }
    printf("LWIP_UDP_WORKLOAD_PASS operations=%u sizes=64,512,1400,65 "
           "lifecycles=32 checksums=verified stale=excluded\n", operations);
    return 0;
}
