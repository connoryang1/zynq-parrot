#include "library_workloads.h"
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t copied, moved, cleared;

void *counted_copy(void *dst, const void *src, size_t n)
{
    copied += n;
    return memcpy(dst, src, n);
}

void *counted_move(void *dst, const void *src, size_t n)
{
    moved += n;
    return memmove(dst, src, n);
}

void *counted_clear(void *dst, int value, size_t n)
{
    cleared += n;
    return memset(dst, value, n);
}

/* Experimental wire order. Both sides present the existing semantic order
 * to the caller and library, including output lengths returned by the plugin. */
static const prpc_plugin *original_plugin;

static int output_first_call(void *cookie, const prpc_call *request, prpc_result *result)
{
    prpc_client *client = cookie;
    if (request->count != 2)
        return client->call(client->cookie, request, result);
    assert(request->buffers[0].flags == PRPC_IN && request->buffers[1].flags == PRPC_OUT);
    prpc_call swapped = *request;
    swapped.buffers[0] = request->buffers[1];
    swapped.buffers[1] = request->buffers[0];
    int rc = client->call(client->cookie, &swapped, result);
    if (!rc) {
        size_t size = result->sizes[0];
        result->sizes[0] = result->sizes[1];
        result->sizes[1] = size;
    }
    return rc;
}

static int output_first_invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                               prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    if (count != 2)
        return original_plugin->invoke(ctx, method, words, buffers, count, result);
    prpc_buffer original[] = {buffers[1], buffers[0]};
    int rc = original_plugin->invoke(ctx, method, words, original, count, result);
    buffers[0] = original[1];
    buffers[1] = original[0];
    return rc;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[3], "input-first") && strcmp(argv[3], "output-first"))) return 2;
    const int output_first = !strcmp(argv[3], "output-first");
    const unsigned library = (unsigned)strtoul(argv[1], NULL, 10);
    void *so = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    assert(so);
    const prpc_plugin *plugin = dlsym(so, "prpc_plugin_v1");
    assert(plugin);
    original_plugin = plugin;
    prpc_plugin reordered = *plugin;
    reordered.invoke = output_first_invoke;
    _Alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
    prpc_direct direct;
    for (size_t i = 0; i < prpc_library_fixture_count; i++) {
        const prpc_fixture *f = &prpc_library_fixtures[i];
        if (f->library != library) continue;
        assert(prpc_direct_initialize(&direct, output_first ? &reordered : plugin, 0, persistent, sizeof(persistent),
                                      scratch, sizeof(scratch)) == PRPC_OK);
        prpc_client transport = prpc_direct_client(&direct);
        prpc_client client = output_first ? (prpc_client){&transport, output_first_call} : transport;
        unsigned char output[4096];
        memset(output, 0xa5, sizeof(output));
        prpc_result result;
        assert(prpc_library_operation(&client, f, output, &result) == PRPC_OK);
        assert(prpc_library_verify(f, output, &result));
        memset(output, 0xa5, sizeof(output));
        copied = moved = cleared = 0;
        assert(prpc_library_operation(&client, f, output, &result) == PRPC_OK);
        assert(prpc_library_verify(f, output, &result));
        printf("%s,%s,%u,%zu,%zu,%zu,%zu,%zu\n", argv[3], f->name, prpc_library_call_count(f),
               f->input_size, f->output_size, copied, moved, cleared);
        prpc_direct_close(&direct);
    }
    return dlclose(so) != 0;
}
