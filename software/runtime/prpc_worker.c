#define _GNU_SOURCE
#include "prpc.h"
#include <string.h>
#include "prpc_io.h"
#include <dlfcn.h>
#include <stdalign.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/resource.h>

static uint64_t sequence;
static int callback(void *cookie, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    (void)cookie;
    prpc_packet packet = {.abi = PRPC_WIRE_ABI, .kind = PRPC_CALLBACK,
                          .method = op, .sequence = sequence};
    memcpy(packet.words, in, sizeof(packet.words));
    if (!prpc_send(3, &packet) || !prpc_receive(3, &packet) ||
        packet.kind != PRPC_CALLBACK_REPLY || packet.sequence != sequence ||
        packet.method != op || packet.count || packet.used) _exit(120);
    memcpy(out, packet.words, sizeof(packet.words));
    return packet.status;
}
int main(int argc, char **argv)
{
    struct rlimit core_limit = {0, 0};
    if (setrlimit(RLIMIT_CORE, &core_limit)) return 104;
    /* Close application descriptors before any plugin constructor runs.
     * Enumerating the worker's own FD table is safe: it is still single-threaded. */
    DIR *directory = opendir("/proc/self/fd");
    if (!directory) return 103;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        char *end;
        long fd = strtol(entry->d_name, &end, 10);
        if (!*end && fd >= 4 && fd != dirfd(directory)) close((int)fd);
    }
    closedir(directory);
    if (argc != 2) return 100;
    void *object = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!object) { fprintf(stderr, "prpc worker: %s\n", dlerror()); return 101; }
    const prpc_plugin *plugin = dlsym(object, "prpc_plugin_v1");
    if (!plugin || plugin->abi != PRPC_ABI) return 102;
    alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
    prpc_server server = {.plugin = plugin, .context = {
        .persistent = {persistent, sizeof(persistent), 0},
        .scratch = {scratch, sizeof(scratch), 0}, .callback = callback}};
    prpc_packet packet;
    while (prpc_receive(3, &packet)) {
        sequence = packet.sequence;
        unsigned kind = packet.kind;
        prpc_dispatch(&server, &packet);
        if (!prpc_send(3, &packet)) break;
        if (kind == PRPC_CLOSE || server.state == 2) break;
    }
    /* A fault/forced termination cannot safely run arbitrary destructors. */
    dlclose(object);
    return 0;
}
