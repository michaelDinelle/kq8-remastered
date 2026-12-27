"""Sierra's pictures and palettes, as arrays."""

import struct

import numpy as np


def palette(file):
    """256 colours of 8 bits each."""
    b = open(file, 'rb').read()
    assert b[20:24] == b'data', file
    return np.frombuffer(b, np.uint8, 1024, 28).reshape(256, 4)[:, :3]


def picture(file):
    """The colour number of every point."""
    b = open(file, 'rb').read()
    assert b[:4] == b'PBMP', file
    w, h = struct.unpack_from('<2I', b, 20)
    row = (w + 3) & ~3
    return np.frombuffer(b, np.uint8, row * h, b.index(b'data', 24) + 8).reshape(h, row)[:, :w]
