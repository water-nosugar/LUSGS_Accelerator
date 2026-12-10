"""Convert FASTSolver's native-order blocks and permuted RHS to two BSR cases."""
import hashlib
import math
import struct
import sys
from array import array
from pathlib import Path

def values(data, offset, count, dtype):
    out = array(dtype)
    end = offset + count * out.itemsize
    out.frombytes(memoryview(data)[offset:end])
    assert len(out) == count
    return out, end

def main(raw_path, split_path):
    assert sys.byteorder == "little" and array("I").itemsize == 4
    raw = Path(raw_path).read_bytes()
    magic, version, size, step, _, n, nz = struct.unpack_from("<8s4I2Q", raw)
    assert (magic, version, size) == (b"CFD5RAW1", 1, 5)
    row, off = values(raw, 40, n+1, "I")
    col, off = values(raw, off, nz, "I")
    blocks, off = values(raw, off, 25*nz, "d")
    original_rhs, off = values(raw, off, 5*n, "d")
    assert off == len(raw) and row[0] == 0 and row[-1] == nz and max(col) < n
    split = Path(split_path).read_bytes()
    tag, ver, bs, step2, _, cells, levels, lo, up, length = struct.unpack_from("<8s4I5Q", split)
    assert (tag, ver, bs, step2, cells) == (b"CFD5BSR1", 1, 5, step, n)
    assert len(split)-96 == length and hashlib.sha256(split[96:]).digest() == split[64:96]
    perm, _ = values(split, 96+4*(levels+1), n, "I")
    assert sorted(perm) == list(range(n)) and n+lo+up == nz
    rhs, _ = values(split, len(split)-3*n*5*8, n*5, "d")
    native = array("d", [0.0])*(5*n)
    for logical, physical in enumerate(perm):
        native[5*physical:5*physical+5] = rhs[5*logical:5*logical+5]
    assert native == original_rhs
    for b in (5, 8):
        x = array("d", (native[5*i+k%5] for i in range(n) for k in range(b)))
        packed, reference = array("d"), array("d")
        for i in range(n):
            terms = [[] for _ in range(b)]
            for j in range(row[i], row[i+1]):
                for k in range(b):
                    for r in range(b):
                        a = blocks[25*j+5*(r%5)+k%5]
                        packed.append(a)
                        terms[r].append(a*x[b*col[j]+k])
            reference.extend(map(math.fsum, terms))
        with open(f"bsr{b}.bin", "wb") as out:
            out.write(struct.pack("<3Q", n,nz,b))
            for field in (row,col,packed,x,reference):
                field.tofile(out)
        print(f"b={b} rows={n} blocks={nz}", flush=True)

if __name__ == "__main__":
    main(*sys.argv[1:])
