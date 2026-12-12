#ifndef PRPC_H
#define PRPC_H
#include <stddef.h>
#include <stdint.h>

#define PRPC_ABI 1u /* plugin registration ABI */
#define PRPC_WIRE_ABI 3u /* aligned views; independent of plugin/hardware ABI */
#define PRPC_LAYOUT_PACKED 1u /* reserved-field bit: matched byte-packed control */
#define PRPC_BUFFER_ALIGNMENT 8u
#define PRPC_MAX_BUFFERS 4u
#ifndef PRPC_DATA_SIZE
#define PRPC_DATA_SIZE 8192u
#endif
#ifndef PRPC_CALLBACK_LIMIT
#define PRPC_CALLBACK_LIMIT 8u
#endif
#define PRPC_IN 1u
#define PRPC_OUT 2u

typedef enum {
    PRPC_OK = 0, PRPC_INVALID = 1, PRPC_NOMEM = 2, PRPC_UNSUPPORTED = 3,
    PRPC_BUSY = 4, PRPC_REVOKED = 5, PRPC_NOT_STARTED = 6,
    PRPC_COMMITTED_FAILED = 7, PRPC_TIMEOUT = 8, PRPC_PROTOCOL = 9
} prpc_status;

typedef struct { void *data; size_t size; unsigned flags; } prpc_buffer;
typedef struct {
    uint32_t method;
    uint64_t words[4];
    size_t count;
    prpc_buffer buffers[PRPC_MAX_BUFFERS];
} prpc_call;
typedef struct {
    uint64_t words[4];
    int32_t service_status;
    size_t sizes[PRPC_MAX_BUFFERS]; /* published OUT prefixes; IN and errors = 0 */
} prpc_result;
/* Application wrappers use the same handle with process, hardware, and direct
 * controls. Backend construction/lifecycle stays with the embedding runtime. */
typedef struct {
    void *cookie;
    int (*call)(void *, const prpc_call *, prpc_result *);
} prpc_client;
static inline prpc_buffer prpc_input(const void *data, size_t size)
{ return (prpc_buffer){(void *)data, size, PRPC_IN}; }
static inline prpc_buffer prpc_output(void *data, size_t size)
{ return (prpc_buffer){data, size, PRPC_OUT}; }
static inline prpc_buffer prpc_inout(void *data, size_t size)
{ return (prpc_buffer){data, size, PRPC_IN | PRPC_OUT}; }
int prpc_invoke(const prpc_client *, uint32_t method, const uint64_t words[4],
                const prpc_buffer *, size_t count, prpc_result *);
typedef struct { unsigned char *base; size_t size, used; } prpc_arena;
/* Arenas must begin at max_align_t alignment. Allocation is zero-filled;
 * persistent storage lives until close, scratch storage until dispatch ends. */
void *prpc_alloc(prpc_arena *, size_t);

typedef int (*prpc_callback_fn)(void *, uint32_t, const uint64_t[4], uint64_t[4]);
typedef struct prpc_context {
    void *state;
    prpc_arena persistent, scratch;
    prpc_callback_fn callback;
    void *callback_cookie;
    unsigned callbacks;
} prpc_context;
int prpc_callback(prpc_context *, uint32_t, const uint64_t[4], uint64_t[4]);

/* Wrap existing library entry points in these three functions. Pointers stay
 * local to the service; buffers are valid only for the duration of invoke. */
typedef struct {
    uint32_t abi;
    int (*init)(prpc_context *, const void *, size_t);
    int (*invoke)(prpc_context *, uint32_t, const uint64_t[4],
                  prpc_buffer *, size_t, uint64_t[4]);
    void (*fini)(prpc_context *);
} prpc_plugin;

/* Private transport envelope shared by adapters, never raw caller pointers.
 * This is a software protocol; it does not change the hardware descriptor. */
enum { PRPC_INIT = 1, PRPC_INVOKE, PRPC_CLOSE, PRPC_CALLBACK, PRPC_CALLBACK_REPLY };
typedef struct { uint32_t offset, size, flags; } prpc_span;
#define PRPC_HEADER_FIELDS \
    uint32_t abi, kind, method, count; \
    uint64_t sequence, words[4]; \
    int32_t status, service_status; \
    uint32_t used, reserved; \
    prpc_span spans[PRPC_MAX_BUFFERS];
typedef struct { PRPC_HEADER_FIELDS } prpc_header;
/* The union's common initial sequence permits header-only operations without
 * allocating payload capacity on a fast caller's private stack. Wire layout
 * and existing packet field access remain unchanged. */
typedef union {
    _Alignas(PRPC_BUFFER_ALIGNMENT) prpc_header header;
    struct { PRPC_HEADER_FIELDS unsigned char data[PRPC_DATA_SIZE]; };
} prpc_packet;
#undef PRPC_HEADER_FIELDS

typedef struct {
    const prpc_plugin *plugin;
    prpc_context context;
    unsigned state; /* 0=new, 1=ready, 2=closed or failed initialization */
} prpc_server;
int prpc_pack(const prpc_call *, prpc_packet *);
int prpc_unpack(const prpc_call *, const prpc_packet *, prpc_result *);
size_t prpc_packet_size(const prpc_packet *);
int prpc_packet_valid(const prpc_packet *);
void prpc_dispatch(prpc_server *, prpc_packet *);
#endif
