#ifndef RPC_CURSOR_H
#define RPC_CURSOR_H

#include <stdint.h>

#define RPC_CURSOR_KEYS_PER_LEAF 8u

struct rpc_cursor_leaf {
    const struct rpc_cursor_leaf *next;
    uint64_t keys[RPC_CURSOR_KEYS_PER_LEAF];
};

struct rpc_cursor {
    const struct rpc_cursor_leaf *leaf;
    unsigned slot;
};

/* The caller supplies a valid cursor, initially positioned at the first leaf.
 * A NULL leaf marks end of scan. The return value distinguishes EOF from key 0. */
static inline int rpc_cursor_next(struct rpc_cursor *cursor, uint64_t *key)
{
    if (!cursor->leaf) {
        *key = 0;
        return 0;
    }
    *key = cursor->leaf->keys[cursor->slot++];
    if (cursor->slot == RPC_CURSOR_KEYS_PER_LEAF) {
        cursor->leaf = cursor->leaf->next;
        cursor->slot = 0;
    }
    return 1;
}

#endif
