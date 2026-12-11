#include <stdint.h>
#include <string.h>
#include <sel4/config.h>

#include "sel4_rpc_search_service.h"

static inline uint64_t search_read_cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    /* rdcycle is intentionally unavailable in the clean protected-server CSR
     * image. BlackParrot's 0xCC0 counter is core-wide and is therefore also
     * the correct common timebase across caller/server context transitions. */
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(value) : : "memory");
#endif
    return value;
}

/* Server-private key-value table: open addressing over 4,096 slots with
 * 2,048 resident keys, populated deterministically on first use. A GET is
 * the canonical small operation of an isolated storage component. */
#define SEL4_RPC_KV_SLOTS 4096u
static uint64_t kv_keys[SEL4_RPC_KV_SLOTS];
static uint64_t kv_values[SEL4_RPC_KV_SLOTS];
static int kv_ready;

static inline uint64_t kv_hash(uint64_t key)
{
    key ^= key >> 33;
    key *= UINT64_C(0xff51afd7ed558ccd);
    key ^= key >> 33;
    return key;
}

static void kv_init(void)
{
    for (uint64_t i = 1; i <= SEL4_RPC_KV_SLOTS / 2; i++) {
        const uint64_t key = i * UINT64_C(0x9e3779b97f4a7c15);
        uint64_t slot = kv_hash(key) & (SEL4_RPC_KV_SLOTS - 1);
        while (kv_keys[slot] != 0) {
            slot = (slot + 1) & (SEL4_RPC_KV_SLOTS - 1);
        }
        kv_keys[slot] = key;
        kv_values[slot] = key ^ UINT64_C(0x5a5a5a5a5a5a5a5a);
    }
    kv_ready = 1;
}

uint64_t sel4_rpc_kv_key(uint64_t index)
{
    return (1 + index % (SEL4_RPC_KV_SLOTS / 2)) * UINT64_C(0x9e3779b97f4a7c15);
}

/* Server-private B+tree index over the same 2,048 keys: fanout 16, three
 * levels (root of 8 separators, 8 inner nodes, 128 leaves of 16 keys and
 * values). Leaves alone are 32 KiB, so a lookup walks real index memory. A
 * point lookup in an isolated index is the canonical storage-engine call. */
#define BT_FANOUT 16u
#define BT_KEYS (SEL4_RPC_KV_SLOTS / 2)
#define BT_LEAVES (BT_KEYS / BT_FANOUT)
#define BT_INNER (BT_LEAVES / BT_FANOUT)
static uint64_t bt_root[BT_INNER];
static uint64_t bt_inner[BT_INNER][BT_FANOUT];
/* Initial sorting spans all leaf keys. Keep them in a single C array so
 * both sorting and per-leaf lookup index the same array object. */
static uint64_t bt_leaf_keys[BT_KEYS];
static uint64_t bt_leaf_values[BT_LEAVES][BT_FANOUT];
static int bt_ready;

static void bt_sift(uint64_t *a, unsigned start, unsigned end)
{
    unsigned root = start;
    while (2 * root + 1 < end) {
        unsigned child = 2 * root + 1;
        if (child + 1 < end && a[child] < a[child + 1]) {
            child++;
        }
        if (a[root] >= a[child]) {
            return;
        }
        const uint64_t t = a[root];
        a[root] = a[child];
        a[child] = t;
        root = child;
    }
}

static void bt_init(void)
{
    for (unsigned i = 0; i < BT_KEYS; i++) {
        bt_leaf_keys[i] = sel4_rpc_kv_key(i);
    }
    for (unsigned i = BT_KEYS / 2; i-- > 0;) {
        bt_sift(bt_leaf_keys, i, BT_KEYS);
    }
    for (unsigned end = BT_KEYS; end-- > 1;) {
        const uint64_t t = bt_leaf_keys[0];
        bt_leaf_keys[0] = bt_leaf_keys[end];
        bt_leaf_keys[end] = t;
        bt_sift(bt_leaf_keys, 0, end);
    }
    for (unsigned leaf = 0; leaf < BT_LEAVES; leaf++) {
        const uint64_t *keys = &bt_leaf_keys[leaf * BT_FANOUT];
        for (unsigned i = 0; i < BT_FANOUT; i++) {
            bt_leaf_values[leaf][i] = keys[i] ^ UINT64_C(0xa5a5a5a5a5a5a5a5);
        }
        bt_inner[leaf / BT_FANOUT][leaf % BT_FANOUT] = keys[BT_FANOUT - 1];
    }
    for (unsigned node = 0; node < BT_INNER; node++) {
        bt_root[node] = bt_inner[node][BT_FANOUT - 1];
    }
    bt_ready = 1;
}

