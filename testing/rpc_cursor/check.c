#include <assert.h>
#include <stdio.h>
#include "cursor.h"

enum { LEAVES = 17, KEYS = LEAVES * RPC_CURSOR_KEYS_PER_LEAF };
static struct rpc_cursor_leaf leaves[LEAVES];
static unsigned replies;

static uint64_t expected_key(unsigned index)
{
    return (uint64_t)index * index + 3u * index;
}

/* Stand in for a successful reply and the next request. Keeping this out of
 * line exposes which cursor values the RISC-V compiler keeps across replies. */
static __attribute__((noinline)) void checked_reply(int present, uint64_t key)
{
    assert(present == (replies < KEYS));
    assert(key == (present ? expected_key(replies) : 0));
    replies++;
}

/* One invocation starts and finishes here. Let the compiler elide any
 * private-state accesses that the current key does not require. */
static __attribute__((noinline)) int fixed_next(struct rpc_cursor *state, uint64_t *key)
{
    return rpc_cursor_next(state, key);
}

static __attribute__((noinline)) void resumed_scan(const struct rpc_cursor_leaf *first)
{
    struct rpc_cursor cursor = {.leaf = first};
    while (replies < KEYS + 2) {
        uint64_t key;
        int present = rpc_cursor_next(&cursor, &key);
        checked_reply(present, key);
    }
}

int main(void)
{
    /* Permute physical leaf order while returning monotonically ordered keys. */
    for (unsigned leaf = 0; leaf < LEAVES; leaf++) {
        struct rpc_cursor_leaf *node = &leaves[(leaf * 5u) % LEAVES];
        node->next = leaf + 1 < LEAVES ? &leaves[((leaf + 1) * 5u) % LEAVES] : NULL;
        for (unsigned i = 0; i < RPC_CURSOR_KEYS_PER_LEAF; i++)
            node->keys[i] = expected_key(leaf * RPC_CURSOR_KEYS_PER_LEAF + i);
    }
    struct rpc_cursor private_state = {.leaf = leaves};
    for (unsigned i = 0; i < KEYS + 2; i++) {
        uint64_t key;
        int present = fixed_next(&private_state, &key);
        checked_reply(present, key);
    }
    assert(private_state.leaf == NULL && replies == KEYS + 2);
    replies = 0;
    resumed_scan(leaves);
    assert(replies == KEYS + 2);
    printf("PASS fixed and resumed cursor: %u ordered keys, %u leaves, two EOF replies each\n",
           KEYS, LEAVES);
}
