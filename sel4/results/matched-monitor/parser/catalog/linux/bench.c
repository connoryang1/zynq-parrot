#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdatomic.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "catalog.h"

_Static_assert(sizeof(int) == 4 && sizeof(_Atomic int) == 4 && ATOMIC_INT_LOCK_FREE == 2,
               "the shared Linux futex needs a lock-free 32-bit word");

int parse_record(const char *, unsigned);

static void fail(const char *operation)
{
    perror(operation);
    exit(EXIT_FAILURE);
}

#ifndef BLACKPARROT
static uint64_t now_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC_RAW, &t)) fail("clock_gettime");
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

#endif

static void send_word(int fd, int word)
{
    ssize_t n;
    do { n = send(fd, &word, sizeof(word), MSG_NOSIGNAL); }
    while (n < 0 && errno == EINTR);
    if (n != sizeof(word)) fail("send");
}

static int receive_word(int fd)
{
    int word;
    ssize_t n;
    do { n = recv(fd, &word, sizeof(word), MSG_TRUNC); }
    while (n < 0 && errno == EINTR);
    if (n != sizeof(word)) fail("recv");
    return word;
}

static void serve(int fd)
{
    send_word(fd, 64);
    for (;;) {
        int i = receive_word(fd);
        if (i == -1) break;
        if (i < 0 || i >= 64) _exit(2);
        send_word(fd, parse_record(catalog[i].json, catalog[i].length));
    }
    _exit(0);
}

/* One outstanding request. Release/acquire publishes the two ordinary words;
 * the shared futex parks the peer until the ownership word changes. */
struct mailbox {
    _Atomic int turn;
    int record;
    int result;
};

static void wait_turn(struct mailbox *box, int desired)
{
    int observed;
    while ((observed = atomic_load_explicit(&box->turn, memory_order_acquire)) != desired) {
        if (syscall(SYS_futex, &box->turn, FUTEX_WAIT, observed, NULL, NULL, 0) < 0
            && errno != EAGAIN && errno != EINTR) fail("futex wait");
    }
}

static void give_turn(struct mailbox *box, int desired)
{
    atomic_store_explicit(&box->turn, desired, memory_order_release);
    if (syscall(SYS_futex, &box->turn, FUTEX_WAKE, 1, NULL, NULL, 0) < 0) fail("futex wake");
}

static void serve_mailbox(struct mailbox *box)
{
    for (;;) {
        wait_turn(box, 1);
        int i = box->record;
        if (i == -1) _exit(0);
        if (i < 0 || i >= 64) _exit(2);
        box->result = parse_record(catalog[i].json, catalog[i].length);
        give_turn(box, 0);
    }
}

static uint64_t tick(void)
{
#ifdef BLACKPARROT
    uint64_t value;
    __asm__ volatile ("csrr %0,0xcc0" : "=r"(value) :: "memory");
    return value;
#else
    return now_ns();
#endif
}

enum route { DIRECT, SOCKET, FUTEX };

static uint64_t run_report(enum route route, int fd, struct mailbox *box)
{
    uint64_t start = tick();
    for (int i = 63; i >= 0; --i) {
        int value;
        if (route == DIRECT) {
            value = parse_record(catalog[i].json, catalog[i].length);
        } else if (route == SOCKET) {
            send_word(fd, i);
            value = receive_word(fd);
        } else {
            box->record = i;
            give_turn(box, 1);
            wait_turn(box, 0);
            value = box->result;
        }
        if (value != (int)catalog[i].expected) {
            fprintf(stderr, "Record %d returned %d, expected %u\n", 63-i, value, catalog[i].expected);
            exit(EXIT_FAILURE);
        }
    }
    return tick() - start;
}

static void join_worker(pid_t child)
{
    int status;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "Worker did not exit successfully\n");
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    static const enum route orders[6][3] = {
        {DIRECT, SOCKET, FUTEX}, {SOCKET, FUTEX, DIRECT}, {FUTEX, DIRECT, SOCKET},
        {FUTEX, SOCKET, DIRECT}, {DIRECT, FUTEX, SOCKET}, {SOCKET, DIRECT, FUTEX}
    };
    int sockets[2];
    struct mailbox *box = mmap(NULL, sizeof(*box), PROT_READ|PROT_WRITE,
                               MAP_SHARED|MAP_ANONYMOUS, -1, 0);
    if (box == MAP_FAILED) fail("mmap");
    atomic_init(&box->turn, 0);
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets)) fail("socketpair");
    pid_t socket_worker = fork();
    if (socket_worker < 0) fail("fork");
    if (!socket_worker) {
        close(sockets[0]);
        munmap(box, sizeof(*box));
        serve(sockets[1]);
    }
    close(sockets[1]);
    if (receive_word(sockets[0]) != 64) return EXIT_FAILURE;
    pid_t futex_worker = fork();
    if (futex_worker < 0) fail("fork");
    if (!futex_worker) {
        close(sockets[0]);
        serve_mailbox(box);
    }
    for (enum route route = DIRECT; route <= FUTEX; ++route)
        run_report(route, sockets[0], box);
    const char *unit = "ns";
#ifdef BLACKPARROT
    unit = "cycles";
#endif
    for (unsigned trial = 0; trial < 6; ++trial) {
        uint64_t elapsed[3];
        for (unsigned pos = 0; pos < 3; ++pos) {
            enum route route = orders[trial][pos];
            elapsed[route] = run_report(route, sockets[0], box);
        }
        printf("LINUX_CATALOG trial=%u records=64 unit=%s direct=%" PRIu64
               " socket=%" PRIu64 " futex=%" PRIu64 "\n", trial, unit,
               elapsed[DIRECT], elapsed[SOCKET], elapsed[FUTEX]);
    }
    send_word(sockets[0], -1);
    box->record = -1;
    give_turn(box, 1);
    close(sockets[0]);
    join_worker(socket_worker);
    join_worker(futex_worker);
    munmap(box, sizeof(*box));
    puts("LINUX_CATALOG_PASS");
    return EXIT_SUCCESS;
}
