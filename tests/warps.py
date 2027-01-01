"""Takes Connor through every door between two worlds, unseen and silent: opens it as the game's own scripts do, answers the question
with Enter, and then he must be able to walk. Usage: warps.py PROGRAM FOLDER (about three minutes; the player's saves are never touched)"""

import os
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../tools'))
program, out = map(os.path.abspath, sys.argv[1:3])
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
DOOR = re.search(r'PORTAL = """(.*?)"""', open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../tools/previews.py')).read(), re.S)[1]
TOURS = {  # where it starts, then door and world behind it; between them all 19
    'coast': ('Daventry', 'portal1 CastleD, portal2 Daventry, davgate4 DeadCity, portaa10 Swamp, skport4 Gnome, poolport Swamp, skport3 DeadCity, portal Daventry'),
    'ice': ('IceWorld', 'teleport Barren, portal6 IceWorld, portal2 Snowexit, portal3 IceWorld, portal2 Snowexit, portal4 temple1'),
    'temple': ('temple1', 'portal temple2, portal2 temple3, portal2 temple4, portal temple3, portal temple2, portal temple1'),
}
KEYS = [22, 4, 7, 26]  # S A D W


def tour(name):
    start, doors = TOURS[name]
    home = os.path.join(out, name)
    near = os.path.dirname(program)
    shutil.copytree(next(g for g in (near + '/../Resources/game', near + '/game') if os.path.exists(g)), home)
    with open(home + '/ourdoor.kq', 'w', newline='\r\n') as f:  # a door of our own, to begin elsewhere; the game lists its folder only once
        f.write(DOOR.format(start, *{'IceWorld': (318833, 298414, 6150), 'temple1': (108537, 58535, 6049)}.get(start, (0, 0, 0))))
    script = os.path.join(out, name + '.txt')
    todo = open(script, 'w', buffering=1)
    env = dict(os.environ, KQ_INPUT=script, KQ_HOME=home, KQ_HIDDEN='1', KQ_WINDOWED='960x540', KQ_WATCH='1', SDL_AUDIO_DRIVER='dummy', SDL_MAC_BACKGROUND_APP='1')
    report = os.path.join(home, 'log.txt')
    game = subprocess.Popen([program], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def do(*lines):
        for l in lines:
            todo.write(f'0 {l}\n')

    def log():
        return open(report, encoding='latin1').read() if os.path.exists(report) else ''

    def wait(what, since, seconds, again=None):
        """until the game reports it; AGAIN: what to press every second meanwhile"""
        end = time.time() + seconds
        while time.time() < end and game.poll() is None:
            if m := re.search(what, log()[since:], re.I):
                return since + m.end()
            if again:
                do(again)
            time.sleep(1 if again else 0.2)
        return 0

    def walks(seconds=50):
        """past what is said or shown on arrival, can he take a step? A small one, or he walks back through the door"""
        end = time.time() + seconds
        while time.time() < end and game.poll() is None:
            for k in KEYS:
                at = len(log())
                do(f'ev kdown {k}')
                time.sleep(0.3)
                do(f'ev kup {k}')
                time.sleep(0.7)
                if re.search(r'hands_off 0 .*anim (Run|Walk|stoprun|stopwalk|back)', log()[at:], re.I):
                    return True
            do('key 13')
        return False

    wrong = []
    try:
        time.sleep(1.5)
        do('key 27')
        time.sleep(2.5)
        do('key 13')
        if not wait(r'AT \d+ \d+ \d+ health', 0, 60, 'key 13') or not walks():
            return ['a new game does not begin']
        if start != 'Daventry':
            do('key 13')  # a message box may still hold the world
            time.sleep(1)
            do('con loadKQ_ourdoor.kq_ourdoor_277000_199000_13700_0_0_0')
            time.sleep(1.5)
            doors = f'ourdoor {start}, ' + doors
        here = 'Daventry'
        for door, there in (d.split() for d in doors.split(', ')):
            at = len(log())
            if door == 'skport4':  # the whirlpool is there only after the snail's part of the story
                do('con loadKQ_swpgate5.kq')
                time.sleep(1.5)
            do('health 30000', 'enter ourdoor' if door == 'ourdoor' else f'con KQMonster::setState_Connor_Portal_{door}')
            arrived = wait(r'set KQWorld::objectPalette.*[\s\S]*?CAUGHT UP', at, 40, 'key 13')
            came = f'{there} ' if re.search(rf'(Loading|world) {there}\b', log()[at:], re.I) else ''
            well = arrived and came and walks()
            print(f'{name}: {here} -> {there} by {door}: ' + ('well' if well else 'the game is gone' if game.poll() is not None else 'he stands still' if arrived else 'not there'), flush=True)
            if not well:
                wrong.append(f'{here} -> {there}')
                if not arrived or game.poll() is not None:
                    break
            here = there
    finally:
        do('quit')
        time.sleep(1)
        game.kill()
        for f in os.listdir(home):
            if f == 'log.txt' or f.startswith('crash'):
                shutil.copy(os.path.join(home, f), os.path.join(out, f'{name} {f}'))
    return wrong


with ThreadPoolExecutor(2) as pool:
    wrong = [w for l in pool.map(tour, sys.argv[3:] or TOURS) for w in l]
print('every door leads on' if not wrong else f'trouble: {wrong}')
sys.exit(bool(wrong))
