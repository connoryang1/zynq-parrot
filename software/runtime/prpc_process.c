#define _GNU_SOURCE
#include "prpc_process.h"
#include "prpc_internal.h"
#include <string.h>
#include "prpc_io.h"
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>

struct prpc_process {
    int fd, busy, poisoned;
    pid_t pid;
    uint64_t sequence;
    unsigned timeout;
    prpc_callback_fn callback;
    void *cookie;
};
static int64_t milliseconds(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return -1;
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void poison(prpc_process *p)
{
    p->poisoned = 1;
    /* The worker has its own process group; also stop descendants that hold
     * the channel open. This is resource cleanup, not a syscall sandbox. */
    kill(-p->pid, SIGKILL);
    kill(p->pid, SIGKILL);
}
static int exchange(prpc_process *p, prpc_packet *packet)
{
    if (p->busy) return PRPC_BUSY;
    if (p->poisoned) return PRPC_REVOKED;
    p->busy = 1;
    const uint32_t kind = packet->kind;
    const uint64_t seq = ++p->sequence;
    packet->sequence = seq;
    int rc = PRPC_COMMITTED_FAILED;
    int64_t deadline = milliseconds() + p->timeout;
    if (!prpc_send(p->fd, packet)) goto failed;
    unsigned callbacks = 0;
    for (;;) {
        int64_t remaining = deadline - milliseconds();
        if (remaining <= 0) { rc = PRPC_TIMEOUT; goto failed; }
        struct pollfd f = {p->fd, POLLIN, 0};
        int ready = poll(&f, 1, (int)remaining);
        if (ready < 0 && errno == EINTR) continue;
        if (!ready) { rc = PRPC_TIMEOUT; goto failed; }
        if (ready < 0 || !prpc_receive(p->fd, packet)) goto failed;
        if (packet->sequence != seq) { rc = PRPC_PROTOCOL; goto failed; }
        if (packet->kind != PRPC_CALLBACK) break;
        if (++callbacks > PRPC_CALLBACK_LIMIT || packet->count || packet->used) {
            rc = PRPC_PROTOCOL; goto failed;
        }
        uint64_t output[4] = {0};
        packet->status = p->callback ? p->callback(p->cookie, packet->method,
            packet->words, output) : PRPC_UNSUPPORTED;
        memcpy(packet->words, output, sizeof(output));
        packet->kind = PRPC_CALLBACK_REPLY;
        /* User callbacks must return promptly; elapsed time still consumes
         * the original deadline, but arbitrary host code cannot be preempted. */
        if (!prpc_send(p->fd, packet)) goto failed;
    }
    if (packet->kind != kind || packet->status < PRPC_OK ||
        packet->status > PRPC_PROTOCOL ||
        (packet->status != PRPC_OK && packet->status != PRPC_INVALID &&
         packet->status != PRPC_BUSY && packet->status != PRPC_REVOKED)) { rc = PRPC_PROTOCOL; goto failed; }
    if (packet->status == PRPC_REVOKED) poison(p);
    p->busy = 0;
    return packet->status;
failed:
    poison(p);
    p->busy = 0;
    return rc;
}

int prpc_process_open(prpc_process **out, const prpc_process_config *c, int *init_status)
{
    if (!out) return PRPC_INVALID;
    *out = NULL;
    if (init_status) *init_status = 0;
    if (!c || !c->worker_path || !c->plugin_path ||
        c->config_size > PRPC_DATA_SIZE || (!c->config && c->config_size) ||
        !c->timeout_ms || c->timeout_ms > INT_MAX) return PRPC_INVALID;
    struct sigaction child_action;
    if (sigaction(SIGCHLD, NULL, &child_action) ||
        child_action.sa_handler == SIG_IGN || (child_action.sa_flags & SA_NOCLDWAIT))
        return PRPC_UNSUPPORTED;
    prpc_process *p = calloc(1, sizeof(*p));
    if (!p) return PRPC_NOMEM;
    int fd[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fd)) {
        free(p); return PRPC_NOT_STARTED;
    }
    /* Normalize the channel even when the application closed standard FDs. */
    for (unsigned i = 0; i < 2; i++) {
        int normalized = fcntl(fd[i], F_DUPFD_CLOEXEC, 4);
        if (normalized < 0) { close(fd[0]); close(fd[1]); free(p); return PRPC_NOT_STARTED; }
        close(fd[i]);
        fd[i] = normalized;
    }
    /* Worker gets the channel on 3 and closes other FDs before dlopen. */
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    int e = posix_spawn_file_actions_init(&actions);
    if (e) { close(fd[0]); close(fd[1]); free(p); return PRPC_NOT_STARTED; }
    int attr_ready = !posix_spawnattr_init(&attr);
    if (!attr_ready) e = 1;
    if (!e) e = posix_spawn_file_actions_adddup2(&actions, fd[1], 3);
    if (!e && fd[0] != 3) e = posix_spawn_file_actions_addclose(&actions, fd[0]);
    if (!e && fd[1] != 3) e = posix_spawn_file_actions_addclose(&actions, fd[1]);
    if (!e) e = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    if (!e) e = posix_spawnattr_setpgroup(&attr, 0);
    char *const argv[] = {(char *)c->worker_path, (char *)c->plugin_path, NULL};
    char *const env[] = {NULL};
    if (!e) e = posix_spawn(&p->pid, c->worker_path, &actions, &attr, argv, env);
    posix_spawn_file_actions_destroy(&actions);
    if (attr_ready) posix_spawnattr_destroy(&attr);
    close(fd[1]);
    if (e) { close(fd[0]); free(p); return PRPC_NOT_STARTED; }
    p->fd = fd[0];
    p->timeout = c->timeout_ms;
    p->callback = c->callback;
    p->cookie = c->callback_cookie;
    prpc_packet packet = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT,
                           .used = (uint32_t)c->config_size};
    if (c->config_size) memcpy(packet.data, c->config, c->config_size);
    int rc = exchange(p, &packet);
    if (rc == PRPC_OK && packet.service_status) {
        if (init_status) *init_status = packet.service_status;
        rc = PRPC_COMMITTED_FAILED;
    }
    if (rc != PRPC_OK) { poison(p); prpc_process_close(p); return rc; }
    *out = p;
    return PRPC_OK;
}
int prpc_process_call(prpc_process *p, const prpc_call *c, prpc_result *r)
{
    if (!p || !c || !r) return PRPC_INVALID;
    if (p->busy || p->poisoned) {
        memset(r, 0, sizeof(*r));
        return p->busy ? PRPC_BUSY : PRPC_REVOKED;
    }
    prpc_call original = *c;
    if (prpc_call_validate(&original, NULL) || !prpc_result_disjoint(&original, r))
        return PRPC_INVALID;
    memset(r, 0, sizeof(*r));
    prpc_packet packet;
    int rc = prpc_pack(&original, &packet);
    if (rc) return rc;
    rc = exchange(p, &packet);
    if (!rc) {
        rc = prpc_unpack(&original, &packet, r);
        if (rc) poison(p);
    }
    return rc;
}
int prpc_process_close(prpc_process *p)
{
    if (!p) return PRPC_INVALID;
    if (p->busy) return PRPC_BUSY;
    int rc = PRPC_OK;
    if (!p->poisoned) {
        prpc_packet packet = {.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
        rc = exchange(p, &packet);
    }
    poison(p);
    close(p->fd);
    while (waitpid(p->pid, NULL, 0) < 0 && errno == EINTR) {}
    free(p);
    return rc;
}

static int client_call(void *cookie, const prpc_call *call, prpc_result *result)
{ return prpc_process_call(cookie, call, result); }
prpc_client prpc_process_client(prpc_process *process)
{ return (prpc_client){process, client_call}; }
