#include "library_workloads.h"
#include <string.h>

static int checked(const prpc_client *client, uint32_t method, const prpc_buffer *b,
                    size_t count, prpc_result *r)
{
    int rc = prpc_invoke(client, method, NULL, b, count, r);
    return rc ? rc : r->service_status;
}
unsigned prpc_library_call_count(const prpc_fixture *f)
{
    return f->operation == OP_HASH_STREAM ? 4 : f->operation == OP_INFLATE_STREAM ? 3 : 1;
}
int prpc_library_operation(const prpc_client *client, const prpc_fixture *f,
                            unsigned char output[4096], prpc_result *r)
{
    prpc_buffer b[2];
    int rc;
    if (f->operation == OP_JSON) {
        b[0] = prpc_input(f->input, f->input_size);
        return checked(client, 1, b, 1, r);
    }
    if (f->operation == OP_LZ4 || f->operation == OP_HASH) {
        b[0] = prpc_input(f->input, f->input_size);
        b[1] = prpc_output(output, f->output_size + 32);
        return checked(client, f->operation == OP_HASH ? 3 : 1, b, 2, r);
    }
    rc = checked(client, 0, NULL, 0, r);
    if (rc || (int64_t)r->words[0]) return rc ? rc : PRPC_PROTOCOL;
    const size_t split = f->input_size / 2;
    if (f->operation == OP_HASH_STREAM) {
        b[0] = prpc_input(f->input, split);
        rc = checked(client, 1, b, 1, r);
        if (rc || (int64_t)r->words[0]) return rc ? rc : PRPC_PROTOCOL;
        b[0] = prpc_input(f->input + split, f->input_size - split);
        rc = checked(client, 1, b, 1, r);
        if (rc || (int64_t)r->words[0]) return rc ? rc : PRPC_PROTOCOL;
        b[0] = prpc_output(output, 64);
        return checked(client, 2, b, 1, r);
    }
    if (f->operation != OP_INFLATE_STREAM) return PRPC_INVALID;
    b[0] = prpc_input(f->input, split);
    b[1] = prpc_output(output, f->output_size + 32);
    rc = checked(client, 1, b, 2, r);
    if (rc || (int64_t)r->words[0] != 0 || r->words[1] != split ||
        r->sizes[1] > f->output_size) return rc ? rc : PRPC_PROTOCOL;
    const size_t produced = r->sizes[1];
    b[0] = prpc_input(f->input + split, f->input_size - split);
    b[1] = prpc_output(output + produced, f->output_size + 32 - produced);
    rc = checked(client, 1, b, 2, r);
    if (rc || (int64_t)r->words[0] != 1 || r->words[1] != f->input_size - split ||
        r->sizes[1] > f->output_size - produced) return rc ? rc : PRPC_PROTOCOL;
    /* Canonical transaction result: total produced bytes, while words retain
     * library status, last-call consumption and private allocator high-water. */
    r->sizes[1] += produced;
    return 0;
}
int prpc_library_verify(const prpc_fixture *f, const unsigned char output[4096],
                        const prpc_result *r)
{
    if (r->service_status) return 0;
    if (f->operation == OP_JSON)
        return r->words[0] == f->scalar && r->words[1] == 1 && r->words[2] == f->input_size;
    unsigned index = f->operation == OP_HASH_STREAM ? 0 : 1;
    if (r->sizes[index] != f->output_size || memcmp(output, f->expected, f->output_size)) return 0;
    if (f->operation == OP_LZ4 && r->words[0] != f->output_size) return 0;
    if ((f->operation == OP_HASH || f->operation == OP_HASH_STREAM) && r->words[0]) return 0;
    if (f->operation == OP_INFLATE_STREAM &&
        (r->words[0] != 1 || r->words[3] < 32768 || r->words[3] > 65536)) return 0;
    for (size_t i = f->output_size; i < f->output_size + 32; i++)
        if (output[i] != 0xa5) return 0;
    return 1;
}
static int direct_call(void *cookie, const prpc_call *request, prpc_result *r)
{
    prpc_direct *d = cookie;
    memset(r, 0, sizeof(*r));
    if (!d->raw) {
        prpc_packet p;
        int rc = prpc_pack(request, &p);
        if (rc) return rc;
        prpc_dispatch(&d->server, &p);
        return prpc_unpack(request, &p, r);
    }
    prpc_buffer views[PRPC_MAX_BUFFERS];
    memcpy(views, request->buffers, request->count * sizeof(*views));
    d->server.context.scratch.used = 0;
    d->server.context.callbacks = 0;
    r->service_status = d->server.plugin->invoke(&d->server.context, request->method,
        request->words, views, request->count, r->words);
    if (!r->service_status)
        for (unsigned i = 0; i < request->count; i++)
            if (views[i].flags & PRPC_OUT) r->sizes[i] = views[i].size;
    memset(d->server.context.scratch.base, 0, d->server.context.scratch.used);
    d->server.context.scratch.used = 0;
    return PRPC_OK;
}
prpc_client prpc_direct_client(prpc_direct *direct)
{ return (prpc_client){direct, direct_call}; }
int prpc_direct_initialize(prpc_direct *d, const prpc_plugin *plugin, int raw,
                          void *persistent, size_t persistent_size,
                          void *scratch, size_t scratch_size)
{
    *d = (prpc_direct){.raw = raw, .server = {.plugin = plugin, .context = {
        .persistent = {persistent, persistent_size, 0}, .scratch = {scratch, scratch_size, 0}}}};
    prpc_packet p = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT};
    prpc_dispatch(&d->server, &p);
    return p.status ? p.status : p.service_status;
}
void prpc_direct_close(prpc_direct *d)
{
    prpc_packet p = {.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
    prpc_dispatch(&d->server, &p);
}
