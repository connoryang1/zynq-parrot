/* Included in the ABBA target harness after its timing and ABI definitions. */
#include "cursor.h"

#define CURSOR_LEAVES 17u
#define CURSOR_KEYS (CURSOR_LEAVES * RPC_CURSOR_KEYS_PER_LEAF)
_Static_assert(BENCH_CALLS == CURSOR_KEYS + 2, "scan every key and verify EOF twice");

static struct rpc_cursor_leaf cursor_leaves[CURSOR_LEAVES];
static struct rpc_cursor fixed_cursor;

static void cursor_init(void)
{
  for (unsigned i = 0; i < CURSOR_LEAVES; i++) {
    struct rpc_cursor_leaf *leaf = &cursor_leaves[(5u * i) % CURSOR_LEAVES];
    leaf->next = i + 1 == CURSOR_LEAVES ? NULL
               : &cursor_leaves[(5u * (i + 1)) % CURSOR_LEAVES];
    for (unsigned j = 0; j < RPC_CURSOR_KEYS_PER_LEAF; j++) {
      uint64_t k = i * RPC_CURSOR_KEYS_PER_LEAF + j;
      leaf->keys[j] = k * (k + 3);
    }
  }
}

/* Both entry points use the same checked NEXT operation. A fixed invocation
 * ends at preturn. Only a retained entry resumes immediately after it. */
static inline __attribute__((always_inline, noreturn)) void cursor_serve(
    uint64_t op, uint64_t meta, int resume)
{
  struct rpc_cursor local = {.leaf = cursor_leaves};
  for (;;) {
    uint64_t badge, key = 0;
    __asm__ volatile("mv %0, s1" : "=r"(badge));
    uint64_t start = read_cycles();
    int ok = badge == CALLER_BADGE && meta == bp_rpc_request_meta(1) && op == 1;
    int present = ok && rpc_cursor_next(resume ? &local : &fixed_cursor, &key);
    register uint64_t a0 __asm__("a0") = present;
    register uint64_t a1 __asm__("a1") = key;
    register uint64_t a2 __asm__("a2") = start;
    register uint64_t a3 __asm__("a3") = read_cycles();
    register uint64_t a5 __asm__("a5") = bp_rpc_reply_meta(4, ok ? PROTECTED_RPC_OK
                                                              : PROTECTED_RPC_INVALID_ARGUMENT);
    __asm__ volatile("csrw 0x809, a0" : "+r"(a0), "+r"(a1), "+r"(a2),
                     "+r"(a3), "+r"(a5) : : "a4", "memory");
    if (!resume) for (;;) __asm__ volatile("wfi");
    op = a0;
    meta = a5;
  }
}

#define CURSOR_ENTRY(name, retained) \
  static void __attribute__((used, noinline, noreturn, aligned(64))) name( \
      uint64_t op, uint64_t w1, uint64_t w2, uint64_t w3, uint64_t w4, uint64_t meta) \
  { cursor_serve(op, meta, retained); }

CURSOR_ENTRY(cursor_fixed_entry, 0)
CURSOR_ENTRY(cursor_resumed_entry, 1)
