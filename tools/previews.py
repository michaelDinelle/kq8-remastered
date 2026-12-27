"""The short films for the previews in the options, played and filmed by the game itself, unseen and silent, in worlds all over the game.
Usage: previews.py PROGRAM GAMEFOLDER ARTFOLDER OUTFOLDER [FILM...] (about four minutes; needs ffmpeg)

A film is taken in every version at once (src/preview.cpp), so that switching a setting on and off never breaks the action. The versions
stand on top of each other in one file, in the order the menu counts them. Places come from the makers' own notes in each world's newWorld.cs."""

import os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
import defaults

program, game, art, out = (os.path.abspath(a) for a in sys.argv[1:5])
work = tempfile.mkdtemp(prefix='kq8-previews-')
BEGIN, TRAVEL = 30000, 13000  # ms until a new game has surely begun, and until another world is there
draw, flip = (
    ['100 ev kdown 9', '160 ev kup 9'],
    lambda t: [f'{t} ev kdown 22', f'{t + 20} ev kdown 44', f'{t + 200} ev kup 44', f'{t + 300} ev kup 22'],
)
goblin = lambda n, t, x, y: f'{t} con loadKQ_goblin2.kq_zg{n}_{x}_{y}_13750_0_0_0'
films = {  # world, place, milliseconds and what happens there, when the camera starts, versions, seconds, how fast the view turns
    'light': (
        'Daventry',
        '280300,198500,14200',
        draw
        + [
            '300 turn 2.75,-0.33',
            goblin(1, 900, 279500, 196400),
            goblin(2, 940, 280600, 195500),
            goblin(3, 980, 279300, 194300),
            goblin(4, 1020, 280500, 193300),
            '1300 hold 1',
        ],
        1900,
        'dark+all',
        4,
        0.08,
    ),
    'connor': (
        'IceWorld',
        '318833,298414,6150',
        ['6000 con move_Connor_0_318833_298414_6150', '6200 turn 0.6,-0.32'] + flip(9100),
        8000,
        'no_connor+all',
        4,
        0.1,
    ),
    'monster': ('Barren', '181500,90500,1400', draw + ['300 turn 2.9,-0.3', '1500 hold 1'], 3200, 'no_monster+all', 4, 0.25),
    'character': (
        'DeadCity',
        '57900,52000,-1',
        ['6000 ev kdown 25', '6060 ev kup 25', '6800 face Girl'],
        8300,
        'no_character+all',
        4,
        -0.05,
    ),
    'object': ('DeadCity', '60000,61000,-1', ['6000 turn 2.6,-0.2'], 8000, 'no_object+all', 4, 0.15),
    'mode': (
        'IceWorld',
        '318833,298414,6150',
        ['6000 con move_Connor_0_318833_298414_6150', '6200 turn 0.9,-0.12', '6300 key 82', '7000 go 309000,306000,300'],
        7900,
        'all+old',
        4,
        0,
    ),
    'height': (
        'IceWorld',
        '181796,481008,30135',
        ['300 turn 0,0.12', '6000 ev kdown 25', '6060 ev kup 25', '7500 look 82 -96 200'],
        8500,
        'h480+h720+h1080+h1440+h2160',
        3,
        0,
    ),
    'eyes': ('Barren', '28951,113541,-1', ['300 turn 3.0,0.1'], 2600, 'eyes', 5, 0.1),
    'bright': ('Gnome', '103947,38765,17800', ['6000 turn 1.2,-0.12'], 8000, 'all', 4, 0.15),
}
PORTAL = """[portal]
classType=KQPortal
currAnimName=stop
colliderType=33
world={0}.kq
exitAnim=out
animLoops=loops
locX=277000
locY=199000
locZ=13700
dirz=-2.85
noLocX=277000
noLocY=198000
noLocZ=13700
shadowMask=0
script=portal1.cs
groupsActive3D=9
groupsActive3DFar=0
destConnorLocX={1}
destConnorLocY={2}
destConnorLocZ={3}
destConnorDirX=0
destConnorDirY=0
destConnorDirZ=0
destCamLocX=6559
destCamLocY=111531
destCamLocZ=1530
destCamDirX=-0.2
destCamDirY=0
destCamDirZ=-1.42

[loops]
classtype=KQAnimLoopList
nMovement=1
Movement0=stop

[movement0]
loop=Smlrock.kqs Smlrock 0.0 1.0 1 1
"""


