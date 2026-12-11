#include <stdint.h>
#include "bp_utils.h"
#include "mt_seed.h"

enum { warm_steps = 128, timed_steps = 2048 };
static uint64_t stack[512] __attribute__((aligned(16)));
static volatile unsigned quantum;
static volatile uint64_t observed_peer, peer_digest;

static inline uint64_t cycles(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) :: "memory");
    return value;
}

static inline uint64_t context(void)
{
    uint64_t id;
    __asm__ volatile("csrr %0, 0x800" : "=r"(id));
    return id;
}

static __attribute__((noinline)) uint64_t advance(uint64_t state, unsigned steps)
{
    while (steps--) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
    }
    return state;
}

static void peer(void)
{
    unsigned stride = quantum;
    uint64_t state = 2;
    observed_peer = context();
    for (unsigned done = 0; done < warm_steps + timed_steps; done += stride) {
        state = advance(state, stride);
        __asm__ volatile("csrwi 0x800, 0" ::: "memory");
    }
    peer_digest = state;
    __asm__ volatile("csrwi 0x800, 0" ::: "memory");
    for (;;) {}
}

static inline void handoff(unsigned id)
{
    __asm__ volatile("csrw 0x800, %0" :: "r"(id) : "memory");
}

static int measure(unsigned id, unsigned stride)
{
    quantum = stride;
    observed_peer = peer_digest = 0;
    seed_thread(id, stack + 512, (uint64_t)peer);
    uint64_t state = 1;
    for (unsigned done = 0; done < warm_steps; done += stride) {
        state = advance(state, stride);
        handoff(id);
    }
    uint64_t start = cycles();
    for (unsigned done = 0; done < timed_steps; done += stride) {
        state = advance(state, stride);
        handoff(id);
    }
    uint64_t elapsed = cycles() - start;
    handoff(id); /* Collect peer result outside the measurement. */
    if (observed_peer != id || context() != 0 ||
        state != advance(1, warm_steps + timed_steps) ||
        peer_digest != advance(2, warm_steps + timed_steps))
        return 1;
    bp_print_string("STREAM ");
    bp_hprint_uint64(id);
    bp_print_string(" ");
    bp_hprint_uint64(stride);
    bp_print_string(" ");
    bp_hprint_uint64(elapsed);
    bp_print_string("\n");
    return 0;
}

int main(void)
{
    const unsigned order[] = {1, 2, 2, 1};
    const unsigned strides[] = {1, 8, 64};
    for (unsigned q = 0; q < 3; ++q)
        for (unsigned i = 0; i < 4; ++i)
            if (measure(order[i], strides[q])) {
                bp_print_string("STREAM_DIGEST_OR_CONTEXT_FAILED\n");
                bp_finish(1);
                return 1;
            }
    bp_print_string("RESIDENCY_DONE\n");
    bp_finish(0);
    return 0;
}
