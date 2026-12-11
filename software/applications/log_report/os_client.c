#ifdef PRPC_JSON_QUOTE
#include "quote.h"
#include <inttypes.h>
#include <stdio.h>
#else
#include "log_report.h"
#include "os_result.h"
#endif
#include "prpc_blackparrot.h"
#include "protected_rpc.h"
#include <sel4/config.h>
#include <sel4/sel4.h>
#include <sel4utils/process.h>
#include <vka/capops.h>
#include <vka/object.h>
#include <vspace/vspace.h>
#include <stdalign.h>
#include <string.h>
#ifdef CONFIG_PLAT_BLACKPARROT
#include "protected_rpc_blackparrot.h"
#ifdef PRPC_JSON_R3
#include "controls.h"
#endif
#endif
#include "../helpers.h"
#include "test_init_data.h"
#define APP_REGION UINT64_C(0x61707001)
#define APP_BADGE UINT64_C(0x61707002)
#define SHADOW_PAGES 4
extern const prpc_plugin prpc_plugin_v1;
#ifdef PRPC_JSON_QUOTE
static quote_stats quotes;
#else
static log_workspace workspace;
#endif
static prpc_packet lifecycle;
static alignas(max_align_t) unsigned char persistent[65536],scratch[4096];
static protected_rpc_route_t route;
static uint64_t software_calls,hardware_calls;
static uint64_t cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    __asm__ volatile("csrr %0,0xcc0":"=r"(value)::"memory");
#else
    __asm__ volatile("rdcycle %0":"=r"(value)::"memory");
#endif
    return value;
}
/* Evaluation transport hook: use the unchanged copied-envelope runtime on
 * BOTH OS routes. Real hardware entry remains inside the accepted OS backend. */
