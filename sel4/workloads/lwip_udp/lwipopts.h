#ifndef BP_LWIP_UDP_OPTS_H
#define BP_LWIP_UDP_OPTS_H

/* Single-owner raw API, bounded static allocation, one IPv4 UDP service. */
#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_TIMERS 0
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_UDP 1
#define LWIP_UDPLITE 0
#define LWIP_TCP 0
#define LWIP_RAW 0
#define LWIP_ICMP 0
#define LWIP_IGMP 0
#define LWIP_DHCP 0
#define LWIP_AUTOIP 0
#define LWIP_DNS 0
#define LWIP_ARP 0
#define LWIP_ETHERNET 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_NETIF_LOOPBACK 0
#define IP_FORWARD 0
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define IP_OPTIONS_ALLOWED 0
#define IP_DEFAULT_TTL 64
#define UDP_TTL 64

#define MEM_ALIGNMENT 8
#define MEM_LIBC_MALLOC 0
#define MEMP_MEM_MALLOC 0
#define MEM_SIZE 16384
#define MEMP_NUM_UDP_PCB 1
#define MEMP_NUM_PBUF 4
#define PBUF_POOL_SIZE 4
#define PBUF_POOL_BUFSIZE 1536

/* Checksum work is part of the actual lwIP operation in both directions. */
#define CHECKSUM_GEN_IP 1
#define CHECKSUM_GEN_UDP 1
#define CHECKSUM_CHECK_IP 1
#define CHECKSUM_CHECK_UDP 1
#define LWIP_CHECKSUM_ON_COPY 0
#define LWIP_CHECKSUM_CTRL_PER_NETIF 0
#define LWIP_STATS 0

#endif
