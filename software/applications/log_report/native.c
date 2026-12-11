#define _GNU_SOURCE
#include "log_report.h"
#include "prpc_process.h"
#include <assert.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdalign.h>
#include <string.h>
#include <time.h>
static alignas(max_align_t) unsigned char persistent[65536],scratch[4096];
static log_workspace workspace;
static uint64_t now(void)
{
    struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC_RAW,&t));
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static int direct(void *cookie,const prpc_call *request,prpc_result *result)
{
    prpc_server *server=cookie;prpc_buffer views[PRPC_MAX_BUFFERS];
    memset(result,0,sizeof(*result));
    memcpy(views,request->buffers,request->count*sizeof(*views));
    result->service_status=server->plugin->invoke(&server->context,request->method,
        request->words,views,request->count,result->words);
    if(!result->service_status)for(size_t i=0;i<request->count;i++)
        if(views[i].flags&PRPC_OUT)result->sizes[i]=views[i].size;
    memset(server->context.scratch.base,0,server->context.scratch.used);
    server->context.scratch.used=0;return 0;
}
int main(int argc,char **argv)
{
    assert(argc==3||argc==4||argc==6);
    unsigned requests=argc>=4&&!strcmp(argv[3],"8")?LOG_REPORT_REPEATS:1;
    assert(argc==3||!strcmp(argv[3],"1")||!strcmp(argv[3],"8"));
    /* A matched profile selects one path per invocation for counterbalanced trials. */
    size_t input_chunk = 0, output_chunk = 0;
    unsigned selected_mode = 0;
    if (argc == 6) {
        assert(!strcmp(argv[4], "direct") || !strcmp(argv[4], "process"));
        selected_mode = !strcmp(argv[4], "process");
        if (!strcmp(argv[5], "fine")) {
            input_chunk = 256;
            output_chunk = 512;
        } else if (!strcmp(argv[5], "narrow")) {
            input_chunk = 1024;
            output_chunk = 2048;
        } else {
            assert(!strcmp(argv[5], "wide"));
            input_chunk = 8192;
            output_chunk = 32768;
        }
    }
    void *object = NULL;
    const prpc_plugin *plugin = NULL;
    if (argc != 6 || selected_mode == 0) {
        object = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
        assert(object);
        plugin = dlsym(object, "prpc_plugin_v1");
        assert(plugin);
    }
    const char *names[]={"function-narrow","process-narrow","process-wide"};
    for(size_t i=0;i<log_fixture_count;i++)for(unsigned mode=0;mode<3;mode++){
        if (argc == 6 && mode != selected_mode) continue;
        char reports[LOG_REPORT_REPEATS][LOG_REPORT_TEXT_MAX];
        uint64_t request_cycles[LOG_REPORT_REPEATS],request_calls[LOG_REPORT_REPEATS];
        uint64_t arena_used[LOG_REPORT_REPEATS],calls=0;
        prpc_client client;prpc_process *process=NULL;
        prpc_server server={.plugin=plugin,.context={.persistent={persistent,sizeof(persistent),0},
            .scratch={scratch,sizeof(scratch),0}}};
        uint64_t begin=now();
        if(!mode){
            prpc_packet init={.abi=PRPC_WIRE_ABI,.kind=PRPC_INIT};prpc_dispatch(&server,&init);
            assert(!init.status&&!init.service_status);client=(prpc_client){&server,direct};
        }else{
            prpc_process_config config={.worker_path=argv[1],.plugin_path=argv[2],.timeout_ms=5000};
            int status;assert(!prpc_process_open(&process,&config,&status)&&!status);
            client=prpc_process_client(process);
        }
        uint64_t initialized=now();
        for(unsigned request=0;request<requests;request++){
            uint64_t request_started=now();
            assert(!log_report_run(&client,&log_fixtures[i],input_chunk ? input_chunk : (mode==2?8192:1024),
                output_chunk ? output_chunk : (mode==2?32768:2048),&workspace,reports[request],sizeof(reports[request])));
            assert(!strcmp(reports[request],log_fixtures[i].expected));
            request_calls[request]=workspace.calls;arena_used[request]=workspace.persistent_used;
            request_cycles[request]=now()-request_started;calls+=workspace.calls;
        }
        uint64_t processed=now();
        if(process)assert(!prpc_process_close(process));
        else{prpc_packet close={.abi=PRPC_WIRE_ABI,.kind=PRPC_CLOSE};prpc_dispatch(&server,&close);}
        uint64_t finished=now();
        printf("PRPC_APP_NATIVE case=%s path=%s raw=%zu compressed=%zu calls=%" PRIu64
            " requests=%u verified=%u"
            " startup_ns=%" PRIu64 " run_ns=%" PRIu64 " cleanup_ns=%" PRIu64 " total_ns=%" PRIu64 "\n",
            log_fixtures[i].name,argc == 6 ? argv[4] : names[mode],log_fixtures[i].original_size,log_fixtures[i].compressed_size,
            calls,requests,requests,initialized-begin,processed-initialized,finished-processed,finished-begin);
        printf("PRPC_APP_REPORT %s\n",reports[requests-1]);
        for(unsigned request=0;request<requests;request++){
            assert(arena_used[request]==arena_used[0]&&arena_used[request]>0);
            printf("PRPC_APP_NATIVE_REQUEST index=%u cycles_ns=%" PRIu64 " calls=%" PRIu64 " arena=%" PRIu64 "\n",
                request,request_cycles[request],request_calls[request],arena_used[request]);
            printf("PRPC_APP_REQUEST_REPORT index=%u %s\n",request,reports[request]);
        }
    }
    if (object) dlclose(object);
    if (argc == 6) puts("PASS matched access-log reports");
    else puts("PASS complete access-log reports: direct, process narrow and process wide");
}
