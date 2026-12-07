/* Real raw-API IPv4/UDP echo with an in-memory interface. Global lwIP state
 * belongs to this single owner. Static pools persist across bounded operations;
 * no NIC, Ethernet, socket, concurrent-stack, or wire behavior is modeled. */
#include "workload.h"

#include <string.h>
#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"

static struct {
    struct netif netif;
    struct udp_pcb *pcb;
    uint8_t *output;
    size_t capacity;
    size_t length;
    unsigned received;
    unsigned emitted;
    int status;
    int initialized;
    int processing;
} session;
static int stack_initialized;

static err_t capture_output(struct netif *netif, struct pbuf *p,
                            const ip4_addr_t *destination)
{
    (void)netif;
    (void)destination;
    ++session.emitted;
    if (!session.processing || session.emitted != 1) {
        session.status = BP_LWIP_UDP_STACK;
        return ERR_IF;
    }
    if (p->tot_len > session.capacity) {
        session.status = BP_LWIP_UDP_CAPACITY;
        return ERR_BUF;
    }
    session.length = p->tot_len;
    if (pbuf_copy_partial(p, session.output, p->tot_len, 0) != p->tot_len) {
        session.status = BP_LWIP_UDP_STACK;
        return ERR_BUF;
    }
    return ERR_OK;
}

static err_t initialize_netif(struct netif *netif)
{
    netif->name[0] = 'm';
    netif->name[1] = 'u';
    netif->mtu = 1500;
    netif->output = capture_output;
    return ERR_OK;
}

static void echo_receive(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                         const ip_addr_t *peer, u16_t port)
{
    (void)arg;
    ++session.received;
    if (!session.processing || session.received != 1) {
        session.status = BP_LWIP_UDP_STACK;
    } else if (udp_sendto_if(pcb, p, peer, port, &session.netif) != ERR_OK) {
        if (session.status == BP_LWIP_UDP_OK) {
            session.status = BP_LWIP_UDP_STACK;
        }
    }
    /* udp_input transfers ownership to its callback; udp_sendto_if borrows p.
     * Reusing the received payload retains its original IP/UDP headroom. */
    pbuf_free(p);
}

int bp_lwip_udp_init(void)
{
    ip4_addr_t address, mask, gateway;
    if (session.initialized) {
        return BP_LWIP_UDP_OK;
    }
    if (!stack_initialized) {
        lwip_init();
        stack_initialized = 1;
    }
    memset(&session, 0, sizeof(session));
    IP4_ADDR(&address, 10, 0, 0, 2);
    IP4_ADDR(&mask, 255, 255, 255, 0);
    IP4_ADDR(&gateway, 0, 0, 0, 0);
    if (netif_add(&session.netif, &address, &mask, &gateway, NULL,
                  initialize_netif, ip4_input) == NULL) {
        return BP_LWIP_UDP_RESOURCE;
    }
    session.pcb = udp_new();
    if (session.pcb == NULL) {
        netif_remove(&session.netif);
        return BP_LWIP_UDP_RESOURCE;
    }
    if (udp_bind(session.pcb, &address, 7) != ERR_OK) {
        udp_remove(session.pcb);
        session.pcb = NULL;
        netif_remove(&session.netif);
        return BP_LWIP_UDP_STACK;
    }
    udp_recv(session.pcb, echo_receive, NULL);
    netif_set_up(&session.netif);
    netif_set_link_up(&session.netif);
    session.initialized = 1;
    return BP_LWIP_UDP_OK;
}

int bp_lwip_udp_process(const uint8_t *input, size_t input_len,
                        uint8_t *output, size_t output_capacity,
                        size_t *output_len)
{
    struct pbuf *p;
    int status;
    if (output_len == NULL) {
        return BP_LWIP_UDP_ARGUMENT;
    }
    *output_len = 0;
    if (!session.initialized || session.processing) {
        return BP_LWIP_UDP_STATE;
    }
    if (input == NULL || output == NULL || input_len < 28 ||
        input_len > BP_LWIP_UDP_MAX_PACKET) {
        return BP_LWIP_UDP_ARGUMENT;
    }
    if (output_capacity < input_len) {
        return BP_LWIP_UDP_CAPACITY;
    }
    session.output = output;
    session.capacity = output_capacity;
    session.length = 0;
    session.received = 0;
    session.emitted = 0;
    session.status = BP_LWIP_UDP_OK;
    session.processing = 1;
    p = pbuf_alloc(PBUF_RAW, (u16_t)input_len, PBUF_POOL);
    if (p == NULL) {
        session.status = BP_LWIP_UDP_RESOURCE;
    } else if (pbuf_take(p, input, (u16_t)input_len) != ERR_OK) {
        pbuf_free(p);
        session.status = BP_LWIP_UDP_STACK;
    } else if (ip4_input(p, &session.netif) != ERR_OK) {
        /* ip4_input consumes p even when discarding a packet. */
        session.status = BP_LWIP_UDP_STACK;
    }
    status = session.status;
    if (status == BP_LWIP_UDP_OK &&
        (session.received != 1 || session.emitted != 1 || session.length == 0)) {
        status = BP_LWIP_UDP_NO_REPLY;
    }
    if (status == BP_LWIP_UDP_OK) {
        *output_len = session.length;
    }
    session.processing = 0;
    session.output = NULL;
    session.capacity = 0;
    session.length = 0;
    return status;
}

