"""Find candidate x64 RIP-relative LEAs to literal anchors in an analysis image.

This is a seed finder, not an instruction decoder. Confirm every reported site
and containing function with REA/Ghidra before deriving a signature.
"""
import bisect
import json
from pathlib import Path
import struct
import sys

data = Path(sys.argv[1]).read_bytes()
nt = struct.unpack_from('<I', data, 0x3c)[0]
optional = nt + 24
base = struct.unpack_from('<Q', data, optional + 24)[0]
section_table = optional + struct.unpack_from('<H', data, nt + 20)[0]
sections = {}
for index in range(struct.unpack_from('<H', data, nt + 6)[0]):
    offset = section_table + index * 40
    name = data[offset:offset+8].rstrip(b'\0').decode('ascii')
    virtual_size, rva, raw_size, raw_offset = struct.unpack_from('<IIII', data, offset + 8)
    sections[name] = (rva, data[raw_offset:raw_offset+min(virtual_size, raw_size)])
text_rva, code = sections['.text']
constant_rva, constants = sections['.rdata']
_, unwind = sections['.pdata']
functions = sorted((start, end, info) for start, end, info in struct.iter_unpack('<III', unwind[:len(unwind)//12*12]) if start < end)
starts = [row[0] for row in functions]
results = []
for anchor in sys.argv[2:]:
    string_offset = constants.find(anchor.encode('ascii') + b'\0')
    if string_offset < 0:
        results.append({'anchor': anchor, 'status': 'literal-not-found'})
        continue
    target = base + constant_rva + string_offset
    sites = []
    for rex in (0x48, 0x4c):
        for modrm in (0x05, 0x0d, 0x15, 0x1d, 0x25, 0x2d, 0x35, 0x3d):
            prefix = bytes((rex, 0x8d, modrm))
            cursor = 0
            while True:
                cursor = code.find(prefix, cursor)
                if cursor < 0 or cursor+7 > len(code):
                    break
                rva = text_rva + cursor
                displacement = struct.unpack_from('<i', code, cursor+3)[0]
                if base+rva+7+displacement == target:
                    row = bisect.bisect_right(starts, rva)-1
                    function = functions[row] if row >= 0 and rva < functions[row][1] else None
                    sites.append({'address': hex(base+rva), 'rva': rva,
                        'candidate_function': hex(base+function[0]) if function else None,
                        'candidate_function_end': hex(base+function[1]) if function else None,
                        'bytes': code[cursor:cursor+7].hex(' ')})
                cursor += 1
    pointer_sites = []
    for name, (section_rva, section_data) in sections.items():
        pointer = struct.pack('<Q', target)
        cursor = 0
        while True:
            cursor = section_data.find(pointer, cursor)
            if cursor < 0:
                break
            pointer_sites.append({'section': name, 'address': hex(base+section_rva+cursor)})
            cursor += 1
    results.append({'anchor': anchor, 'address': hex(target), 'candidate_sites': sites,
                    'absolute_pointer_sites': pointer_sites,
                    'validation': 'raw-byte candidate; confirm instruction boundaries with REA'})
print(json.dumps(results, indent=2))