static protected_rpc_status_t sel4_rpc_btree_get(uint64_t key,
                                                 protected_rpc_message_t *reply)
{
    if (!bt_ready) {
        bt_init();
    }
    /* Each level holds the maximum key of every child; descend into the
     * first child whose maximum is >= key. */
    unsigned node = 0;
    while (node + 1 < BT_INNER && bt_root[node] < key) {
        node++;
    }
    unsigned leaf = 0;
    while (leaf + 1 < BT_FANOUT && bt_inner[node][leaf] < key) {
        leaf++;
    }
    const uint64_t *leaf_keys = &bt_leaf_keys[(node * BT_FANOUT + leaf) * BT_FANOUT];
    reply->length = 2;
    reply->words[0] = 0;
    reply->words[1] = 0;
    for (unsigned i = 0; i < BT_FANOUT; i++) {
        if (leaf_keys[i] == key) {
            reply->words[0] = 1;
            reply->words[1] = bt_leaf_values[node * BT_FANOUT + leaf][i];
            break;
        }
    }
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t sel4_rpc_kv_get(uint64_t op, uint64_t key,
                                       protected_rpc_message_t *reply)
{
    if (op == SEL4_RPC_OP_BTREE_GET) {
        return sel4_rpc_btree_get(key, reply);
    }
    if (op != SEL4_RPC_OP_KV_GET) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    if (!kv_ready) {
        kv_init();
    }
    uint64_t slot = kv_hash(key) & (SEL4_RPC_KV_SLOTS - 1);
    for (unsigned probe = 0; probe < SEL4_RPC_KV_SLOTS; probe++) {
        if (kv_keys[slot] == key) {
            reply->length = 2;
            reply->words[0] = 1;
            reply->words[1] = kv_values[slot];
            return PROTECTED_RPC_OK;
        }
        if (kv_keys[slot] == 0) {
            break;
        }
        slot = (slot + 1) & (SEL4_RPC_KV_SLOTS - 1);
    }
    reply->length = 2;
    reply->words[0] = 0;
    reply->words[1] = 0;
    return PROTECTED_RPC_OK;
}

/* Calibrated dependent compute kernel: `iterations` xorshift steps. Used to
 * sweep useful work per call independently of memory behaviour. */
protected_rpc_status_t sel4_rpc_compute(uint64_t op, uint64_t iterations,
                                        protected_rpc_message_t *reply)
{
    if (op != SEL4_RPC_OP_COMPUTE || iterations > (UINT64_C(1) << 20)) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    uint64_t x = UINT64_C(0x243f6a8885a308d3);
    for (uint64_t i = 0; i < iterations; i++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
    }
    reply->length = 1;
    reply->words[0] = x;
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t sel4_rpc_bounded_search_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie)
{
    if (context == NULL) {
        return PROTECTED_RPC_DENIED;
    }
    if (cookie != NULL) {
        const uint64_t *allowed = cookie;
        const uint64_t badge = protected_rpc_caller_badge(context);
        if (badge != allowed[0] && (allowed[1] == 0 || badge != allowed[1])) {
            return PROTECTED_RPC_DENIED;
        }
    }
#ifdef SEL4_RPC_FAULT_INJECTION
    if (request != NULL && request->length == 4
        && request->words[3] == SEL4_RPC_FAULT_NEEDLE) {
        __asm__ volatile(".word 0" : : : "memory");
    }
    if (request != NULL && request->length == 4
        && request->words[3] == SEL4_RPC_FAULT_OUTSIDE_USER_NEEDLE) {
        /* Diagnostic fault PCs are not entry addresses. Jump into the
         * negative Sv39 half to require an instruction fault outside the
         * admitted positive-user range, then authenticated kernel cleanup. */
        const uintptr_t target = UINT64_C(0xffffffc000000000);
        __asm__ volatile("jalr zero, 0(%0)" : : "r"(target) : "memory");
    }
#endif
    if (request != NULL && request->length == 1) {
        reply->length = 1;
        reply->words[0] = request->words[0] + 1;
        return PROTECTED_RPC_OK;
    }
    if (request != NULL && request->length == 2) {
        return sel4_rpc_kv_get(request->words[0], request->words[1], reply);
    }
    if (request != NULL && request->length == 3) {
        return sel4_rpc_compute(request->words[0], request->words[1], reply);
    }
    const uint64_t service_entry_cycles = search_read_cycles();
    protected_rpc_buffer_ref_t ref;
    protected_rpc_buffer_view_t view;
    if (request->length != 4
        || !protected_rpc_decode_buffer(request, 0, &ref)
        || request->words[3] > UINT8_MAX) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    protected_rpc_status_t status = protected_rpc_resolve_buffer(
        context, ref, PROTECTED_RPC_ACCESS_READ, &view);
    if (status != PROTECTED_RPC_OK) {
        return status;
    }

    const unsigned char *bytes = view.data;
    const unsigned char *match = memchr(
        bytes, (int)request->words[3], (size_t)view.length);
    const unsigned char *terminator = memchr(bytes, 0, (size_t)view.length);
    reply->length = 4;
    reply->words[0] = match == NULL ? view.length
                                    : (uint64_t)(match - bytes);
    reply->words[1] = terminator == NULL ? view.length
                                         : (uint64_t)(terminator - bytes);
    reply->words[2] = service_entry_cycles;
    reply->words[3] = search_read_cycles();
    return PROTECTED_RPC_OK;
}

/* Multi-get front end. Requests are ASCII lines "MGET <hex16> ...\n"; the
 * client parses each key, looks it up through the supplied backend and
 * formats "VAL <hex16> ...\n", hashing the reply with FNV-1a. All parsing and
 * formatting is ordinary client work charged to every backend equally. */
#define KVAPP_LINE_BYTES (5u + 17u * SEL4_RPC_KVAPP_MAX_KEYS + 2u)
static char kvapp_requests[SEL4_RPC_KVAPP_REQUESTS][KVAPP_LINE_BYTES];
static int kvapp_ready;

static const char kvapp_hex[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                   '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

static char *kvapp_put_hex(char *out, uint64_t value)
{
    for (int shift = 60; shift >= 0; shift -= 4) {
        *out++ = kvapp_hex[(value >> shift) & 0xf];
    }
    return out;
}

static void kvapp_init(void)
{
    uint64_t state = UINT64_C(0x243f6a8885a308d3);
    for (unsigned r = 0; r < SEL4_RPC_KVAPP_REQUESTS; r++) {
        const unsigned keys = 1u + (r * 5u) % SEL4_RPC_KVAPP_MAX_KEYS;
        char *out = kvapp_requests[r];
        *out++ = 'M'; *out++ = 'G'; *out++ = 'E'; *out++ = 'T';
        for (unsigned k = 0; k < keys; k++) {
            state = state * UINT64_C(6364136223846793005)
                    + UINT64_C(1442695040888963407);
            *out++ = ' ';
            out = kvapp_put_hex(out, sel4_rpc_kv_key(state >> 33));
        }
        *out++ = '\n';
        *out = '\0';
    }
    kvapp_ready = 1;
}

static int kvapp_hex_digit(char c, uint64_t *digit)
{
    if (c >= '0' && c <= '9') {
        *digit = (uint64_t)(c - '0');
    } else if (c >= 'a' && c <= 'f') {
        *digit = (uint64_t)(c - 'a' + 10);
    } else {
        return 0;
    }
    return 1;
}

static uint64_t kvapp_handle(const char *line, char *reply,
                             sel4_rpc_kvapp_lookup_t lookup, sel4_rpc_batch_lookup_t batch, void *ctx,
                             sel4_rpc_kvapp_result_t *out)
{
    const char *in = line;
    char *rp = reply;
    if (in[0] != 'M' || in[1] != 'G' || in[2] != 'E' || in[3] != 'T') {
        out->failures++;
        return 0;
    }
    in += 4;
    *rp++ = 'V'; *rp++ = 'A'; *rp++ = 'L';
    unsigned count = 0;
    uint64_t keys[SEL4_RPC_KVAPP_MAX_KEYS], values[SEL4_RPC_KVAPP_MAX_KEYS] = {0};
    while (*in == ' ') {
        if (count >= SEL4_RPC_KVAPP_MAX_KEYS) { out->failures++; return 0; }
        in++;
        uint64_t key = 0;
        for (unsigned i = 0; i < 16; i++) {
            uint64_t digit;
            if (!kvapp_hex_digit(*in++, &digit)) {
                out->failures++;
                return 0;
            }
            key = (key << 4) | digit;
        }
        keys[count++] = key;
    }
    if (batch) {
        if (!batch(ctx, count, keys, values)) out->failures++;
    } else {
        for (unsigned i = 0; i < count; i++)
            if (!lookup(ctx, keys[i], &values[i])) out->failures++;
    }
    out->lookups += count;
    for (unsigned i = 0; i < count; i++) {
        *rp++ = ' ';
        rp = kvapp_put_hex(rp, values[i]);
    }
    *rp++ = '\n';
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    for (const char *p = reply; p < rp; p++) {
        hash = (hash ^ (uint8_t)*p) * UINT64_C(0x100000001b3);
    }
    return hash;
}

void sel4_rpc_kvapp_run(sel4_rpc_kvapp_lookup_t lookup, sel4_rpc_batch_lookup_t batch, void *ctx,
                        uint64_t (*clock)(void), uint64_t *cycles,
                        sel4_rpc_kvapp_result_t *out)
{
    char reply[KVAPP_LINE_BYTES];
    if (!kvapp_ready) {
        kvapp_init();
    }
    out->checksum = 0;
    out->lookups = 0;
    out->failures = 0;
    out->total_cycles = 0;
    for (unsigned r = 0; r < SEL4_RPC_KVAPP_REQUESTS; r++) {
        const uint64_t start = clock();
        const uint64_t hash = kvapp_handle(kvapp_requests[r], reply, lookup, batch,
                                           ctx, out);
        const uint64_t elapsed = clock() - start;
        out->checksum = out->checksum * UINT64_C(31) + hash;
        if (r >= SEL4_RPC_KVAPP_WARMUP) {
            cycles[r - SEL4_RPC_KVAPP_WARMUP] = elapsed;
            out->total_cycles += elapsed;
        }
    }
}
