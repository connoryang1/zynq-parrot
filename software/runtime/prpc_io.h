#ifndef PRPC_IO_H
#define PRPC_IO_H
#include "prpc.h"
#include <errno.h>
#include <sys/socket.h>
static inline int prpc_send(int fd, const prpc_packet *p)
{
    if (!prpc_packet_valid(p)) return 0;
    ssize_t n;
    do { n = send(fd, p, prpc_packet_size(p), MSG_NOSIGNAL); }
    while (n < 0 && errno == EINTR);
    return n == (ssize_t)prpc_packet_size(p);
}
static inline int prpc_receive(int fd, prpc_packet *p)
{
    ssize_t n;
    memset(p, 0, sizeof(*p));
    do { n = recv(fd, p, sizeof(*p), MSG_TRUNC); } while (n < 0 && errno == EINTR);
    return n >= (ssize_t)offsetof(prpc_packet, data) &&
           n <= (ssize_t)sizeof(*p) && prpc_packet_valid(p) &&
           n == (ssize_t)prpc_packet_size(p);
}
#endif
