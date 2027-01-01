"""The game's three Indeo films as something every system plays by itself, at a quality that shows no difference, and the sound untouched.
Usage: films.py GAMEFOLDER OUTFOLDER apple|windows (needs ffmpeg)

For Apple's systems HEVC and ALAC. Compared with Sierra's own pictures, one by one, it is a little closer to them than the H.264 for Windows,
in four fifths of the space."""

import os
import subprocess
import sys

game, out, system = sys.argv[1:4]
os.makedirs(out, exist_ok=True)
SD = 'smpte170m'  # the colours of a television of the time
if system == 'apple':
    picture = '-c:v libx265 -crf 11 -preset slow -tune psnr -tag:v hvc1 -x265-params log-level=none'.split()
    sound, ending = 'alac', '.m4a'
else:
    picture = '-c:v libx264 -crf 12 -preset slow -tune film'.split()
    sound, ending = 'pcm_s16le', '.wav'
picture += f'-pix_fmt yuv420p -color_primaries {SD} -color_trc {SD} -colorspace {SD} -movflags +faststart'.split()
running = []
for name in ('W32opn_1', 'W32mdl_1', 'W32ndg_1'):
    film, to = os.path.join(game, name + '.dll'), os.path.join(out, name)
    command = ['ffmpeg', '-v', 'fatal', '-y', '-i', film, '-an', *picture, to + '.mp4', '-vn', '-c:a', sound, to + ending]
    running.append(subprocess.Popen(command))
assert not any([p.wait() for p in running]), 'ffmpeg could not read the films'