uint64_t prpc_test_gate(uint64_t endpoint,uint64_t offset,uint64_t capacity,
                        uint64_t *reply,uint64_t *meta)
{
    protected_rpc_message_t request={0};
    protected_rpc_buffer_ref_t ref={.region={APP_REGION},.offset=offset,.length=capacity};
    if(!protected_rpc_encode_buffer(&request,0,ref))return 3;
    request.length=4;request.words[3]=PRPC_WIRE_ABI;
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(PRPC_CHECKED_WORDS)
    if (route == PROTECTED_RPC_ROUTE_HARDWARE) {
        protected_rpc_word_result_t result = protected_rpc_call_words(
            (protected_rpc_endpoint_t){endpoint}, &request);
        if (result.disposition != PROTECTED_RPC_ATTEMPT_COMPLETED ||
            result.status != PROTECTED_RPC_OK || request.length != 1) {
#ifdef PRPC_JSON_QUOTE
            printf("JSON_QUOTE_CHECKED_FAILURE disposition=%u status=%u words=%u capacity=%" PRIu64 "\n",
                   (unsigned)result.disposition, (unsigned)result.status,
                   (unsigned)request.length, capacity);
#endif
            /* Only the trusted transport disposition can authorize a retry.
             * An application reply with the same status cannot do so. */
            if (result.disposition == PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE) {
                if (result.status == PROTECTED_RPC_UNSUPPORTED) return 1;
                if (result.status == PROTECTED_RPC_REVOKED) return 2;
            }
            return 3;
        }
        hardware_calls++;
        *reply = request.words[0];
        *meta = 1;
        return 0;
    }
#endif
    protected_rpc_call_result_t result;
    const protected_rpc_call_options_t options={.route=route};
    if(protected_rpc_call((protected_rpc_endpoint_t){endpoint},&request,&options,&result)!=PROTECTED_RPC_OK||
       result.reply.length!=1)return 3;
    if(route==PROTECTED_RPC_ROUTE_HARDWARE){
        if(result.path!=PROTECTED_RPC_PATH_HARDWARE)return 3;
        hardware_calls++;
    }else{
        if(result.path!=PROTECTED_RPC_PATH_SOFTWARE)return 3;
        software_calls++;
    }
    *reply=result.reply.words[0];*meta=1;return 0;
}
static int direct(void *cookie,const prpc_call *request,prpc_result *result)
{
    prpc_server *server=cookie;prpc_buffer views[PRPC_MAX_BUFFERS];
    memset(result,0,sizeof(*result));memcpy(views,request->buffers,request->count*sizeof(*views));
    result->service_status=server->plugin->invoke(&server->context,request->method,
        request->words,views,request->count,result->words);
    if(!result->service_status)for(size_t i=0;i<request->count;i++)
        if(views[i].flags&PRPC_OUT)result->sizes[i]=views[i].size;
    memset(server->context.scratch.base,0,server->context.scratch.used);
    server->context.scratch.used=0;return 0;
}
static int application(env_t env,unsigned fixture,unsigned mode,unsigned requests)
{
#ifndef PRPC_JSON_QUOTE
    test_init_data_t *input=env->simple.data;
    const log_fixture selected={.compressed=(const void *)input->app_input,
        .compressed_size=input->app_compressed_size,.original_size=input->app_original_size,
        .expected=input->app_expected};
    prpc_app_os_result *stats=&input->app_result;
    memset(stats,0,sizeof(*stats));stats->fixture=fixture;stats->mode=mode;
    test_assert(requests==1||requests==LOG_REPORT_REPEATS);stats->requests=requests;
#endif
    software_calls=hardware_calls=0;
    const uint64_t begin=cycles();
    sel4utils_process_t worker={0};vka_object_t control={0},endpoint={0};
    cspacepath_t caller_endpoint={0};
    void *shared=NULL,*remote_shared=NULL,*shadow=NULL;
    unsigned pages=mode==3?17:1;
    prpc_blackparrot binding={0};prpc_client client;
    prpc_server local={.plugin=&prpc_plugin_v1,.context={
        .persistent={persistent,sizeof(persistent),0},.scratch={scratch,sizeof(scratch),0}}};
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(PRPC_JSON_R3)
    protected_rpc_blackparrot_binding_t control_binding = {0};
    const bool control_test = fixture >= 6;
#endif
    if(mode){
        test_eq(vka_alloc_endpoint(&env->vka,&endpoint),0);
        test_eq(vka_alloc_endpoint(&env->vka,&control),0);
        sel4utils_process_config_t config=process_config_default_simple(&env->simple,"sel4-rpc-server",OUR_PRIO);
        config=process_config_asid_pool(config,env->asid_pool);
        config=process_config_create_cnode(config,10);
#ifdef PRPC_CHECKED_WORDS
        /* Route ordinary process faults to a private endpoint owned by this
         * caller. The child never receives an endpoint to the test driver. */
        config=process_config_fault_endpoint(config,control);
#else
        config=process_config_fault_endpoint(config,(vka_object_t){.cptr=env->endpoint});
#endif
        test_eq(sel4utils_configure_process_custom(&worker,&env->vka,&env->vspace,config),0);
        shared=vspace_new_pages(&env->vspace,seL4_AllRights,pages,seL4_PageBits);test_assert(shared);
        remote_shared=vspace_share_mem(&env->vspace,&worker.vspace,shared,pages,seL4_PageBits,seL4_AllRights,true);
        test_assert(remote_shared);
        cspacepath_t path;vka_cspace_make_path(&env->vka,endpoint.cptr,&path);
#ifdef PRPC_CHECKED_WORDS
        seL4_CPtr remote_endpoint = sel4utils_mint_cap_to_process(
            &worker, path, seL4_CapRights_new(false, false, true, false), 0);
#else
        seL4_CPtr remote_endpoint=sel4utils_copy_path_to_process(&worker,path);
#endif
        test_eq(vka_cspace_alloc_path(&env->vka,&caller_endpoint),0);
        test_eq(vka_cnode_mint(&caller_endpoint,&path,seL4_AllRights,APP_BADGE),0);
        vka_cspace_make_path(&env->vka,control.cptr,&path);
#ifdef PRPC_CHECKED_WORDS
        /* sel4utils supplies the private fault endpoint in this slot. The
         * server can use it for its one startup message. Remove unrelated
         * capabilities from the child before allowing plugin code to run. */
        seL4_CPtr remote_control = SEL4UTILS_ENDPOINT_SLOT;
        const seL4_CPtr unused[] = {SEL4UTILS_TCB_SLOT, SEL4UTILS_PD_SLOT,
            SEL4UTILS_ASID_POOL_SLOT, SEL4UTILS_CNODE_SLOT};
        for (size_t i = 0; i < sizeof(unused) / sizeof(unused[0]); ++i) {
            cspacepath_t child = {.root = worker.cspace.cptr, .capPtr = unused[i],
                .capDepth = worker.cspace_size};
            test_eq(vka_cnode_delete(&child), seL4_NoError);
        }
        worker.dest_tcb_cptr = 0;
#else
        seL4_CPtr remote_control=sel4utils_copy_path_to_process(&worker,path);
#endif
        test_assert(remote_endpoint!=(seL4_CPtr)-1&&remote_control!=(seL4_CPtr)-1);
        char strings[5][WORD_STRING_SIZE];char *args[5];
        sel4utils_create_word_args(strings,args,5,remote_endpoint,remote_control,
            (seL4_Word)remote_shared,(seL4_Word)APP_REGION,(seL4_Word)pages*BIT(seL4_PageBits));
        test_eq(sel4utils_spawn_process_v(&worker,&env->vka,&env->vspace,5,args,1),0);
        seL4_Word badge=0;seL4_MessageInfo_t ready=seL4_Recv(control.cptr,&badge);
        test_eq(seL4_MessageInfo_get_length(ready),3);
        uint64_t entry=seL4_GetMR(0),gp=seL4_GetMR(1),tp=seL4_GetMR(2);
        seL4_Yield(); /* let ready sender become the endpoint's blocked receiver */
#ifdef CONFIG_PLAT_BLACKPARROT
        if(mode==2){
            shadow=vspace_new_pages(&worker.vspace,seL4_AllRights,SHADOW_PAGES,seL4_PageBits);test_assert(shadow);
            const protected_rpc_blackparrot_binding_t install={.server_tcb=worker.thread.tcb.cptr,
                .server_entry=entry,.server_sp=(uintptr_t)shadow+SHADOW_PAGES*BIT(seL4_PageBits),
                .server_gp=gp,.server_tp=tp,.request_words=4,.reply_words=1,
                .region={.region={APP_REGION},.caller_base=(uintptr_t)shared,.server_base=(uintptr_t)remote_shared,
                    .size=BIT(seL4_PageBits),.access=PROTECTED_RPC_ACCESS_READ|PROTECTED_RPC_ACCESS_WRITE}};
#ifdef PRPC_JSON_R3
            if (control_test) {
                protected_rpc_blackparrot_binding_t mismatch = install;
                mismatch.region.server_base = (uintptr_t)shadow;
                test_eq(protected_rpc_blackparrot_bind((protected_rpc_endpoint_t){caller_endpoint.capPtr},
                        &mismatch), PROTECTED_RPC_DENIED);
                control_binding = install;
            }
#endif
            test_eq(protected_rpc_blackparrot_bind((protected_rpc_endpoint_t){caller_endpoint.capPtr},&install),PROTECTED_RPC_OK);
        }
#else
        (void)entry;(void)gp;(void)tp;
#endif
        route=mode==2?PROTECTED_RPC_ROUTE_HARDWARE:PROTECTED_RPC_ROUTE_SOFTWARE;
        binding=(prpc_blackparrot){.capability=caller_endpoint.capPtr,.shared=shared,
            .shared_size=pages*BIT(seL4_PageBits)};
        client=prpc_blackparrot_client(&binding);
    }else client=(prpc_client){&local,direct};
    uint64_t prepared=cycles();
    memset(&lifecycle,0,sizeof(prpc_header));lifecycle.abi=PRPC_WIRE_ABI;lifecycle.kind=PRPC_INIT;
    if(mode)test_eq(prpc_blackparrot_exchange(&binding,&lifecycle),0);
    else prpc_dispatch(&local,&lifecycle);
    test_eq(lifecycle.status,0);test_eq(lifecycle.service_status,0);
    uint64_t initialized=cycles();
    uint64_t call_count=2; /* INIT and CLOSE surround the entire sequence. */
#ifdef PRPC_JSON_QUOTE
    unsigned batch = requests;
    const unsigned streams = fixture < 6 ? QUOTE_STREAMS : 1;
    test_eq(quote_run_streams(&client, batch, streams, cycles, &quotes), PRPC_OK);
    test_eq(quotes.requests, streams * QUOTE_RECORDS);
    test_eq(quotes.calls, streams * QUOTE_RECORDS / batch);
    test_eq(quotes.digest, UINT64_C(14352273844991147341));
    test_eq(quotes.input_bytes, streams * UINT64_C(384));
    test_eq(quotes.output_bytes, streams * UINT64_C(512));
    call_count += quotes.calls;
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(PRPC_JSON_R3)
    if (control_test) {
        const protected_rpc_endpoint_t endpoint_handle = {caller_endpoint.capPtr};
        const protected_rpc_call_options_t opts = {.route = PROTECTED_RPC_ROUTE_HARDWARE};
        protected_rpc_message_t diagnostic = {.length = 4,
            .words = {QUOTE_CONTROL_COOKIE, 0, 0, fixture == 6 ? QUOTE_SYNC_CONTROL : QUOTE_BUDGET_CONTROL}};
        protected_rpc_call_result_t reply;
        test_eq(protected_rpc_call(endpoint_handle, &diagnostic, &opts, &reply),
                PROTECTED_RPC_SERVER_FAULT);
        test_eq(reply.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(reply.reply.length, 0);
        test_eq(protected_rpc_call(endpoint_handle, &diagnostic, &opts, &reply),
                PROTECTED_RPC_REVOKED);
        test_eq(reply.reply.length, 0);
        protected_rpc_status_t status = protected_rpc_blackparrot_unbind(endpoint_handle);
        test_assert(status == PROTECTED_RPC_OK || status == PROTECTED_RPC_DENIED);
        test_eq(protected_rpc_blackparrot_bind(endpoint_handle, &control_binding), PROTECTED_RPC_OK);
        test_eq(quote_run(&client, batch, cycles, &quotes), PRPC_OK);
        test_eq(quotes.digest, UINT64_C(14352273844991147341));
        call_count += quotes.calls;
    }
#endif
#else
    for(unsigned request=0;request<requests;request++){
        uint64_t request_started=cycles();
        test_eq(log_report_run(&client,&selected,mode==3?8192:1024,
            mode==3?32768:2048,&workspace,stats->reports[request],sizeof(stats->reports[request])),0);
        test_assert(!strcmp(stats->reports[request],selected.expected));
        stats->request_calls[request]=workspace.calls;
        stats->arena_used[request]=workspace.persistent_used;
        test_assert(stats->arena_used[request]>0);
        test_eq(stats->arena_used[request],stats->arena_used[0]);
        stats->verified++;
        stats->request_cycles[request]=cycles()-request_started;
        call_count+=workspace.calls;
    }
#endif
    uint64_t processed=cycles();
    memset(&lifecycle,0,sizeof(prpc_header));lifecycle.abi=PRPC_WIRE_ABI;lifecycle.kind=PRPC_CLOSE;
    if(mode)test_eq(prpc_blackparrot_exchange(&binding,&lifecycle),0);
    else prpc_dispatch(&local,&lifecycle);
    test_eq(lifecycle.status,0);test_eq(lifecycle.service_status,0);
    uint64_t finalized=cycles();
    if(mode){
#ifdef CONFIG_PLAT_BLACKPARROT
        if(mode==2)test_eq(protected_rpc_blackparrot_unbind((protected_rpc_endpoint_t){caller_endpoint.capPtr}),PROTECTED_RPC_OK);
#endif
        test_eq(seL4_TCB_Suspend(worker.thread.tcb.cptr),0);
        /* This carrier's vspace teardown skips cookie-zero shared mappings.
         * Delete their duplicate caps before releasing the owning frames. */
        vspace_unmap_pages(&worker.vspace,remote_shared,pages,seL4_PageBits,VSPACE_FREE);
        if(shadow)for(unsigned n=0;n<SHADOW_PAGES;n++)
            vspace_unmap_pages(&worker.vspace,(char *)shadow+n*4096,1,seL4_PageBits,VSPACE_FREE);
        worker.fault_endpoint.cptr=0;sel4utils_destroy_process(&worker,&env->vka);
        /* Free individually: the pinned bulk-unmap implementation consults
         * the first page's allocation cookie on every iteration. */
        for(unsigned n=0;n<pages;n++)
            vspace_unmap_pages(&env->vspace,(char *)shared+n*4096,1,seL4_PageBits,VSPACE_FREE);
        test_eq(vka_cnode_delete(&caller_endpoint),0);vka_cspace_free(&env->vka,caller_endpoint.capPtr);
        vka_free_object(&env->vka,&control);vka_free_object(&env->vka,&endpoint);
    }
    uint64_t finished=cycles();
#ifdef PRPC_JSON_QUOTE
    test_eq(software_calls, mode == 1 ? call_count : 0);
    test_eq(hardware_calls, mode == 2 ? call_count : 0);
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(PRPC_JSON_R3)
    if (control_test) {
        printf("JSON_QUOTE_CONTROL kind=%s bad_binding=denied completion=server_fault "
               "retry=revoked recovered=%" PRIu64 " quotes=%" PRIu64 " software=%" PRIu64
               " hardware=%" PRIu64 "\n", fixture == 6 ? "sync" : "budget",
               quotes.digest, quotes.requests, software_calls, hardware_calls);
        return sel4test_get_result();
    }
#endif
    printf("JSON_QUOTE pos=%u mode=%u batch=%u requests=%" PRIu64
           " calls=%" PRIu64 " software=%" PRIu64 " hardware=%" PRIu64
           " in=%" PRIu64 " out=%" PRIu64 " digest=%" PRIu64 " setup=%" PRIu64
           " init=%" PRIu64 " run=%" PRIu64 " fini=%" PRIu64 " cleanup=%" PRIu64
           " body=%" PRIu64 "\n", fixture, mode, batch, quotes.requests, quotes.calls,
           software_calls, hardware_calls, quotes.input_bytes, quotes.output_bytes,
           quotes.digest, prepared-begin, initialized-prepared, quotes.elapsed,
           finalized-processed, finished-finalized, finished-begin);
    for (unsigned i = 0; i < quotes.calls; ++i)
        printf("JSON_QUOTE_INTERVAL pos=%u call=%u cycles=%" PRIu64 "\n",
               fixture, i, quotes.call_intervals[i]);
    return sel4test_get_result();
#else
    stats->setup=prepared-begin;stats->init=initialized-prepared;stats->run=processed-initialized;
    stats->fini=finalized-processed;stats->cleanup=finished-finalized;stats->body=finished-begin;
    stats->calls=call_count;stats->software_calls=software_calls;stats->hardware_calls=hardware_calls;
    if(mode)test_eq(stats->calls,software_calls+hardware_calls);
    stats->magic=PRPC_APP_RESULT_MAGIC;return sel4test_get_result();
#endif
}
#ifdef PRPC_JSON_QUOTE
/* Initialized data word supports rotations without changing executable code. */
volatile uint64_t quote_order __attribute__((section(".data"))) = UINT64_C(0x51554f5400000000);
static int run_quote_position(env_t env, unsigned pos)
{
#ifdef CONFIG_PLAT_BLACKPARROT
    const unsigned offsets[] = {0, 1, 5, 2, 4, 3};
#else
    const unsigned offsets[] = {0, 1, 3, 2};
#endif
    unsigned n = sizeof(offsets) / sizeof(offsets[0]);
    unsigned condition = (offsets[pos] + (uint32_t)quote_order) % n;
#ifdef PRPC_JSON_OFFLINE_BATCHES
    return application(env, pos, condition / 2, condition % 2 ? 64 : 16);
#else
    return application(env, pos, condition / 2, condition % 2 ? QUOTE_BATCH : 1);
#endif
}
#define QUOTE_TEST(name, pos) static int name(env_t env){return run_quote_position(env, pos);} \
    DEFINE_TEST(name, "Verified JSON quote request and batch control", name, true)
QUOTE_TEST(JSONQUOTE0, 0); QUOTE_TEST(JSONQUOTE1, 1);
QUOTE_TEST(JSONQUOTE2, 2); QUOTE_TEST(JSONQUOTE3, 3);
#ifdef CONFIG_PLAT_BLACKPARROT
QUOTE_TEST(JSONQUOTE4, 4); QUOTE_TEST(JSONQUOTE5, 5);
#ifdef PRPC_JSON_R3
static int quote_sync(env_t env) { return application(env, 6, 2, 1); }
static int quote_budget(env_t env) { return application(env, 7, 2, 1); }
DEFINE_TEST(JSONQUOTEA, "Synchronous quote service recovery", quote_sync, true);
DEFINE_TEST(JSONQUOTEB, "Bounded quote service recovery", quote_budget, true);
#endif
#endif
#else
#define APP_TEST(name,index,mode,count) static int name(env_t env){return application(env,index,mode,count);} \
    DEFINE_TEST(name,"Complete isolated-library access-log report",name,true)
APP_TEST(PRPCLOG00A,0,0,1); APP_TEST(PRPCLOG00B,1,0,1); APP_TEST(PRPCLOG00C,2,0,1);
APP_TEST(PRPCLOG01A,0,1,1); APP_TEST(PRPCLOG01B,1,1,1); APP_TEST(PRPCLOG01C,2,1,1);
#ifdef CONFIG_PLAT_BLACKPARROT
APP_TEST(PRPCLOG02A,0,2,1); APP_TEST(PRPCLOG02B,1,2,1); APP_TEST(PRPCLOG02C,2,2,1);
#endif
APP_TEST(PRPCLOG03A,0,3,1); APP_TEST(PRPCLOG03B,1,3,1); APP_TEST(PRPCLOG03C,2,3,1);
APP_TEST(PRPCLOG10A,0,0,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG10B,1,0,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG10C,2,0,LOG_REPORT_REPEATS);
APP_TEST(PRPCLOG11A,0,1,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG11B,1,1,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG11C,2,1,LOG_REPORT_REPEATS);
#ifdef CONFIG_PLAT_BLACKPARROT
APP_TEST(PRPCLOG12A,0,2,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG12B,1,2,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG12C,2,2,LOG_REPORT_REPEATS);
#endif
APP_TEST(PRPCLOG13A,0,3,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG13B,1,3,LOG_REPORT_REPEATS); APP_TEST(PRPCLOG13C,2,3,LOG_REPORT_REPEATS);
#endif