void bp_lwip_udp_close(void)
{
    if (!session.initialized || session.processing) {
        return;
    }
    udp_remove(session.pcb);
    netif_set_link_down(&session.netif);
    netif_set_down(&session.netif);
    netif_remove(&session.netif);
    memset(&session, 0, sizeof(session));
}

static uint16_t read16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void write16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

/* Byte-oriented Internet checksum, independent of lwIP's optimized checksum.
 * An odd trailing byte occupies the high half of its network-order word. */
static uint32_t add_words(uint32_t sum, const uint8_t *p, size_t length)
{
    while (length >= 2) {
        sum += read16(p);
        p += 2;
        length -= 2;
    }
    if (length != 0) {
        sum += (uint32_t)p[0] << 8;
    }
    return sum;
}

static uint16_t finish_checksum(uint32_t sum)
{
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

static uint16_t udp_checksum(const uint8_t *packet, size_t udp_length)
{
    uint32_t sum = add_words(0, packet + 12, 8);
    sum += 17u + (uint32_t)udp_length;
    return finish_checksum(add_words(sum, packet + 20, udp_length));
}

int bp_lwip_udp_build_request(uint8_t *packet, size_t capacity,
                              size_t payload_len, uint32_t sequence,
                              size_t *packet_len)
{
    size_t total = 28u + payload_len;
    uint16_t checksum;
    if (packet_len == NULL) {
        return BP_LWIP_UDP_ARGUMENT;
    }
    *packet_len = 0;
    if (packet == NULL || payload_len > BP_LWIP_UDP_MAX_PAYLOAD) {
        return BP_LWIP_UDP_ARGUMENT;
    }
    if (capacity < total) {
        return BP_LWIP_UDP_CAPACITY;
    }
    memset(packet, 0, 28);
    packet[0] = 0x45;
    write16(packet + 2, (uint16_t)total);
    write16(packet + 4, (uint16_t)sequence);
    packet[8] = 64;
    packet[9] = 17;
    packet[12] = packet[16] = 10;
    packet[15] = 1;
    packet[19] = 2;
    write16(packet + 20, 49152);
    write16(packet + 22, 7);
    write16(packet + 24, (uint16_t)(8u + payload_len));
    for (size_t i = 0; i < payload_len; ++i) {
        packet[28 + i] = (uint8_t)((sequence >> (8u * (i & 3u))) ^
                                  (uint32_t)(i * 29u + (i >> 3)));
    }
    write16(packet + 10, finish_checksum(add_words(0, packet, 20)));
    checksum = udp_checksum(packet, 8u + payload_len);
    write16(packet + 26, checksum == 0 ? 0xffffu : checksum);
    *packet_len = total;
    return BP_LWIP_UDP_OK;
}

static int valid_packet(const uint8_t *packet, size_t length, int reply)
{
    const uint8_t peer[4] = {10, 0, 0, 1};
    const uint8_t server[4] = {10, 0, 0, 2};
    if (packet == NULL || length < 28 || length > BP_LWIP_UDP_MAX_PACKET ||
        packet[0] != 0x45 || packet[1] != 0 || read16(packet + 2) != length ||
        read16(packet + 6) != 0 || packet[8] != 64 || packet[9] != 17 ||
        memcmp(packet + 12, reply ? server : peer, 4) != 0 ||
        memcmp(packet + 16, reply ? peer : server, 4) != 0 ||
        read16(packet + 20) != (reply ? 7 : 49152) ||
        read16(packet + 22) != (reply ? 49152 : 7) ||
        read16(packet + 24) != length - 20 || read16(packet + 26) == 0) {
        return 0;
    }
    return finish_checksum(add_words(0, packet, 20)) == 0 &&
           udp_checksum(packet, length - 20) == 0;
}

int bp_lwip_udp_verify_reply(const uint8_t *request, size_t request_len,
                             const uint8_t *reply, size_t reply_len,
                             uint16_t *reply_ip_id)
{
    if (!valid_packet(request, request_len, 0) ||
        !valid_packet(reply, reply_len, 1) || request_len != reply_len ||
        memcmp(request + 28, reply + 28, request_len - 28) != 0) {
        return BP_LWIP_UDP_VERIFY;
    }
    if (reply_ip_id != NULL) {
        *reply_ip_id = read16(reply + 4);
    }
    return BP_LWIP_UDP_OK;
}
