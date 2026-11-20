#!/usr/bin/env python3
"""Overlay application-only sources and lifetime timing onto the isolated carrier."""
import argparse
import os
from pathlib import Path
import subprocess

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--checkout',type=Path,default=Path('/dev/shm/prpc-application-sel4'))
parser.add_argument('--build',type=Path,default=Path('/dev/shm/prpc-application-build'))
parser.add_argument('--carrier',type=Path,default=Path('/dev/shm/prpc-application-carrier'))
parser.add_argument('--platform',choices=('blackparrot','qemu-riscv-virt'),default='blackparrot')
parser.add_argument('--persistent',action='store_true',help='measure one/eight requests per worker in the same image')
parser.add_argument('--qemu-directory',type=Path,default=Path('/home/coyang/zynq-parrot-sel4-integration/artifacts/xpack-qemu-riscv-9.2.4-1/bin'))
args=parser.parse_args();root=Path(__file__).resolve().parents[1]
if args.platform=='qemu-riscv-virt':
    subprocess.run([str(args.carrier/'scripts/sel4/materialize_sel4test_ipc_baseline.sh'),str(args.checkout)],check=True)
app=root/'software/applications/log_report';project=args.checkout/'projects/sel4test'
test=project/'apps/sel4test-tests';driver=project/'apps/sel4test-driver'

def link(source,destination):
    if destination.is_symlink():destination.unlink()
    assert not destination.exists(),destination
    destination.symlink_to(source)
link(app/'os_client.c',test/'src/tests/sel4_rpc_adapter_test.c')
link(app/'os_server.c',test/'src/tests/sel4_rpc_server.c')

cmake=test/'CMakeLists.txt';text=cmake.read_text()
marker='# PRPC application overlay\n'
if marker not in text:
    text=text.replace('        src/tests/sel4_rpc_search_service.c\n','')
    common=[root/'software/runtime/prpc.c',root/'software/runtime/prpc_blackparrot.c',
            root/'software/examples/libraries/zlib_plugin.c']+[root/'software/vendor/zlib'/n for n in
            ('inflate.c','inftrees.c','inffast.c','zutil.c','adler32.c')]
    text+='\n'+marker
    for target in ('sel4test-tests','sel4-rpc-server'):
        files=common+([app/'log_report.c',app/'fixtures.c'] if target=='sel4test-tests' else [])
        text+='target_sources('+target+' PRIVATE\n'+''.join('  "'+str(p)+'"\n' for p in files)+')\n'
        text+='target_include_directories('+target+' PRIVATE "'+str(root/'software/include')+'" "'+str(app)+'")\n'
        text+='target_compile_definitions('+target+' PRIVATE PRPC_BP_TEST=1 PRPC_DATA_SIZE=65536 Z_SOLO NO_GZIP HAVE_MEMCPY)\n'
        text+='target_compile_options('+target+' PRIVATE -include string.h -ffunction-sections -fdata-sections)\n'
        text+='target_link_options('+target+' PRIVATE -Wl,--gc-sections)\n'
    cmake.write_text(text)
# The OS data source owns the corpus. Each timed job maps only its actual
# compressed input into the fresh caller, rather than loading unused fixtures.
text=cmake.read_text().replace('  "'+str(app/'fixtures.c')+'"\n','');cmake.write_text(text)
driver_cmake=driver/'CMakeLists.txt';text=driver_cmake.read_text()
if '# PRPC input source' not in text:
    text+='\n# PRPC input source\n'+\
        'target_sources(sel4test-driver PRIVATE "'+str(app/'fixtures.c')+'")\n'+\
        'target_include_directories(sel4test-driver PRIVATE "'+str(app)+'" "'+str(root/'software/include')+'")\n'
    driver_cmake.write_text(text)

header=driver/'include/test_init_data.h';text=header.read_text()
if 'app_result;' not in text:
    text=text.replace('#include <stdint.h>','#include <stdint.h>\n#include "prpc_app_os_result.h"')
    text=text.replace('} test_init_data_t;','    prpc_app_os_result app_result;\n} test_init_data_t;')
    header.write_text(text)
text=header.read_text()
if 'app_input_pages;' not in text:
    text=text.replace('    prpc_app_os_result app_result;',
        '    uintptr_t app_input;\n    uint64_t app_compressed_size,app_original_size;\n'+
        '    unsigned app_input_pages;\n    char app_expected[512];\n    prpc_app_os_result app_result;')
    header.write_text(text)
link(app/'os_result.h',driver/'include/prpc_app_os_result.h')
link(app/'os_result.h',test/'include/prpc_app_os_result.h')

