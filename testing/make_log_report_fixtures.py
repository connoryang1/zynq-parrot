#!/usr/bin/env python3
"""Make predeclared complete-record prefixes and independent application reports."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re
import zlib

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('corpus',type=Path)
args=parser.parse_args()
root=Path(__file__).resolve().parents[1]
destination=root/'software/applications/log_report'
with gzip.open(args.corpus,'rb') as stream: prefix=stream.read(1048576)
rows=[];c=['/* Generated from unmodified complete-record prefixes; see fixtures.json. */',
           '#include "log_report.h"']
for limit in (65536,262144,1048576):
    data=prefix[:limit];data=data[:data.rfind(b'\n')+1]
    assert data and len(data)<=limit
    stats={'records':0,'malformed':0,'raw_bytes':len(data),'response_bytes':0,'unknown_bytes':0,
           **{'status_'+str(i)+'xx':0 for i in range(1,6)}}
    for line in data.splitlines():
        stats['records']+=1
        match=re.search(rb'" +([1-5][0-9]{2}) +(\d+|-) *$',line)
        if not match or len(line)>=8192: stats['malformed']+=1;continue
        stats['status_'+chr(match[1][0])+'xx']+=1
        if match[2]==b'-':stats['unknown_bytes']+=1
        else:stats['response_bytes']+=int(match[2])
    encoded=zlib.compress(data,6)
    expected=json.dumps(stats,separators=(',',':'))
    symbol='nasa_'+str(limit)
    c.append('static const unsigned char '+symbol+'[] = {')
    c.extend('    '+','.join(str(x) for x in encoded[i:i+24])+',' for i in range(0,len(encoded),24))
    c.append('};')
    rows.append({'name':'nasa-jul95-prefix-'+str(limit),'symbol':symbol,'target_prefix_bytes':limit,
        'original_bytes':len(data),'compressed_bytes':len(encoded),'records':stats['records'],
        'maximum_record_bytes':max(map(len,data.splitlines())),'report':expected,
        'original_sha256':hashlib.sha256(data).hexdigest(),'compressed_sha256':hashlib.sha256(encoded).hexdigest()})
c.append('const log_fixture log_fixtures[] = {')
for row in rows:
    c.append('    {'+json.dumps(row['name'])+','+row['symbol']+',sizeof('+row['symbol']+'),'+str(row['original_bytes'])+','+json.dumps(row['report'])+'},')
c+=['};','const size_t log_fixture_count=sizeof(log_fixtures)/sizeof(log_fixtures[0]);']
(destination/'fixtures.c').write_text('\n'.join(c)+'\n')
manifest={'source':'https://ita.ee.lbl.gov/traces/NASA_access_log_Jul95.gz',
    'description':'https://ita.ee.lbl.gov/html/contrib/NASA-HTTP.html',
    'source_gzip_sha256':hashlib.sha256(args.corpus.read_bytes()).hexdigest(),
    'selection':'first 64 KiB, 256 KiB, 1 MiB; stop at final complete record; no filtering/reordering',
    'encoding':'unchanged ASCII bytes recompressed as zlib stream at default level 6',
    'generator_zlib_version':zlib.ZLIB_VERSION,'cases':rows}
(destination/'fixtures.json').write_text(json.dumps(manifest,indent=2)+'\n')
for row in rows: print(row['name'],row['original_bytes'],row['compressed_bytes'],row['records'],row['maximum_record_bytes'])
