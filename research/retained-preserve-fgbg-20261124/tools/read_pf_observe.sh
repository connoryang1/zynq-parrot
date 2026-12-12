#!/bin/bash
# Read the BP_PREFETCH_OBSERVE GP0 words (0x48..0x78, see top_zynq prefetch_observe)
# from the PYNQ board via /dev/mem after a run, and print one PREFETCH_OBSERVE line
# in the same format ps.cpp prints in simulation, plus derived means.
# Usage: tools/read_pf_observe.sh [label]   (board must be idle; reads only status words)
HOST=${PYNQ_HOST:-xilinx@192.168.4.35}
ssh -o BatchMode=yes "$HOST" 'pgrep -x control-program >/dev/null && { echo "BUSY"; exit 3; }; sudo -n python3 -c "
import mmap,os,struct
f=os.open(\"/dev/mem\",os.O_RDONLY|os.O_SYNC); m=mmap.mmap(f,0x1000,mmap.MAP_SHARED,mmap.PROT_READ,offset=0x40000000)
print(\" \".join(str(struct.unpack(\"<I\",m[o:o+4])[0]) for o in range(0x48,0x7c,4)))
"' | python3 -c '
import sys
label=sys.argv[1]
v=[int(x) for x in sys.stdin.read().split()]
n="pf_ar dm_ar ar_stall ar_stall_pf pf_pre_sum pf_post_sum pf_busy pf_max r_pre_stall r_post_pf_stall pf_beats pf_gap dm_pre_sum".split()
d=dict(zip(n,v))
print("PREFETCH_OBSERVE "+label+" "+" ".join(f"{k}={d[k]}" for k in n))
pa=max(d["pf_ar"],1); da=max(d["dm_ar"],1)
print(f"  pf: mean HP0 latency {d['"'"'pf_pre_sum'"'"']/pa:.1f}  mean end-to-end {d['"'"'pf_post_sum'"'"']/pa:.1f}  mean outstanding when busy {d['"'"'pf_post_sum'"'"']/max(d['"'"'pf_busy'"'"'],1):.2f}  max pre/post {d['"'"'pf_max'"'"']&0xff}/{(d['"'"'pf_max'"'"']>>16)&0xff}  AR stall/pf-AR {d['"'"'ar_stall_pf'"'"']/pa:.1f}  gap/pf-AR {d['"'"'pf_gap'"'"']/pa:.1f}")
print(f"  dm: mean HP0 latency {d['"'"'dm_pre_sum'"'"']/da:.1f}  r_pre_stall {d['"'"'r_pre_stall'"'"']}  r_post_pf_stall {d['"'"'r_post_pf_stall'"'"']}")
' "${1:-board}"