main=driver/'src/main.c';text=main.read_text()
if 'PRPC_APP_COMPLETE' not in text:
    text=text.replace('#include <regex.h>','#include <regex.h>\n#include <inttypes.h>\n'+
        'static inline uint64_t prpc_app_cycles(void) { uint64_t v;\n'+
        ('__asm__ volatile("csrr %0,0xcc0":"=r"(v)::"memory");' if args.platform=='blackparrot' else
         '__asm__ volatile("rdcycle %0":"=r"(v)::"memory");')+' return v; }\n')
    text=text.replace('allocate_untypeds(untypeds, BIT(19), 1)','allocate_untypeds(untypeds, BIT(22), 1)')
    start='                if (test_types[tt]->set_up != NULL) {'
    assert start in text
    text=text.replace(start,'                memset(&e->init->app_result,0,sizeof(e->init->app_result));\n'+
        '                uint64_t prpc_app_started=prpc_app_cycles();\n'+start,1)
    end='                sel4test_end_test(result);'
    assert end in text
    printer='''                uint64_t prpc_app_finished=prpc_app_cycles();
                prpc_app_os_result *a=&e->init->app_result;
                printf("PRPC_APP_COMPLETE test=%s cycles=%" PRIu64 " result=%d\\n",
                       tests[i]->name,prpc_app_finished-prpc_app_started,result);
                if(a->magic==PRPC_APP_RESULT_MAGIC) {
                    printf("PRPC_APP_PHASE fixture=%" PRIu64 " mode=%" PRIu64
                        " setup=%" PRIu64 " init=%" PRIu64 " run=%" PRIu64
                        " fini=%" PRIu64 " cleanup=%" PRIu64 " body=%" PRIu64
                        " calls=%" PRIu64 " software_calls=%" PRIu64 " hardware_calls=%" PRIu64 "\\n",
                        a->fixture,a->mode,a->setup,a->init,a->run,a->fini,a->cleanup,a->body,
                        a->calls,a->software_calls,a->hardware_calls);
                    printf("PRPC_APP_REPORT %s\\n",a->report);
                }
'''
    text=text.replace(end,printer+end,1);main.write_text(text)
text=main.read_text()
if 'PRPC_APP_REQUEST_REPORT' not in text:
    text=text.replace('" hardware_calls=%" PRIu64 "\\n",',
        '" hardware_calls=%" PRIu64 " requests=%" PRIu64 " verified=%" PRIu64 "\\n",')
    text=text.replace('a->calls,a->software_calls,a->hardware_calls);',
        'a->calls,a->software_calls,a->hardware_calls,a->requests,a->verified);')
    text=text.replace('printf("PRPC_APP_REPORT %s\\n",a->report);',
        '''printf("PRPC_APP_REPORT %s\\n",a->reports[a->requests-1]);
                    for(unsigned request=0;request<a->requests;request++) {
                        printf("PRPC_APP_REQUEST index=%u cycles=%" PRIu64 " calls=%" PRIu64 " arena=%" PRIu64 "\\n",
                            request,a->request_cycles[request],a->request_calls[request],a->arena_used[request]);
                        printf("PRPC_APP_REQUEST_REPORT index=%u %s\\n",request,a->reports[request]);
                    }''')
    main.write_text(text)
text=main.read_text()
if 'prpc_app_order' not in text:
    text=text.replace('static inline uint64_t prpc_app_cycles',
        'volatile uint64_t prpc_app_order __attribute__((section(".data"))) = UINT64_C(0x5052504300000000);\n'+
        'static inline uint64_t prpc_app_cycles',1)
    anchor='    qsort(tests, num_tests, sizeof(testcase_t *), test_comparator);'
    assert anchor in text
    text=text.replace(anchor,anchor+'''
    /* Trial images differ only in this initialized data word. Rotate whole
     * three-size mode groups so each path occupies every position once. */
    if(num_tests) {
        testcase_t *ordered[num_tests];
        unsigned shift=(((unsigned)prpc_app_order&3u)*3u)%(unsigned)num_tests;
        for(int i=0;i<num_tests;i++)ordered[i]=tests[(i+shift)%num_tests];
        memcpy(tests,ordered,sizeof(ordered));
        printf("PRPC_APP_ORDER trial=%u cases=%d\\n",(unsigned)prpc_app_order&3u,num_tests);
    }
''',1)
    main.write_text(text)
text=main.read_text()
if args.persistent and 'PRPC_PERSISTENT_ORDER' not in text:
    start=text.index('    /* Trial images differ only')
    end=text.index('    }\n',start)+len('    }\n')
    text=text[:start]+'''    /* PRPC_PERSISTENT_ORDER: mode groups rotate; fresh/reused groups alternate. */
    if(num_tests) {
        const unsigned modes[]={0,1,
#ifdef CONFIG_PLAT_BLACKPARROT
            2,
#endif
            3};
        unsigned count=sizeof(modes)/sizeof(modes[0]),next=0;
        unsigned trial=(unsigned)prpc_app_order&3u;
        testcase_t *ordered[num_tests];
        assert(num_tests==count*6);
        for(unsigned position=0;position<count;position++)
            for(unsigned group=0;group<2;group++)
                for(unsigned fixture=0;fixture<3;fixture++) {
                    unsigned mode=modes[(position+trial)%count],reuse=(group+(trial&1))&1;
                    testcase_t *found=NULL;
                    for(unsigned i=0;i<num_tests;i++)
                        if(tests[i]->name[7]=='0'+reuse&&tests[i]->name[8]=='0'+mode&&tests[i]->name[9]=='A'+fixture)
                            found=tests[i];
                    assert(found);ordered[next++]=found;
                }
        assert(next==num_tests);memcpy(tests,ordered,sizeof(ordered));
        printf("PRPC_APP_ORDER trial=%u cases=%d\\n",trial,num_tests);
    }
'''+text[end:]
    main.write_text(text)