def take(name):
    world, place, steps, at, kinds, seconds, turn = films[name]
    folder, reel, log = f'{work}/{name}', f'{work}/{name}-reel', f'{work}/{name}.log'
    shutil.copytree(game, folder)
    defaults.apply(folder)
    shutil.copytree(art, folder, dirs_exist_ok=True)
    os.mkdir(reel)
    with open(folder + '/ourdoor.kq', 'w', newline='\r\n') as f:
        f.write(PORTAL.format(world, *place.split(',')))
    lines = [(1300, 'key 27'), (3500, 'key 13'), (5000, 'key 13'), (26000, 'key 13'), (BEGIN - 500, 'health 30000')]
    t = BEGIN  # a new game, past its first scene, and safe from what waits at the other end
    if world != 'Daventry':
        lines += [(t, 'con loadKQ_ourdoor.kq_ourdoor_277000_199000_13700_0_0_0'), (t + 700, 'enter ourdoor')]
        t += TRAVEL
    lines += (
        [(t + 50, f'con move_Connor_0_{place.replace(",", "_")}')]
        + [(t + int(s.split(' ', 1)[0]), s.split(' ', 1)[1]) for s in steps]
        + [(t + at, f'film ../{name}-reel,{kinds},{seconds},{turn}')]
    )
    with open(f'{work}/{name}.txt', 'w') as f:
        f.writelines(f'{a} {b}\n' for a, b in sorted(lines, key=lambda l: l[0]))
    env = dict(
        os.environ,
        KQ_INPUT=f'{work}/{name}.txt',
        KQ_HIDDEN='1',
        KQ_WINDOWED='1920x1080',
        KQ_DISMISS='1',
        SDL_MAC_BACKGROUND_APP='1',
        SDL_AUDIO_DRIVER='dummy',
    )
    with open(log, 'w') as f:
        p = subprocess.Popen([program, folder], env=env, stderr=f, stdout=f)
        late = time.time() + (t + at) / 1000 + 60
        while 'filmed' not in open(log, errors='replace').read():
            time.sleep(0.5)
            assert p.poll() is None and time.time() < late, f'{name}: no film, see {log}'
        p.kill()
        p.wait()
    parts = kinds.split('+')
    n = len(parts)
    w, h = (1280, 720) if name == 'eyes' else (640, 360) if n > 2 else (960, 540)
    x = 0.5  # the end fades into the beginning
    one = ''.join(
        f'[{i}:v]scale={w}:{h}:flags=bilinear:force_original_aspect_ratio=decrease,pad={w}:{h}:(ow-iw)/2:(oh-ih)/2,setsar=1[p{i}];'
        for i in range(n)
    )
    stack = ''.join(f'[p{i}]' for i in range(n)) + (f'vstack={n}' if n > 1 else 'null')
    subprocess.run(
        [
            'ffmpeg',
            '-v',
            'error',
            '-y',
            *(a for k in parts for a in ('-i', f'{reel}/{k}.mkv')),
            '-filter_complex',
            f'{one}{stack},split[a][b];[a]trim=0:{seconds - x},setpts=PTS-STARTPTS[a];[b]trim={seconds - x}:{seconds},setpts=PTS-STARTPTS,format=yuva444p,fade=out:st=0:d={x}:alpha=1[b];[a][b]overlay=eof_action=pass,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p',
            '-c:v',
            'libx264',
            '-crf',
            '19',
            '-preset',
            'slow',
            '-color_primaries',
            'bt709',
            '-color_trc',
            'bt709',
            '-colorspace',
            'bt709',
            '-an',
            f'{out}/{name}.mp4',
        ],
        check=True,
    )
    shutil.rmtree(folder)
    shutil.rmtree(reel)
    print('  ', name, flush=True)


names = sys.argv[5:] or list(films)
if not sys.argv[5:]:
    shutil.rmtree(out, ignore_errors=True)
os.makedirs(out, exist_ok=True)
with ThreadPoolExecutor(2) as pool:
    list(pool.map(take, names))
shutil.rmtree(work)
print(out, '-', len(names), 'films')
