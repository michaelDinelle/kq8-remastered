"""The game's three Indeo films as something every system plays by itself: H.264 at a quality that shows no difference, and the sound untouched.
Usage: films.py GAMEFOLDER OUTFOLDER (needs ffmpeg)"""

import os
import subprocess
import sys

game, out = sys.argv[1:3]
os.makedirs(out, exist_ok=True)
SD = 'smpte170m'  # the colours of a television of the time
picture = [
    '-an',
    '-c:v',
    'libx264',
    '-crf',
    '12',
    '-preset',
    'slow',
    '-tune',
    'film',
    '-pix_fmt',
    'yuv420p',
    '-color_primaries',
    SD,
    '-color_trc',
    SD,
    '-colorspace',
    SD,
    '-movflags',
    '+faststart',
]
running = []
for name in ('W32opn_1', 'W32mdl_1', 'W32ndg_1'):
    to = os.path.join(out, name)
    running.append(
        subprocess.Popen(
            [
                'ffmpeg',
                '-v',
                'fatal',
                '-y',
                '-i',
                os.path.join(game, name + '.dll'),
                *picture,
                to + '.mp4',
                '-vn',
                '-c:a',
                'pcm_s16le',
                to + '.wav',
            ]
        )
    )
assert not any([p.wait() for p in running]), 'ffmpeg could not read the films'
