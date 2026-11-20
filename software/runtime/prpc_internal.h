#ifndef PRPC_INTERNAL_H
#define PRPC_INTERNAL_H
#include "prpc.h"
/* Local descriptors are validated before any destination is written. */
int prpc_header_valid(const prpc_header *);
int prpc_call_validate(const prpc_call *, size_t *);
int prpc_call_validate_layout(const prpc_call *, size_t *, unsigned);
int prpc_result_disjoint(const prpc_call *, const prpc_result *);
void prpc_pack_validated(const prpc_call *, prpc_packet *);
void prpc_pack_validated_layout(const prpc_call *, prpc_packet *, unsigned);
static inline size_t prpc_span_start(size_t next, unsigned layout, size_t size)
{ return !size || (layout & PRPC_LAYOUT_PACKED) ? next :
    (next + PRPC_BUFFER_ALIGNMENT - 1u) & ~(size_t)(PRPC_BUFFER_ALIGNMENT - 1u); }
/* Header must be a private snapshot. Payload may reside in an inactive peer's
 * mailbox. The caller guarantees that no peer can change it until completion. */
int prpc_decode(const prpc_call *, const prpc_header *, const void *, prpc_result *);
#endif
