"""Lets the finished game play itself, unseen and silent: a new game, a run through Daventry, saving, loading, and a look at the picture.
Usage: play.py PROGRAM FOLDER [WINE]. FOLDER gets the pictures and what the game reported; the player's own saves are never touched."""

import os
import re
import shutil
import subprocess
import sys

from PIL import Image, ImageStat

program, out = map(os.path.abspath, sys.argv[1:3])
through = sys.argv[3:]  # something that runs a Windows program elsewhere
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
home = os.path.join(out, 'home')


def tap(t, scancode):
    return [(t, f'ev kdown {scancode}'), (t + 80, f'ev kup {scancode}')]


ENTER, ESC, DOWN, W, S, SPACE = 40, 41, 81, 26, 22, 44
play = [
    (1300, 'key 27'),
    (4000, f'shot {out}/menu.bmp'),
    (4500, 'key 13'),
    (6000, 'key 13'),
    (41000, 'key 13'),
]  # a new game; past Connor's first scene
play += [(64500, f'shot {out}/daventry.bmp'), (65000, f'ev kdown {W}'), (68000, f'ev kup {W}'), *tap(68500, SPACE)]
play += [
    *tap(71000, ESC),
    *tap(72500, DOWN),
    *tap(73000, DOWN),
    (73600, f'shot {out}/pause.bmp'),
    *tap(73700, ENTER),
    (75000, f'shot {out}/save.bmp'),
    *tap(75200, ENTER),
]
play += [(76000 + 60 * i, f'ev text _{c}') for i, c in enumerate('Test')] + [
    *tap(77000, ENTER),
    (80500, f'shot {out}/saved.bmp'),
    (120000, 'quit'),  # writing the save takes a while; cut short, it is damaged
]
load = [
    (1300, 'key 27'),
    *tap(13700, DOWN),
    *tap(14400, ENTER),
    (15600, f'shot {out}/load.bmp'),
    *tap(15800, ENTER),
    (43000, f'shot {out}/loaded.bmp'),
    (43500, f'ev kdown {S}'),
    (45500, f'ev kup {S}'),
    (46500, 'quit'),
]
wrong = []
for name, steps in (('play', play), ('load', load)):
    script, log = os.path.join(out, name + '.txt'), os.path.join(out, name + '.log')
    with open(script, 'w', newline='\n') as f:
        f.writelines(f'{t} {s}\n' for t, s in sorted(steps))
    env = dict(
        os.environ,
        KQ_INPUT=script,
        KQ_HOME=home,
        KQ_HIDDEN='1',
        KQ_WINDOWED='1280x720',
        KQ_DISMISS='1',
        KQ_WATCH='1',
        SDL_AUDIO_DRIVER='dummy',
        SDL_MAC_BACKGROUND_APP='1',
    )
    try:
        code = subprocess.run(
            [*through, program], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=steps[-1][0] / 1000 + 90
        ).returncode
    except subprocess.TimeoutExpired:
        code = 'it never ended'
    told = [f for f in os.listdir(home) if f == 'log.txt' or f.startswith('crash ')] if os.path.isdir(home) else []
    text = ''.join(open(os.path.join(home, f), errors='replace').read() for f in told)
    open(log, 'w').write(text)
    places = [tuple(map(float, p)) for p in re.findall(r' AT (-?\d+) (-?\d+)', text)]
    if code or 'crash:' in text or 'FATAL' in text:
        wrong.append(f'{name}: ended with {code}; see {log}')
    if not places or max(abs(a[0] - b[0]) + abs(a[1] - b[1]) for a in places for b in places) < 500:
        wrong.append(f'{name}: Connor did not walk')
    if name == 'play' and not any(f.endswith('.vol') for _, _, fs in os.walk(os.path.join(home, 'save')) for f in fs):
        wrong.append('play: nothing was saved')
for name in ('menu', 'daventry', 'pause', 'save', 'saved', 'load', 'loaded'):
    f = os.path.join(out, name + '.bmp')
    if not os.path.exists(f):
        wrong.append(f'no picture of {name}')
    elif max(ImageStat.Stat(Image.open(f).convert('L')).stddev) < 6:
        wrong.append(f'the picture of {name} is empty')
print('\n'.join(wrong) or 'A new game, walking, saving and loading all work.')
sys.exit(bool(wrong))
