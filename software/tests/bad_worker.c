/* Deliberately malformed peer for client containment tests. */
#include "prpc.h"
#include <string.h>
#include "../runtime/prpc_io.h"
#include <unistd.h>
int main(void)
{
    prpc_packet p;
    if (!prpc_receive(3, &p)) return 1;
    p.status = PRPC_OK;
    if (!prpc_send(3, &p) || !prpc_receive(3, &p)) return 2;
    switch (p.method) {
    case 20: p.sequence++; break;
    case 21: p.kind = PRPC_INIT; break;
    case 22: p.status = PRPC_NOT_STARTED; break;
    case 23:
        p.data[0] = 0x17;
        p.spans[0].flags = PRPC_IN;
        break;
    case 24:
        (void)send(3, &p, offsetof(prpc_packet, data) - 1, MSG_NOSIGNAL);
        return 0;
    default: return 3;
    }
    if (!prpc_send(3, &p)) return 4;
    /* Keep channel alive to test that quarantine, rather than EOF, prevents reuse. */
    for (;;) pause();
}
