#ifndef BP_LWIP_UDP_WORKLOAD_H
#define BP_LWIP_UDP_WORKLOAD_H

#include <stddef.h>
#include <stdint.h>

/* A complete IPv4 packet, without Ethernet framing. One owner calls this API
 * synchronously. Initialization and teardown are outside the packet operation.
 * This exercises a real lwIP stack, but models neither NIC nor wire costs. */
#define BP_LWIP_UDP_MAX_PAYLOAD 1400u
#define BP_LWIP_UDP_MAX_PACKET (20u + 8u + BP_LWIP_UDP_MAX_PAYLOAD)

enum bp_lwip_udp_status {
    BP_LWIP_UDP_OK = 0,
    BP_LWIP_UDP_ARGUMENT = -1,
    BP_LWIP_UDP_STATE = -2,
    BP_LWIP_UDP_CAPACITY = -3,
    BP_LWIP_UDP_RESOURCE = -4,
    BP_LWIP_UDP_STACK = -5,
    BP_LWIP_UDP_NO_REPLY = -6,
    BP_LWIP_UDP_VERIFY = -7
};

/* init is idempotent; close releases the PCB/netif and permits reinitialization.
 * process publishes exactly one reply on success and sets *output_len to zero
 * on every failure. Input and output buffers must not overlap. */
int bp_lwip_udp_init(void);
int bp_lwip_udp_process(const uint8_t *input, size_t input_len,
                        uint8_t *output, size_t output_capacity,
                        size_t *output_len);
void bp_lwip_udp_close(void);

/* The builder makes requests from 10.0.0.1:49152 to 10.0.0.2:7. Payloads
 * include sequence-dependent bytes. The independent verifier parses both wire
 * packets, checks their IPv4/UDP checksums and fields, then compares payloads.
 * reply_ip_id may be NULL; lwIP chooses this field rather than echoing it. */
int bp_lwip_udp_build_request(uint8_t *packet, size_t capacity,
                              size_t payload_len, uint32_t sequence,
                              size_t *packet_len);
int bp_lwip_udp_verify_reply(const uint8_t *request, size_t request_len,
                             const uint8_t *reply, size_t reply_len,
                             uint16_t *reply_ip_id);

#endif
