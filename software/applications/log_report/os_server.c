#include "prpc_blackparrot.h"
#include "protected_rpc.h"
#include "protected_rpc_runtime.h"
#include <sel4/config.h>
#include <sel4/sel4.h>
#include <stdalign.h>
#include <stdlib.h>
#ifdef CONFIG_PLAT_BLACKPARROT
#include "protected_rpc_blackparrot.h"
#ifdef PRPC_JSON_R3
#include "controls.h"
#endif
#endif
extern const prpc_plugin prpc_plugin_v1;
static alignas(max_align_t) unsigned char persistent[65536],scratch[4096];
static prpc_packet snapshot;
static prpc_server service;
static protected_rpc_region_binding_t region;
static protected_rpc_server_config_t config;
static protected_rpc_status_t bridge(const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,protected_rpc_message_t *reply,void *cookie)
{
    (void)cookie;
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(PRPC_JSON_R3)
    if (request->length == 4 && request->words[0] == QUOTE_CONTROL_COOKIE) {
        if (request->words[3] == QUOTE_SYNC_CONTROL) {
            __asm__ volatile ("unimp" ::: "memory");
        } else if (request->words[3] == QUOTE_BUDGET_CONTROL) {
            /* Finite work exceeds the 65,280-cycle budget. If the budget is
             * disabled the normal return makes the qualification fail. */
            for (uint32_t i = 0; i < 131072; ++i) __asm__ volatile ("nop");
        }
        reply->length = 1;
        reply->words[0] = 0;
        return PROTECTED_RPC_OK;
    }
#endif
    protected_rpc_buffer_ref_t ref;protected_rpc_buffer_view_t view;
    if(request->length!=4||request->words[3]!=PRPC_WIRE_ABI||
       !protected_rpc_decode_buffer(request,0,&ref))return PROTECTED_RPC_INVALID_ARGUMENT;
    protected_rpc_status_t status=protected_rpc_resolve_buffer(context,ref,
        PROTECTED_RPC_ACCESS_READ|PROTECTED_RPC_ACCESS_WRITE,&view);
    if(status!=PROTECTED_RPC_OK)return status;
    if(prpc_blackparrot_serve(&service,view.data,view.length,0,view.length,&snapshot))
        return PROTECTED_RPC_BACKEND_ERROR;
    reply->length=1;reply->words[0]=prpc_packet_size(&snapshot);return PROTECTED_RPC_OK;
}
int main(int argc,char **argv)
{
    if(argc!=5)return 1;
    seL4_CPtr endpoint=strtoull(argv[0],NULL,0),control=strtoull(argv[1],NULL,0);
    region=(protected_rpc_region_binding_t){.region={strtoull(argv[3],NULL,0)},
        .local_base=(void *)(uintptr_t)strtoull(argv[2],NULL,0),.size=strtoull(argv[4],NULL,0),
        .access=PROTECTED_RPC_ACCESS_READ|PROTECTED_RPC_ACCESS_WRITE};
    service=(prpc_server){.plugin=&prpc_plugin_v1,.context={
        .persistent={persistent,sizeof(persistent),0},.scratch={scratch,sizeof(scratch),0}}};
    config=(protected_rpc_server_config_t){.handler=bridge,.regions=&region,.region_count=1};
#ifdef CONFIG_PLAT_BLACKPARROT
    protected_rpc_blackparrot_server_runtime_t runtime;
    if(protected_rpc_blackparrot_server_prepare(&config,&runtime))return 1;
    seL4_SetMR(0,runtime.server_entry);seL4_SetMR(1,runtime.server_gp);seL4_SetMR(2,runtime.server_tp);
#else
    seL4_SetMR(0,0);seL4_SetMR(1,0);seL4_SetMR(2,0);
#endif
    seL4_Send(control,seL4_MessageInfo_new(0,0,0,3));
    return protected_rpc_serve((protected_rpc_endpoint_t){endpoint},&config);
}
