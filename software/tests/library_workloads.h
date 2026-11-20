#ifndef PRPC_LIBRARY_WORKLOADS_H
#define PRPC_LIBRARY_WORKLOADS_H
#include "prpc.h"
enum { LIB_JSON, LIB_LZ4, LIB_BLAKE2, LIB_ZLIB };
enum { OP_JSON, OP_LZ4, OP_HASH, OP_HASH_STREAM, OP_INFLATE_STREAM };
typedef struct {
    const char *name;
    unsigned library, operation;
    const unsigned char *input, *expected;
    size_t input_size, output_size;
    uint64_t scalar;
} prpc_fixture;
extern const prpc_fixture prpc_library_fixtures[];
extern const size_t prpc_library_fixture_count;
/* Same complete operation and oracle with every backend. Verification is kept
 * outside timing. Streaming rows count the entire multi-call transaction. */
int prpc_library_operation(const prpc_client *, const prpc_fixture *,
                            unsigned char output[4096], prpc_result *);
int prpc_library_verify(const prpc_fixture *, const unsigned char output[4096],
                        const prpc_result *);
unsigned prpc_library_call_count(const prpc_fixture *);
typedef struct { prpc_server server; int raw; } prpc_direct;
prpc_client prpc_direct_client(prpc_direct *);
int prpc_direct_initialize(prpc_direct *, const prpc_plugin *, int raw,
                          void *persistent, size_t persistent_size,
                          void *scratch, size_t scratch_size);
void prpc_direct_close(prpc_direct *);
#endif
