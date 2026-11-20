#!/usr/bin/env python3
"""Build exact integer-CRT board images; never contact or modify the FPGA."""
from pathlib import Path
import argparse
import hashlib
import json
import subprocess

root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--install',type=Path,default=Path('/home/coyang/zynq-parrot/install'))
parser.add_argument('--output',type=Path,default=root/'logs/protected-library-evaluation-20261120/board-images')
parser.add_argument('--contexts',type=int,choices=(4,10),default=4)
parser.add_argument('--samples',type=int,default=64)
args=parser.parse_args()
assert 1 <= args.samples <= 128
out=args.output.resolve();out.mkdir(parents=True,exist_ok=True)
cc=args.install/'bin/riscv64-unknown-elf-gcc'
ld=args.install/'bin/riscv64-unknown-elf-ld'
objcopy=args.install/'bin/riscv64-unknown-elf-objcopy'
crt=root/'testing/fpga_crt';crt_out=out/'crt';crt_out.mkdir(exist_ok=True)
commands=[]
def run(command,stdout=None):
    command=list(map(str,command));commands.append(command)
    if stdout:
        with Path(stdout).open('w') as stream: subprocess.run(command,cwd=root,stdout=stream,check=True)
    else: subprocess.run(command,cwd=root,check=True)
base=[cc,'-I'+str(crt),'-mcmodel=medany','-mstrict-align']
for name,source,flags in [('early','early_start.S',['-D__ASSEMBLY__']),
    ('crt0','crt0.S',['-D__ASSEMBLY__','-D_start=dramfs_start','-U__riscv_flen']),
    ('crtmain','crtmain.S',['-D__ASSEMBLY__'])]:
    run(base+['-c',crt/source,'-o',crt_out/(name+'.o')]+flags)
for name in ('tls','traps','main'):
    run(base+['-c',crt/(name+'.c'),'-o',crt_out/(name+'.o'),'-fno-common','-fno-builtin','-nostdlib','-nostartfiles'])
crt_object=crt_out/'dramfs_integer_crt0.o'
run([ld,'-r','-o',crt_object]+[crt_out/(name+'.o') for name in ('early','crt0','crtmain','tls','traps','main')])
common=[cc,'-O2','-I'+str(root/'software/include'),'-I'+str(args.install/'riscv64-unknown-elf/include'),
    '--specs='+str(args.install/'riscv64-unknown-elf/lib/dramfs.specs'),
    '--specs='+str(args.install/'riscv64-unknown-elf/lib/perch.specs'),'-DNUM_THREADS=2',
    '-DBP_NUM_THREADS=2','-DBP_NUM_CONTEXTS='+str(args.contexts),'-DBP_FPGA_PROGRAM','-nostartfiles']
images=[]
def package(name,elf):
    mem=out/(name+'.mem');nbf=out/(name+'.nbf')
    run([objcopy,'-O','verilog',elf,mem]);mem.write_text(mem.read_text().replace('@8','@0'))
    # BP_FPGA_PROGRAM enters ordinary M mode. Debug entry would require the
    # simulator's explicit DRET startup and prevent normal MRET-to-U execution.
    run(['python3',root/'import/black-parrot/bp_common/software/py/nbf.py','--skip_zeros','--keep_mem_zeros',
         '--config','--mem',mem,'--ncpus','1'],nbf)
    images.append({'name':name,'elf':str(elf),'nbf':str(nbf),'sha256':hashlib.sha256(nbf.read_bytes()).hexdigest()})
control=out/'rpc_control.riscv'
run(common+['-DPRPC_OPERATION_CONTROL','-o',control,crt_object,root/'testing/mt_protected_rpc_hardware_test.c'])
package('prpc-eval-control',control)
for library in ('json','lz4','blake2','zlib'):
    directory=root/'testing/.prpc-libraries'/library
    run(['make','-C','testing',str(directory/'images.S'),'PRPC_LIBRARY='+library,'ZP_INSTALL_DIR='+str(args.install)])
    elf=out/(library+'.riscv')
    run(common+['-I'+str(directory),'-o',elf,crt_object,root/'testing/mt_protected_library_workloads_test.c',directory/'images.S'])
    # Vary only the runtime configuration word; the library/client code is identical.
    symbols=subprocess.check_output([args.install/'bin/riscv64-unknown-elf-nm','-n',elf],text=True)
    address=next(int(line.split()[0],16) for line in symbols.splitlines() if line.split()[-1]=='prpc_benchmark_config')
    patched=out/(library+'-samples.riscv')
    data=bytearray(elf.read_bytes())
    assert data[:6] == b'\x7fELF\x02\x01'
    # Map the symbol through PT_LOAD headers rather than searching binary bytes.
    import struct
    phoff=struct.unpack_from('<Q',data,32)[0];phentsize,phnum=struct.unpack_from('<HH',data,54)
    offset=None
    for index in range(phnum):
        kind,flags,fileoff,vaddr,paddr,filesz,memsz,align=struct.unpack_from('<IIQQQQQQ',data,phoff+index*phentsize)
        if kind==1 and vaddr<=address< vaddr+filesz: offset=fileoff+address-vaddr;break
    assert offset is not None
    config=args.samples | (1<<8) | (63<<16)
    struct.pack_into('<Q',data,offset,config);patched.write_bytes(data)
    package('prpc-eval-'+library,patched)
manifest={'boot_mode':'machine (BP_FPGA_PROGRAM; no NBF debug pulse)',
    'top':subprocess.check_output(['git','rev-parse','HEAD'],cwd=root,text=True).strip(),
    'rtl':subprocess.check_output(['git','rev-parse','HEAD'],cwd=root/'import/black-parrot',text=True).strip(),
    'contexts':args.contexts,'samples':args.samples,
    'config_modes':['function','runtime-direct','staged','mailbox','staged-packed','mailbox-packed'],
    'commands':commands,'images':images,'crt_sha256':hashlib.sha256(crt_object.read_bytes()).hexdigest()}
sources=subprocess.check_output(['git','ls-files','--cached','--others','--exclude-standard','software','testing'],cwd=root,text=True).splitlines()
manifest['source_sha256']={name:hashlib.sha256((root/name).read_bytes()).hexdigest() for name in sources
    if Path(name).suffix in ('.c','.h','.S','.ld','.py') or Path(name).name.startswith('Makefile')}
(out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
print('BUILT',len(images),'board programs without accessing the board:',out)
