#!/usr/bin/env python3
"""
Extract all DfuSe segments into a structured blob:
  [uint32_t num_segments]
  for each segment:
    [uint32_t address]
    [uint32_t size]
    [size bytes of data]
    [0-3 bytes padding to 4-byte alignment, filled 0xFF]
"""
import struct, sys

def extract(dfu_path, out_path):
    d = open(dfu_path, 'rb').read()
    assert d[:5] == b'DfuSe', f"{dfu_path}: not a DfuSe file"

    nb_targets = d[10]
    off = 11
    segs = []

    for _ in range(nb_targets):
        nb_elements = struct.unpack_from('<I', d, off + 270)[0]
        off += 274
        for _ in range(nb_elements):
            addr, size = struct.unpack_from('<II', d, off)
            off += 8
            segs.append((addr, d[off:off + size]))
            off += size

    with open(out_path, 'wb') as f:
        f.write(struct.pack('<I', len(segs)))
        for addr, data in segs:
            f.write(struct.pack('<II', addr, len(data)))
            f.write(data)
            pad = (4 - len(data) % 4) % 4
            f.write(b'\xff' * pad)

    print(f"Extracted {len(segs)} segment(s) from {dfu_path} -> {out_path}")
    for i, (addr, data) in enumerate(segs):
        print(f"  [{i}] 0x{addr:08X}  {len(data)} bytes")

if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(f"Usage: {sys.argv[0]} input.dfu output.bin")
    extract(sys.argv[1], sys.argv[2])
