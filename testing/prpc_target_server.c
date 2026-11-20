#include "prpc_blackparrot.h"
#include "prpc_layout.h"
#include <stdalign.h>
extern const prpc_plugin prpc_plugin_v1;
#ifdef PRPC_LARGE_IMAGES
static alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
#else
static alignas(max_align_t) unsigned char persistent[4096], scratch[8192];
#endif
static prpc_packet private_packet;
static prpc_server server = {.plugin = &prpc_plugin_v1, .context = {
    .persistent = {persistent, sizeof(persistent), 0},
    .scratch = {scratch, sizeof(scratch), 0}}};
prpc_blackparrot_server prpc_target_server_binding = {&server, (void *)PRPC_SERVER_SHARED, PRPC_SHARED_SIZE, &private_packet};
prpc_blackparrot_server *prpc_blackparrot_current = &prpc_target_server_binding;
/* Image entry does not consume TP; the monitor can install ordinary library TLS. */
void __attribute__((section(".text.prpc_image_entry"), naked)) prpc_image_entry(void)
{
    __asm__ volatile("j prpc_blackparrot_entry");
}
