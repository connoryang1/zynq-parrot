#include <assert.h>

#include "sel4_rpc_search_service.h"

static void check(uint64_t key, unsigned present)
{
    protected_rpc_message_t reply = {0};
    assert(sel4_rpc_kv_get(SEL4_RPC_OP_BTREE_GET, key, &reply) == PROTECTED_RPC_OK);
    assert(reply.length == 2 && reply.words[0] == present);
    assert(reply.words[1] == (present ? key ^ UINT64_C(0xa5a5a5a5a5a5a5a5) : 0));
}

int main(void)
{
    /* Every inserted key and its absent neighbors exercise both sides of
     * the leaf and inner separators, including the first and last leaf. */
    check(0, 0);
    for (uint64_t i = 1; i <= 2048; ++i) {
        const uint64_t key = i * UINT64_C(0x9e3779b97f4a7c15);
        check(key, 1);
        check(key - 1, 0);
        check(key + 1, 0);
    }
    check(UINT64_MAX, 0);
}
