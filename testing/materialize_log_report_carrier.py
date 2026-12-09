#!/usr/bin/env python3
"""Create an isolated pinned OS carrier; never edit the integration checkout."""
import argparse
import io
import json
import shutil
from pathlib import Path
import subprocess
import tarfile
import xml.etree.ElementTree as ET

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--seed',type=Path,default=Path('/home/coyang/zynq-parrot-sel4-integration/artifacts/sel4'))
parser.add_argument('--checkout',type=Path,default=Path('/dev/shm/prpc-application-sel4'))
parser.add_argument('--carrier',type=Path,default=Path('/dev/shm/prpc-application-carrier'))
modes=parser.add_mutually_exclusive_group()
modes.add_argument('--rpc-r3-checked',action='store_true',help='add the verified one-attempt client to the r3 carrier')
modes.add_argument('--rpc-r3',action='store_true',help='pin the ASID-tag/retarget seL4 evaluation carrier')
args=parser.parse_args()
root=Path(__file__).resolve().parents[1]
checkpoint=('a73d513b64179fe1582b1c084e6beb14bf479e83' if args.rpc_r3_checked else
            'adabc478086215c3c22324566159746dc6761f12' if args.rpc_r3 else
            'a0d6756c0fd81f1b4f6b0ff9c714be24e20dc727')
args.checkout.mkdir(parents=True,exist_ok=True);args.carrier.mkdir(parents=True,exist_ok=True)
manifest=args.seed/'.repo/manifests'
tree=ET.fromstring((manifest/'default.xml').read_text())
projects=[('.repo/manifests','ae4780bcdc221959949a0ec0aeb559337ea503d0')]+[(p.attrib['path'],p.attrib['revision']) for p in tree.findall('project')]
for name,revision in projects:
    destination=args.checkout/name
    if not (destination/'.git').exists():
        destination.parent.mkdir(parents=True,exist_ok=True)
        subprocess.run(['git','clone','--shared','--no-checkout',str(args.seed/name),str(destination)],check=True)
        subprocess.run(['git','-C',str(destination),'checkout','--detach',revision],check=True)
    assert subprocess.check_output(['git','-C',str(destination),'rev-parse','HEAD'],text=True).strip()==revision
    # The pinned musl CMake recipe copies its source and removes a .git FILE.
    # Match repo-tool's layout rather than leaving clone's .git directory.
    gitdir=destination/'.git'
    if gitdir.is_dir():
        metadata=args.checkout/'.repo/project-git'/(name.replace('/','_')+'.git')
        metadata.parent.mkdir(parents=True,exist_ok=True)
        shutil.move(str(gitdir),str(metadata))
        gitdir.write_text('gitdir: '+str(metadata.resolve())+'\n')
for project in tree.findall('project'):
    for link in project.findall('linkfile'):
        destination=args.checkout/link.attrib['dest']
        if not destination.exists():destination.symlink_to(args.checkout/project.attrib['path']/link.attrib['src'])
firmware='7830e987856eb1319c82664702892b6d50a93e7a'
if subprocess.run(['git','-C',str(args.checkout/'tools/opensbi'),'cat-file','-e',firmware],
                  stderr=subprocess.DEVNULL).returncode:
    firmware_seed=args.seed.parent/'sel4-package/opensbi-src'
    if firmware_seed.exists() and subprocess.check_output(['git','-C',str(firmware_seed),'rev-parse','HEAD'],text=True).strip()==firmware:
        subprocess.run(['git','-C',str(args.checkout/'tools/opensbi'),'fetch',str(firmware_seed),'HEAD'],check=True)
    else:
        subprocess.run(['git','-C',str(args.checkout/'tools/opensbi'),'fetch',str(args.seed/'tools/opensbi'),firmware],check=True)
archive=subprocess.check_output(['git','archive',checkpoint,'sel4','scripts/sel4','linux-tests/opensbi-platform'],cwd=root)
with tarfile.open(fileobj=io.BytesIO(archive)) as source:source.extractall(args.carrier)
subprocess.run([str(args.carrier/'scripts/sel4/materialize_sel4test_ipc_baseline.sh'),str(args.checkout)],check=True)
subprocess.run([str(args.carrier/'scripts/sel4/materialize_blackparrot_platform.sh'),str(args.checkout)],check=True)
for repository,patch in [('kernel','sel4-blackparrot-rpc-kernel.patch'),('projects/sel4test','sel4test-blackparrot-rpc-validation.patch')]:
    path=args.carrier/'sel4/patches'/patch
    applied=subprocess.run(['git','-C',str(args.checkout/repository),'apply','--reverse','--check',str(path)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode==0
    if not applied:subprocess.run(['git','-C',str(args.checkout/repository),'apply',str(path)],check=True)
data={'carrier_checkpoint':checkpoint,'purpose':('ASID-tag seL4 app controls' if args.rpc_r3 or args.rpc_r3_checked else 'accepted descriptor-v1 OS carrier'),
      'checkout':str(args.checkout),'carrier':str(args.carrier),'projects':dict(projects)}
(args.carrier/'source.json').write_text(json.dumps(data,indent=2)+'\n')
destination=root/'logs/protected-library-application-20261120';destination.mkdir(exist_ok=True)
(destination/('carrier-'+args.checkout.name+'.json')).write_text(json.dumps(data,indent=2)+'\n')
print('Materialized isolated accepted OS carrier; integration agent sources unchanged')
