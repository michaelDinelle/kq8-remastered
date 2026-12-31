"""Packs a game's big files without losing a bit, for src/pack.cpp to read. In place: only ever run it on the copy inside an app.

    pack.py FOLDER ENDING...

LZFSE in blocks of 128 KB, with the library every Mac has: a third smaller, and unpacked faster than a disk delivers. What does not
become 3 % smaller stays as it is. Every file is unpacked again and compared before it takes the place of the old one."""
import ctypes, os, pathlib, struct, sys
from concurrent.futures import ThreadPoolExecutor

BLOCK, LZFSE = 128 << 10, 0x801
lib = ctypes.CDLL('/usr/lib/libcompression.dylib')
for f in (lib.compression_encode_buffer, lib.compression_decode_buffer):
    f.restype, f.argtypes = ctypes.c_size_t, [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int]


def squeeze(b):
    to, back = ctypes.create_string_buffer(len(b)), ctypes.create_string_buffer(len(b))
    n = lib.compression_encode_buffer(to, len(b), b, len(b), None, LZFSE)
    if not 0 < n < len(b):
        return b
    p = to.raw[:n]
    assert lib.compression_decode_buffer(back, len(b), p, n, None, LZFSE) == len(b) and back.raw == b
    return p


def pack(path):
    d = path.read_bytes()
    if d[:8] == b'LZFSEBLK' or not d:
        return 0
    parts = [squeeze(d[i : i + BLOCK]) for i in range(0, len(d), BLOCK)]
    new = struct.pack(f'<8sqII{len(parts)}I', b'LZFSEBLK', len(d), BLOCK, len(parts), *map(len, parts)) + b''.join(parts)
    if len(new) > len(d) * 0.97:
        return 0
    part = path.with_name(path.name + '.part')
    part.write_bytes(new)
    os.replace(part, path)
    return len(d) - len(new)


if __name__ == '__main__':
    ends = {e.lower() for e in sys.argv[2:]}
    files = sorted((f for f in pathlib.Path(sys.argv[1]).rglob('*') if f.is_file() and not f.is_symlink() and f.suffix.lower() in ends), key=lambda f: -f.stat().st_size)
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        print(f'{sum(pool.map(pack, files)) / 1e6:.0f} MB saved')
