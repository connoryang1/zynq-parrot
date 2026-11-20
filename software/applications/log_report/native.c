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
    assert(argc==3);
    void *object=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL);assert(object);
    const prpc_plugin *plugin=dlsym(object,"prpc_plugin_v1");assert(plugin);
    const char *names[]={"function-narrow","process-narrow","process-wide"};
    for(size_t i=0;i<log_fixture_count;i++)for(unsigned mode=0;mode<3;mode++){
        char report[512];prpc_client client;prpc_process *process=NULL;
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
        assert(!log_report_run(&client,&log_fixtures[i],mode==2?8192:1024,
            mode==2?32768:2048,&workspace,report,sizeof(report)));
        uint64_t processed=now();
        if(process)assert(!prpc_process_close(process));
        else{prpc_packet close={.abi=PRPC_WIRE_ABI,.kind=PRPC_CLOSE};prpc_dispatch(&server,&close);}
        uint64_t finished=now();
        assert(!strcmp(report,log_fixtures[i].expected));
        printf("PRPC_APP_NATIVE case=%s path=%s raw=%zu compressed=%zu calls=%" PRIu64
            " startup_ns=%" PRIu64 " run_ns=%" PRIu64 " cleanup_ns=%" PRIu64 " total_ns=%" PRIu64 "\n",
            log_fixtures[i].name,names[mode],log_fixtures[i].original_size,log_fixtures[i].compressed_size,
            workspace.calls,initialized-begin,processed-initialized,finished-processed,finished-begin);
        printf("PRPC_APP_REPORT %s\n",report);
    }
    dlclose(object);puts("PASS complete access-log reports: direct, process narrow and process wide");
}
