"""Retain explicit original address ranges in a non-runnable focused PE analysis image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

parser = argparse.ArgumentParser()
parser.add_argument('source', type=Path)
parser.add_argument('output', type=Path)
parser.add_argument('--code', action='append', required=True, help='RVA:length, integers or0xhex')
parser.add_argument('--entry', required=True, type=lambda text: int(text, 0))
args = parser.parse_args()
if args.output.exists():
    raise RuntimeError('Choose a new output path; slices are immutable.')
source = args.source.read_bytes()
nt = struct.unpack_from('<I', source, 0x3c)[0]
optional = nt+24
table = optional+struct.unpack_from('<H', source, nt+20)[0]
count = struct.unpack_from('<H', source, nt+6)[0]
headers = struct.unpack_from('<I', source, optional+60)[0]
sections = []
for i in range(count):
    header = source[table+i*40:table+(i+1)*40]
    size, rva, raw_size, offset = struct.unpack_from('<IIII', header, 8)
    sections.append((header[:8].rstrip(b'\0').decode('ascii'), rva, size, offset, raw_size, struct.unpack_from('<I',header,36)[0]))

retained = []
for index, selection in enumerate(args.code):
    rva, length = (int(part,0) for part in selection.split(':'))
    match = [s for s in sections if s[5]&0x20000000 and s[1] <= rva and rva+length <= s[1]+min(s[2],s[4])]
    if len(match) != 1:
        raise RuntimeError('Code selection must be wholly inside one captured executable section.')
    section = match[0]
    offset = section[3]+rva-section[1]
    retained.append((f'.code{index}', rva, source[offset:offset+length], 0x60000020, offset))
for name,rva,size,offset,raw_size,flags in sections:
    if name in ('.rdata','.data'):
        retained.append((name,rva,source[offset:offset+min(size,raw_size)],flags,offset))
retained.sort(key=lambda row:row[1])
if len(retained)*40+table > headers:
    raise RuntimeError('Too many sections for source headers.')
if not any(rva <= args.entry < rva+len(data) and flags&0x20000000 for _,rva,data,flags,_ in retained):
    raise RuntimeError('Entry must lie in retained code.')
result = bytearray(source[:headers])
result[table:table+count*40] = b'\0'*(count*40)
locations = []
for i,(name,rva,data,flags,source_offset) in enumerate(retained):
    raw_offset = (len(result)+511)&~511
    raw_size = (len(data)+511)&~511
    result.extend(b'\0'*(raw_offset+raw_size-len(result)))
    result[raw_offset:raw_offset+len(data)] = data
    section_header = struct.pack('<8sIIIIIIHHI',name.encode().ljust(8,b'\0'),len(data),rva,raw_size,raw_offset,0,0,0,0,flags)
    result[table+i*40:table+(i+1)*40] = section_header
    locations.append({'section':name,'rva':rva,'bytes':len(data),'source_offset':source_offset,'output_offset':raw_offset,
        'sha256':hashlib.sha256(data).hexdigest()})
struct.pack_into('<H',result,nt+6,len(retained))
struct.pack_into('<I',result,optional+16,args.entry)
struct.pack_into('<I',result,optional+64,0)
directory_count = struct.unpack_from('<I',result,optional+108)[0]
result[optional+112:optional+112+directory_count*8] = b'\0'*(directory_count*8)
provenance = {'kind':'derived-focused-native-analysis-image','source':str(args.source.resolve()),
    'source_sha256':hashlib.sha256(source).hexdigest(),'sha256':hashlib.sha256(result).hexdigest(),
    'selected_analysis_entry_rva':args.entry,'retained_ranges':locations,
    'limitations':['Only explicitly retained ranges are mapped. Other code, imports, and unwind tables are excluded.',
        'The selected analysis entry is an analyst candidate, not a recovered original executable entry.',
        'Original virtual addresses are preserved; output PE headers/file layout are derived.',
        'Function bodies crossing retained boundaries are incomplete. Not a runnable original.']}
args.output.write_bytes(result)
args.output.with_suffix('.provenance.json').write_text(json.dumps(provenance,indent=2),encoding='utf8')
print(json.dumps(provenance,indent=2))
