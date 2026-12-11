"""Count input offered and consumed by the original zlib adapter on verified reports."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = '8cb1ffeee9f8b23ce010465166413aeea61fbe4a'
repo = Path(subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True).strip())

def replace_once(path, old, new):
    text = path.read_text()
    if text.count(old) != 1:
        raise RuntimeError(f'unexpected source at {path}')
    path.write_text(text.replace(old, new))

def run(build, incoming, outgoing):
    args = [build/'log-report', build/'prpc-worker', build/'zlib-plugin.so',
            '1', 'direct', str(incoming), str(outgoing)]
    output = subprocess.check_output(args, text=True)
    if output.splitlines()[-1] != 'PASS matched access-log reports':
        raise ValueError('report oracle failed')
    rows = []
    offered = consumed = emitted = calls = 0
    for line in output.splitlines():
        if line.startswith('STEP '):
            n, used, produced = map(int, line.split()[1:])
            if not (0 <= used <= n <= incoming and 0 <= produced <= outgoing):
                raise ValueError('stream bounds violated')
            offered += n
            consumed += used
            emitted += produced
            calls += 1
        if line.startswith('PRPC_APP_NATIVE '):
            fields = dict(word.split('=') for word in line.split()[1:])
            if (int(fields['compressed']) != consumed or int(fields['raw']) != emitted or
                    int(fields['calls']) != calls + 1 or fields['verified'] != '1'):
                raise ValueError('report counters disagree')
            rows.append((fields['case'],incoming,outgoing,calls,consumed,offered,offered-consumed,emitted))
            offered = consumed = emitted = calls = 0
    if len(rows) != 3:
        raise ValueError('missing fixture')
    return rows

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    source = subprocess.check_output(['git','-C',str(repo),'archive',SOURCE,'software'])
    subprocess.run(['tar','xf','-','-C',temp],input=source,check=True)
    src, build = root/'software', root/'build'
    app = src/'applications/log_report'
    native = app/'native.c'
    text = native.read_text().replace('argc==6','argc==7').replace('argc == 6','argc == 7')
    start = text.index('        if (!strcmp(argv[5], "fine"))')
    end = text.index('\n    }',start)
    native.write_text(text[:start].replace('#include <assert.h>', '#include <assert.h>\n#include <stdlib.h>')+'''        input_chunk = strtoul(argv[5], NULL, 10);
        output_chunk = strtoul(argv[6], NULL, 10);'''+text[end:])
    replace_once(app/'log_report.c','        position += (size_t)result.words[1];',
                 '        printf("STEP %zu %zu %zu\\n",input,(size_t)result.words[1],result.sizes[1]);\n'
                 '        position += (size_t)result.words[1];')
    subprocess.run(['make','-s','-C',str(src),'-f','Makefile.application','BUILD='+str(build),
                    str(build/'log-report'),str(build/'zlib-plugin.so')],check=True,stdout=sys.stderr)
    out = csv.writer(sys.stdout, lineterminator='\n')
    out.writerow(('fixture','input_limit','output_limit','inflate_calls','compressed_bytes',
                  'offered_input_bytes','repeated_input_bytes','output_bytes'))
    for out_limit in (2048,32768):
        for in_limit in (128,256,512,1024,2048,4096,8192):
            out.writerows(run(build,in_limit,out_limit))