text=main.read_text()
if 'app_input_source' not in text:
    text=text.replace('#include <inttypes.h>','#include <inttypes.h>\n#include "log_report.h"')
    anchor='                test_result_t result = test_types[tt]->run_test(tests[i], (uintptr_t)e);'
    assert anchor in text
    setup='''                /* app_input_source: cached input, copied/mapped inside lifetime. */
                unsigned input_index=tests[i]->name[strlen(tests[i]->name)-1]-'A';
                assert(input_index<log_fixture_count);
                const log_fixture *input=&log_fixtures[input_index];
                unsigned input_pages=(input->compressed_size+4095)/4096;
                void *input_copy=vspace_new_pages(&e->vspace,seL4_AllRights,input_pages,seL4_PageBits);
                assert(input_copy);
                memset(input_copy,0,input_pages*4096);
                memcpy(input_copy,input->compressed,input->compressed_size);
                void *input_remote=vspace_share_mem(&e->vspace,&e->test_process.vspace,input_copy,
                    input_pages,seL4_PageBits,seL4_CapRights_new(false,false,true,false),true);
                assert(input_remote);
                e->init->app_input=(uintptr_t)input_remote;
                e->init->app_input_pages=input_pages;
                e->init->app_compressed_size=input->compressed_size;
                e->init->app_original_size=input->original_size;
                strcpy(e->init->app_expected,input->expected);
'''
    text=text.replace(anchor,setup+anchor,1)
    text=text.replace('                uint64_t prpc_app_finished=prpc_app_cycles();',
        '                vspace_unmap_pages(&e->vspace,input_copy,input_pages,seL4_PageBits,VSPACE_FREE);\n'+
        '                uint64_t prpc_app_finished=prpc_app_cycles();',1)
    main.write_text(text)
child=test/'src/main.c';text=child.read_text()
text=text.replace('        printf("Running test %s (%s)\\n", test->name, test->description);','        /* Application carrier: publish only after lifetime timing. */')
text=text.replace('    printf("Test %s %s\\n", init_data->name, result == SUCCESS ? "passed" : "failed");','    if(result!=SUCCESS) printf("Test %s failed\\n",init_data->name);')
if 'app_input_pages' not in text:
    text=text.replace('void *existing_frames[init_data->stack_pages + 3];',
        'void *existing_frames[init_data->stack_pages + 3 + init_data->app_input_pages];')
    text=text.replace('    existing_frames[init_data->stack_pages + 2] = NULL;',
        '    for(unsigned i=0;i<init_data->app_input_pages;i++)\n'+
        '        existing_frames[init_data->stack_pages+2+i]=(void *)(init_data->app_input+i*4096);\n'+
        '    existing_frames[init_data->stack_pages+2+init_data->app_input_pages]=NULL;')
child.write_text(text)

# Shared aliases have no allocation cookie, so the pinned vspace teardown
# deliberately skips them. Release their caps before freeing the source pages;
# otherwise allocman can recycle an untyped with surviving descendants.
text=main.read_text()
if '/* app_input_alias_cleanup */' not in text:
    anchor='                if (test_types[tt]->tear_down != NULL) {'
    assert anchor in text
    text=text.replace(anchor,
        '                /* app_input_alias_cleanup */\n'+
        '                vspace_unmap_pages(&e->test_process.vspace,input_remote,input_pages,seL4_PageBits,VSPACE_FREE);\n'+anchor,1)
    text=text.replace('                vspace_unmap_pages(&e->vspace,input_copy,input_pages,seL4_PageBits,VSPACE_FREE);',
        '                for(unsigned n=0;n<input_pages;n++)\n'+
        '                    vspace_unmap_pages(&e->vspace,(char *)input_copy+n*4096,1,seL4_PageBits,VSPACE_FREE);',1)
    main.write_text(text)

args.build.mkdir(parents=True,exist_ok=True)
command=[str(args.checkout/'init-build.sh'),'-DPLATFORM='+args.platform,'-DKernelSel4Arch=riscv64',
    '-DSIMULATION=ON','-DRELEASE=ON','-DKernelFastpath=ON','-DSel4testRpcOnly=ON',
    '-DSel4testRpcPrinting=ON','-DLibSel4MuslcSysMorecoreBytes=65536',
    '-DLibSel4TestPrinterRegex='+('^PRPCLOG' if args.persistent else '^PRPCLOG0'),
    '-DCROSS_COMPILER_PREFIX=/home/coyang/zynq-parrot/install/bin/riscv64-unknown-elf-']
if args.platform=='blackparrot':command.append('-DKernelBlackParrotTestFinish=ON')
environment=os.environ.copy()
if args.platform=='qemu-riscv-virt':environment['PATH']=str(args.qemu_directory)+os.pathsep+environment['PATH']
subprocess.run(command,cwd=args.build,env=environment,check=True)
print('Configured complete application carrier:',args.build)
