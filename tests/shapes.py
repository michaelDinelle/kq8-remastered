"""Plays on screens of many shapes, hidden and silent, and checks that no button for fingers is cut off, under a notch, on a bar of the game
or on another button. Usage: shapes.py PROGRAM GAMEFOLDER PICTURES. The folder needs a saved game: build/check/home has one after "remaster --check"."""

import math, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

program, game, out = map(os.path.abspath, sys.argv[1:4])
os.makedirs(out, exist_ok=True)
PHONE, PAD = '62,0,62,21', '0,24,0,20'  # left, top, right, bottom: what notches, round corners and the home bar cover
SHAPES = {
    '667x375': '0,0,0,0',
    '844x390': '47,0,47,21',
    '874x402': PHONE,
    '956x440': PHONE,
    '1000x500': '0,0,0,0',
    **{s: PAD for s in ('1133x744', '1210x834', '1376x1032', '744x1133', '834x1210', '1032x1376', '600x834')},
}


def play(shape):
    home = f'{out}/{shape}.game'
    shutil.rmtree(home, ignore_errors=True)
    shutil.copytree(game, home)
    shot = f'shot {out}/{shape}'
    steps = [
        (1300, 'key 27'),
        (3000, 'key 40'),
        (3600, 'key 13'),
        (4600, 'key 13'),
        (12500, 'button 0'),
        (14000, shot + '-box.bmp'),
        (14100, 'key 13'),
        (14500, 'con give_MagicMap_1'),
        (14600, 'button 5'),
        (15900, 'hud bag'),
        (16000, shot + '-bag.bmp'),
        (16100, 'button 5'),
        (16200, 'key 77'),
        (17600, 'hud map'),
        (17700, shot + '-map.bmp'),
        (17800, 'key 77'),
        (18000, 'button 4'),
        (20000, shot + '-menu.bmp'),
        (20100, 'quit x'),
    ]
    open(home + '.txt', 'w').write(''.join(f'{t} {s}\n' for t, s in steps))
    env = dict(
        os.environ,
        KQ_INPUT=home + '.txt',
        KQ_HIDDEN='1',
        KQ_WINDOWED=shape,
        KQ_SAFE=SHAPES[shape],
        SDL_MAC_BACKGROUND_APP='1',
        SDL_AUDIO_DRIVER='dummy',
    )
    try:
        log = subprocess.run([program, home], env=env, stderr=subprocess.PIPE, stdout=subprocess.DEVNULL, timeout=60).stderr.decode(
            errors='replace'
        )
    except subprocess.TimeoutExpired as e:
        log = (e.stderr or b'').decode(errors='replace')
    shutil.rmtree(home, ignore_errors=True)
    os.remove(home + '.txt')
    wrong = [] if log.count('HUD ') == 2 and 'crash:' not in log else ['did not get through']
    for what, numbers, places in re.findall(r'HUD (\S+) (.*?picture \S+ \S+) (.*)', log):
        w, h, x0, y0, x1, y1, low, high, left, right, top, bottom = map(float, re.findall(r'-?\d+', numbers))
        spots = [tuple(map(float, p.split(','))) for p in places.split()]
        for i, (x, y, r) in enumerate(spots):
            if x - r < x0 - 1 or x + r > x1 + 1 or y - r < y0 - 1 or y + r > y1 + 1:
                wrong.append(f'{what}: {i} is cut off')
            if (
                x + r > left
                and x - r < right
                and ((low < bottom - 1 and y + r > low and y - r < bottom) or (high > top + 1 and y - r < high and y + r > top))
            ):
                wrong.append(f'{what}: {i} lies on a bar')
            wrong += [f'{what}: {i} touches {j}' for j in range(i) if math.dist(spots[j][:2], (x, y)) < r + spots[j][2]]
    print(shape, wrong or 'ok', flush=True)
    return bool(wrong)


with ThreadPoolExecutor(2) as pool:
    sys.exit(any(pool.map(play, SHAPES)))
