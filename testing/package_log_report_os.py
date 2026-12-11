#!/usr/bin/env python3
"""Package the fixed OS application and change only trial-order data between images."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--carrier',type=Path,default=Path('/dev/shm/prpc-application-carrier'))
parser.add_argument('--checkout',type=Path,default=Path('/dev/shm/prpc-application-sel4'))
parser.add_argument('--build',type=Path,default=Path('/dev/shm/prpc-application-build'))
parser.add_argument('--package',type=Path,default=Path('/dev/shm/prpc-application-package'))
parser.add_argument('--output',type=Path,help='fresh evidence path; never overwrite accepted images')
mode=parser.add_mutually_exclusive_group()
mode.add_argument('--persistent',action='store_true')
mode.add_argument('--json-quote',action='store_true')
parser.add_argument('--nbf-tool',type=Path)
parser.add_argument('--firmware-prefix',default='/home/coyang/zynq-parrot-sel4-integration/artifacts/opensbi-tools/bin/riscv64-opensbi-')
args=parser.parse_args();root=Path(__file__).resolve().parents[1]
if args.json_quote and not args.output: parser.error('--json-quote requires a fresh --output')
out=args.output or root/'logs/protected-library-application-20261120'
out.mkdir(parents=True,exist_ok=True)
if args.json_quote and any(out.iterdir()): parser.error('--output must be empty for JSON quotes')
stem='json-quote' if args.json_quote else 'log-report'
rotations=6 if args.json_quote else 4
prefix=Path('/home/coyang/zynq-parrot/install/bin/riscv64-unknown-elf-')
server=args.build/'apps/sel4test-driver/sel4test-tests/sel4-rpc-server'
dis=subprocess.check_output([str(prefix)+'objdump','-d',str(server)],text=True)
assert dis.count('csrw\t0x809,')==1 and '\trdcycle\t' not in dis
original=args.carrier/'scripts/sel4/package_blackparrot_rpc_nbf.sh'
text=original.read_text();start=text.index('rpc_server_disassembly=');end=text.index('mkdir -p "$work_dir"',start)
text=text[:start]+'# Application server has no per-service timestamp instrumentation.\n'+text[end:]
text=text.replace('set -- --skip_zeros --config','set -- --skip_zeros --keep_mem_zeros --config')
helper=original.with_name('package_log_report_nbf.sh');helper.write_text(text);helper.chmod(0o755)
env=os.environ.copy();env.update(SEL4_CROSS_PREFIX=str(prefix),OPENSBI_CROSS_PREFIX=args.firmware_prefix,
    OPENSBI_RISCV_ISA='rv64imafdc',NBF_TOOL=str(args.nbf_tool or root/'import/black-parrot/bp_common/software/py/nbf.py'))
base=args.package/(stem+'-base.nbf')
subprocess.run([str(helper),str(args.build),str(args.checkout/'tools/opensbi'),str(args.package),str(base)],env=env,check=True)
firmware=args.package/'opensbi-build/platform/generic/blackparrot/firmware/fw_payload.elf'
data=firmware.read_bytes();magic=struct.pack('<Q',0x51554f5400000000 if args.json_quote else 0x5052504300000000)
positions=[i for i in range(len(data)) if data.startswith(magic,i)]
assert len(positions)==1, f'ambiguous trial-order word in firmware: {positions}'
offset=positions[0];assert data[:6]==b'\x7fELF\x02\x01'
phoff=struct.unpack_from('<Q',data,32)[0];entsize,count=struct.unpack_from('<HH',data,54)
address=None
for index in range(count):
    kind,flags,fileoff,vaddr,paddr,filesz,memsz,align=struct.unpack_from('<IIQQQQQQ',data,phoff+index*entsize)
    if kind==1 and fileoff<=offset and offset+8<=fileoff+filesz:address=paddr+offset-fileoff
assert address is not None and address>=0x80000000
lines=base.read_text().splitlines();record=None
for index,line in enumerate(lines):
    op,addr,value=(int(x,16) for x in line.split('_'))
    if op in (2,3) and addr>=0x80000000 and addr<=address<addr+(8 if op==3 else 4):
        assert record is None;record=(index,op,addr,value)
assert record
index,op,addr,value=record;shift=(address-addr)*8
assert ((value>>shift)&255)==0
images=[]
for trial in range(rotations):
    changed=list(lines);new=value|(trial<<shift)
    changed[index]=f'{op:02x}_{addr:016x}_{new:016x}'
    assert sum(a!=b for a,b in zip(lines,changed))==(trial!=0)
    path=out/f'prpc-{stem}-order{trial}.nbf';path.write_text('\n'.join(changed)+'\n')
    images.append({'trial':trial,'nbf':str(path),'sha256':hashlib.sha256(path.read_bytes()).hexdigest()})
manifest={'source_checkpoint':subprocess.check_output(['git','rev-parse','HEAD'],cwd=root,text=True).strip(),
    'carrier_checkpoint':'a0d6756c0fd81f1b4f6b0ff9c714be24e20dc727','trial_order_address':hex(address),
    'firmware_sha256':hashlib.sha256(data).hexdigest(),'images':images,'timing':'root before caller process setup through caller teardown; report publication in memory; printing afterwards',
    'excluded':'OS/firmware boot and external input I/O','cases':24 if args.persistent else 12,'trials':4,
    'persistent':args.persistent,'requests_per_sequence':[1,8] if args.persistent else [1],
    'profiles':{'direct':{'input':1024,'output':2048},'ipc-narrow':{'input':1024,'output':2048},
                'hardware':{'input':1024,'output':2048},'ipc-wide':{'input':8192,'output':32768}}}
if args.json_quote:
    profile_path = args.build / 'quote-profile.json'
    profile = json.loads(profile_path.read_text()) if profile_path.exists() else {}
    identity=args.carrier/'source.json'
    if identity.exists():
        manifest['carrier_checkpoint']=json.loads(identity.read_text())['carrier_checkpoint']
    checked=manifest['carrier_checkpoint']=='a73d513b64179fe1582b1c084e6beb14bf479e83'
    if checked:
        kernel=args.build/'kernel/kernel.elf'
        client=server.with_name('sel4test-tests')
        assert b'JSON_QUOTE_KERNEL_FAULT cause=' in kernel.read_bytes()
        assert b'JSON_QUOTE_CONTROL kind=' in client.read_bytes()
        names=subprocess.check_output([str(prefix)+'nm',str(client)],text=True)
        symbol = 'protected_rpc_call' if profile.get('public_api_r3') else 'protected_rpc_call_words'
        assert any(line.endswith(' ' + symbol) for line in names.splitlines())
        config=(args.build/'kernel/gen_config/kernel/gen_config.h').read_text().splitlines()
        flags=dict(line.split()[1:3] for line in config if line.startswith('#define CONFIG_') and len(line.split())>=3)
        for key,value in [('CONFIG_BLACKPARROT_RPC_RETARGET','1'),('CONFIG_BLACKPARROT_ASID_REUSE','1'),
                          ('CONFIG_BLACKPARROT_RPC_BUDGET_UNITS','255'),('CONFIG_BLACKPARROT_UP_LOCAL_FENCE','1'),
                          ('CONFIG_PRINTING','1')]:
            assert flags[key]==value, (key,flags[key])
        digest=lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
        manifest['qualification']={'kernel_sha256':digest(kernel),'server_sha256':digest(server),
             'client_sha256':digest(client),'elfloader_sha256':digest(args.build/'elfloader/elfloader'),
             'fault_reporter_source_sha256':digest(args.checkout/'kernel/src/plat/blackparrot/machine/rpc.c'),
             'qualification_cases':2,'timing_cases':6,
             'accepted_causes':{'synchronous':2,'budget':10},'budget_cycles':65280,
             'checks':'bad binding denied, hardware fault, revoked retry, successful fresh binding and full quote replies',
             'required_rtl':'e232bc1cf5 (top 20403e75d) or separately qualified compatible implementation'}
    manifest.update(timing='service setup through cleanup; sequential input-to-verified-reply intervals and full offline block intervals retained',
                    cases=6,trials=6,requests_per_sequence=[64 * profile.get('streams', 1)], public_api_r3=profile.get('public_api_r3', False),
                    profiles=['direct','ordinary seL4 IPC','protected hardware'],batch_sizes=[1,16])
if args.json_quote and profile.get('offline_batches'):
    manifest['batch_sizes'] = [16, 64]
    manifest['timing'] = 'complete worker lifetime; known-ahead input batched in groups of 16 or 64'
    if 'qualification' in manifest:
        manifest['qualification']['qualification_cases'] = 0
        manifest['qualification']['checks'] = 'performance-only guest selects six normal application cases'
        manifest['qualification'].pop('accepted_causes', None)
(out/'images.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(f'PACKAGED {rotations} same-code images; only trial-order initialized data differs')
