#!/usr/bin/env python3
"""King's Quest: Mask of Eternity, remastered from your own copy.

  ./remaster                              finds GOG's installer in this folder or in Downloads
  ./remaster setup_kings_quest8_….exe     or say where it is (a folder with the installed game will do as well)
  ./remaster --for ipad                   mac, ipad, simulator (of an iPad) or windows; this computer if left out
  ./remaster --check                      afterwards, let the finished game play itself for a minute

Nothing of the game comes with this project, and nothing leaves your computer: everything is made here, from the files you bring.
"""

import argparse
import hashlib
import os
import platform
import plistlib
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / 'build'
GAME, GEN, ART, FILMS, PREVIEWS = (BUILD / d for d in ('game', 'translated', 'art', 'films', 'previews'))
NAME = "King's Quest 8"
MASK = '6114236b0990655476f0af974cc4cff713a427397c3aa98e50dd0744c2f5965d'  # the program in GOG's version, whichever installer it came in
HOST = {'Darwin': 'mac', 'Windows': 'windows'}.get(platform.system(), platform.system())
WIN = HOST == 'windows'
STORE = 'https://www.gog.com/en/game/kings_quest_7_8'
PARTS = 24  # recomp.py writes the game in so many files


def stop(*lines):
    sys.exit('\n' + '\n'.join(lines) + '\n')


def run(*a, **k):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, errors='replace', **k)
    if r.returncode:
        stop(f'This step failed: {" ".join(str(x) for x in a)[:300]}', (r.stdout + r.stderr)[-3000:])
    return r.stdout


class step:
    """One line on the screen for each step, with the time it took."""

    def __init__(self, what):
        print(f'  {what} …', end='', flush=True)
        self.t = time.time()

    def __enter__(self):
        return self

    def __exit__(self, kind, *_):
        print(f' {"failed" if kind else "done"} ({time.time() - self.t:.0f} s)', flush=True)


# --- tools ---
HOW = {
    'mac': {'innoextract': 'brew install innoextract', 'ffmpeg': 'brew install ffmpeg', 'clang++': 'xcode-select --install'},
    'windows': {'innoextract': 'winget install dscharrer.innoextract', 'ffmpeg': 'winget install Gyan.FFmpeg'},
}.get(HOST, {})


def need(*tools):
    missing = [t for t in tools if not shutil.which(t)]
    if not missing:
        return
    lines = [f'  {HOW.get(t, "install " + t)}' for t in missing]
    if HOST == 'mac' and any('brew' in x for x in lines) and not shutil.which('brew'):
        lines.insert(0, '  Homebrew first: https://brew.sh')
    if sys.stdin.isatty() and all(x.startswith('  brew') or x.startswith('  winget') for x in lines):
        print('These free tools are needed:', *lines, sep='\n')
        if input('Install them now? [Y/n] ').strip().lower() in ('', 'y', 'yes'):
            for x in lines:
                subprocess.run(x.split(), check=True)
            if all(shutil.which(t) for t in tools):
                return
            stop('Installed. Please close this window and start again, so that they are found.')
    stop('Some free tools are missing. Install them like this, then start again:', *lines)


def python(*extra):
    """A Python of our own with what the scripts need, so that nothing on the computer changes."""
    exe = BUILD / 'venv' / ('Scripts/python.exe' if WIN else 'bin/python')
    if not exe.exists():
        run(sys.executable, '-m', 'venv', BUILD / 'venv')
    want = ['capstone', 'pefile', 'pillow', 'numpy', *extra]
    have = {x.split('==')[0].lower() for x in run(exe, '-m', 'pip', 'list', '--format=freeze', '--disable-pip-version-check').split()}
    if missing := [p for p in want if p not in have]:
        with step(f'Getting {", ".join(missing)}'):
            run(exe, '-m', 'pip', 'install', '-q', '--disable-pip-version-check', *missing)
    return exe


# --- your copy ---
def find_copy():
    places = [ROOT, ROOT.parent, Path.home() / 'Downloads', Path.home() / 'Desktop']
    found = [f for p in places if p.is_dir() for f in sorted(p.glob('setup_king*quest*8*.exe'))]
    if not found:
        stop(
            "GOG's installer of King's Quest 8 is not here.",
            f'  1. Get the game: {STORE}',
            '  2. In your GOG library, download its offline backup installer.',
            '  3. Put it in this folder and start again, or drag it onto the command.',
        )
    return found[-1]


DROP = (
    '__support',
    'webcache.zip',
    'nglide*',
    '3dfx*',
    'glide*.dll',
    'goggame*',
    'gameuxinstallhelper.dll',
    'msvcrt.dll',
    'ha312w32.dll',
    'sh34w32.*',
    'unins*',
    'save',
    'launch*.lnk',
    '*.log',
)


def unpack(copy):
    mark = BUILD / 'game.from'
    if mark.exists() and mark.read_text(encoding='utf-8') == str(copy) and (GAME / 'Mask.exe').exists():
        return
    tmp = BUILD / 'unpacking'
    for d in (tmp, GAME):
        shutil.rmtree(d, ignore_errors=True)
    if copy.is_dir():
        here = next((d for d in (copy, copy / 'app') if (d / 'Mask.exe').exists()), None) or stop(f'There is no Mask.exe in {copy}.')
        with step('Copying your game'):
            shutil.copytree(here, tmp / 'app')
    else:
        need('innoextract')
        with step('Unpacking your copy'):
            tmp.mkdir(parents=True)
            run('innoextract', '-g', '-s', '-I', 'app', '-d', tmp, copy)
    got = hashlib.sha256((tmp / 'app' / 'Mask.exe').read_bytes()).hexdigest() if (tmp / 'app' / 'Mask.exe').exists() else 'none'
    if got != MASK:
        stop(
            'This is another version of the game than the one on GOG, and only that one is understood so far.',
            f'  Mask.exe: {got}',
            f'  needed:   {MASK}',
        )
    for f in (tmp / 'app').iterdir():
        if any(f.match(p, case_sensitive=False) if sys.version_info >= (3, 12) else Path(f.name.lower()).match(p) for p in DROP):
            shutil.rmtree(f) if f.is_dir() else f.unlink()
    (tmp / 'app').rename(GAME)
    shutil.rmtree(tmp)
    mark.write_text(str(copy), encoding='utf-8')


# --- from the program to something this computer runs ---
def newer(target, *sources):
    """Is target up to date?"""
    return target.exists() and all(s.stat().st_mtime <= target.stat().st_mtime for s in sources)


def translate(py):
    done, script = GEN / 'tables.cpp', ROOT / 'tools' / 'recomp.py'
    if newer(done, script, GAME / 'Mask.exe'):
        return
    with step('Translating the program into C++'):
        GEN.mkdir(parents=True, exist_ok=True)
        run(py, script, GAME / 'Mask.exe', GEN)


SAME = ['-std=gnu++20', '-O2', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off', '-w', f'-I{ROOT}/lib/include', f'-I{ROOT}/src/runtime', f'-I{ROOT}/src/remaster']  # fmt: skip
MACOS, IOS = '11.0', '16.0'


def zig(py):
    return ['zig', 'c++'] if shutil.which('zig') else [py, '-m', 'ziglang', 'c++']


def compile_all(to, cc, flags, apple):
    """Every source to an object file; only what changed since the last time."""
    to.mkdir(parents=True, exist_ok=True)
    headers = [*ROOT.glob('src/*/*.h'), ROOT / 'remaster.py']
    sources = [f for f in ROOT.glob('src/*/*') if f.suffix == '.cpp' or (apple and f.suffix == '.mm')]
    jobs, objects = [], []
    for f in sorted([*sources, *GEN.glob('*.cpp')], key=lambda f: -f.stat().st_size):
        o = to / (f.name + '.o')
        objects.append(o)
        depends = [GEN / f.name, ROOT / 'src/runtime/cpu.h', ROOT / 'src/runtime/platform.h'] if f.parent == GEN else [f, *headers]
        if not newer(o, *depends):
            more = ['-fobjc-arc'] if f.suffix == '.mm' else ['-fno-exceptions'] if f.parent == GEN else []
            jobs.append([*cc, *SAME, *flags, *more, '-c', f, '-o', o])
    if jobs:
        with step(f'Compiling {len(jobs)} files'), ThreadPoolExecutor(os.cpu_count()) as pool:
            list(pool.map(lambda j: run(*j), jobs))
    return objects


def build_mac(archs):
    need('clang++')
    sdl = BUILD / 'mac/SDL3.framework'  # a copy, because macOS does not let a program load what came with a downloaded ZIP
    if not sdl.exists():
        shutil.copytree(ROOT / 'lib/mac/SDL3.framework', sdl, symlinks=True)
    thin = []
    for a in archs:
        flags = [
            '-arch',
            a,
            f'-mmacosx-version-min={MACOS}',
            '-DGL_SILENCE_DEPRECATION',
            '-mcpu=apple-m1' if a == 'arm64' else '-march=x86-64-v2',
        ]
        objects = compile_all(BUILD / 'mac' / a, ['clang++'], flags, True)
        exe = BUILD / 'mac' / a / 'kq8'
        if not newer(exe, *objects, ROOT / 'lib/blood/mac.a'):
            system = [x for f in ('OpenGL', 'AppKit', 'AVFoundation', 'CoreMedia', 'CoreVideo') for x in ('-framework', f)] + ['-lcompression']
            run(
                'clang++',
                *flags[:3],
                '-o',
                exe,
                *objects,
                *([ROOT / 'lib/blood/mac.a', '-Wl,-w'] if a == 'arm64' else []),  # made for a newer macOS than ours, but pack.cpp fills the gap
                f'-F{BUILD}/mac',
                '-framework',
                'SDL3',
                *system,
                '-Wl,-rpath,@executable_path/../Frameworks',
                f'-Wl,-rpath,{BUILD}/mac',
            )
        thin.append(exe)
    exe = BUILD / 'mac' / 'kq8'
    run('lipo', '-create', *thin, '-output', exe)
    return exe


def build_ipad(sim):
    need('xcrun')
    sdk = run('xcrun', '--sdk', 'iphonesimulator' if sim else 'iphoneos', '--show-sdk-path').strip()
    flags = [
        '-target',
        f'arm64-apple-ios{IOS}' + ('-simulator' if sim else ''),
        '-isysroot',
        sdk,
        '-mcpu=apple-a12',
        '-DGLES_SILENCE_DEPRECATION',
    ]
    objects = compile_all(BUILD / 'ipad' / ('simulator' if sim else 'objects'), ['clang++'], flags, True)
    lib = BUILD / 'ipad' / 'libkq8.a'
    lib.unlink(missing_ok=True)
    run('libtool', '-static', '-no_warning_for_no_symbols', '-o', lib, *objects, ROOT / 'lib/blood' / ('simulator.a' if sim else 'ios.a'))


def build_windows(py):
    out = BUILD / 'windows'
    target = ['-target', 'x86_64-windows-gnu']
    objects = compile_all(out / 'objects', zig(py), [*target, '-march=x86_64_v2', '-D_FILE_OFFSET_BITS=64'], False)
    exe = out / 'kq8.exe'
    looks = out / 'looks.res'
    if not newer(exe, *objects):
        shutil.copy(ART / 'icon.ico', out)
        shutil.copy(ROOT / 'platform/windows/app.manifest', out)
        shutil.copy(ROOT / 'platform/windows/looks.rc', out)
        run(*zig(py)[:-1], 'rc', '/fo', looks, out / 'looks.rc', cwd=out)
        libs = ['opengl32', 'mfplat', 'mfreadwrite', 'mfuuid', 'ole32', 'shlwapi']
        run(
            *zig(py),
            *target,
            '-o',
            exe,
            *objects,
            looks,
            ROOT / 'lib/windows/libSDL3.dll.a',
            *(f'-l{x}' for x in libs),
            '-Wl,--subsystem,windows',
        )
        shutil.copy(ROOT / 'lib/windows/SDL3.dll', out)
    return exe


# --- pictures and films ---
def draw(py):
    if newer(ART / 'done', *ROOT.glob('tools/*.py'), *ROOT.glob('art/*'), GAME / 'Mask.exe'):
        return
    with step('Drawing the new pictures'):
        shutil.rmtree(ART, ignore_errors=True)
        run(py, ROOT / 'tools/icon.py', GAME, ART)
        run(py, ROOT / 'tools/butterfly.py', GAME, ART / 'game')
        # the buttons for fingers: size, how many, then pictures whose colours are already multiplied by how solid they are
        code = "import struct,sys;from PIL import Image;s=Image.open(sys.argv[1]);z=s.height;n=s.width//z;open(sys.argv[2],'wb').write(struct.pack('<II',z,n)+b''.join(s.crop((i*z,0,i*z+z,z)).convert('RGBa').tobytes() for i in range(n)))"
        run(py, '-c', code, ROOT / 'art/buttons.png', ART / 'game/GAME/8Gui/buttons.rgba')
        (ART / 'done').touch()


def convert_films(py, system):
    if newer(FILMS / system / 'done', ROOT / 'tools/films.py'):
        return
    need('ffmpeg')
    with step('Converting the three films'):
        run(py, ROOT / 'tools/films.py', GAME, FILMS / system, system)
        (FILMS / system / 'done').touch()


def film_previews(py, program):
    if newer(PREVIEWS / 'done', ROOT / 'tools/previews.py'):
        return
    need('ffmpeg')
    with step('Letting the game film its own previews for the options (about four minutes)'):
        run(py, ROOT / 'tools/previews.py', program(), GAME, ART / 'game', PREVIEWS)
        (PREVIEWS / 'done').touch()


# --- the finished app ---
def fill(to, py, packed=True, system='apple'):
    """What every app holds: the archives of the worlds, which are only read; the rest of the game, copied out at the first start; and what was made here."""
    clone = ['cp', '-cR'] if HOST == 'mac' else None
    for a, b in ((GAME, 'game'), (ART / 'game', 'art'), (FILMS / system, 'films'), (PREVIEWS, 'previews')):
        shutil.rmtree(to / b, ignore_errors=True)
        run(*clone, a, to / b) if clone else shutil.copytree(a, to / b)
        (to / b / 'done').unlink(missing_ok=True)
    shutil.rmtree(to / 'data', ignore_errors=True)
    (to / 'game' / 'data').rename(to / 'data')
    run(py, '-c', 'import sys; sys.path.insert(0, sys.argv[1]); import defaults; defaults.apply(sys.argv[2])', ROOT / 'tools', to / 'game')
    for f in (to / 'game').glob('W32*.dll'):  # the films in their old form: they are in 'films' now
        f.unlink()
    if packed:  # less than half as large, and the same to the bit: see blood/small
        small = shutil.copy(ROOT / 'lib/blood/small', BUILD)  # a copy, because macOS does not let a program run that came with a downloaded ZIP
        run(small, to / 'game', to / 'data')


def pack_mac(py, exe, archs):
    app, new = ROOT / f'{NAME}.app', BUILD / 'mac' / 'new.app'
    with step(f'Putting together {app.name}'):
        shutil.rmtree(new, ignore_errors=True)
        for d in ('MacOS', 'Frameworks', 'Resources'):
            (new / 'Contents' / d).mkdir(parents=True)
        info = plistlib.loads((ROOT / 'platform/mac/Info.plist').read_bytes()) | {'LSMinimumSystemVersion': MACOS}
        (new / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
        shutil.copy(exe, new / 'Contents/MacOS/kq8')
        run('install_name_tool', '-delete_rpath', f'{BUILD}/mac', new / 'Contents/MacOS/kq8')
        shutil.copytree(BUILD / 'mac/SDL3.framework', new / 'Contents/Frameworks/SDL3.framework', symlinks=True)
        lib = new / 'Contents/Frameworks/SDL3.framework/Versions/A/SDL3'  # only for the processors the program itself is for
        want, has = (run('lipo', '-archs', x).split() for x in (exe, lib))
        if set(want) < set(has):
            run('lipo', lib, *(y for a in want for y in ('-extract', a)), '-output', lib)
        shutil.copy(ART / 'icon.icns', new / 'Contents/Resources')
        fill(new / 'Contents/Resources', py, archs == ['arm64'])  # Blood does not know Intel Macs
        for part in ('Contents/Frameworks/SDL3.framework', ''):
            run('codesign', '-s', '-', '-f', new / part)
        run('codesign', '--verify', '--deep', '--strict', new)
        shutil.rmtree(app, ignore_errors=True)
        new.rename(app)
    return app


def pack_windows(py, exe):
    out, new = ROOT / NAME, BUILD / 'windows' / 'new'
    with step(f'Putting together the folder {out.name}'):
        shutil.rmtree(new, ignore_errors=True)
        new.mkdir(parents=True)
        shutil.copy(exe, new / f'{NAME}.exe')
        shutil.copy(ROOT / 'lib/windows/SDL3.dll', new)
        fill(new, py, False, 'windows')
        shutil.rmtree(out, ignore_errors=True)
        new.rename(out)
    return out / f'{NAME}.exe'


def pack_ipad(py, bundle, sim):
    work = BUILD / 'ipad'
    team = ''
    if not sim:
        known = subprocess.run(
            ['defaults', 'read', 'com.apple.dt.Xcode', 'IDEProvisioningTeamByIdentifier'], capture_output=True, text=True
        ).stdout
        team = next((x.split('=')[1].strip(' ;"') for x in known.splitlines() if 'teamID' in x), '')
        if not team:
            stop(
                'Xcode does not know you yet.',
                '  Open Xcode, Settings, Accounts, and add your Apple Account (a free one will do), then start again.',
            )
    remembered = BUILD / 'ipad.id'
    bundle = bundle or (remembered.read_text() if remembered.exists() else f'local.{team.lower() or "simulator"}.kq8')
    if not sim:
        remembered.write_text(bundle)  # the same next time, or it would be another app with other saved games
    icons = work / 'Assets.xcassets/AppIcon.appiconset'
    icons.mkdir(parents=True, exist_ok=True)
    shutil.copy(ART / 'icon.png', icons)
    (icons / 'Contents.json').write_text(
        '{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}'
    )
    (work / 'you.xcconfig').write_text(f'DEVELOPMENT_TEAM = {team}\nPRODUCT_BUNDLE_IDENTIFIER = {bundle}\n')
    (work / 'resources').mkdir(exist_ok=True)
    kind = (
        ['-destination', 'generic/platform=iOS Simulator', 'ARCHS=arm64', 'CODE_SIGNING_ALLOWED=NO']
        if sim
        else ['-destination', 'generic/platform=iOS', '-allowProvisioningUpdates']
    )
    with step('Putting together the iPad app' + ('' if sim else ' and signing it')):
        fill(work / 'resources', py)
        run(
            'xcodebuild',
            '-quiet',
            '-project',
            ROOT / 'platform/ios/KQ8.xcodeproj',
            '-scheme',
            'KQ8',
            '-configuration',
            'Release',
            '-derivedDataPath',
            work / 'xcode',
            *kind,
            'build',
        )
    return work / f'xcode/Build/Products/Release-iphone{"simulator" if sim else "os"}/KQ8.app'


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('copy', nargs='?', type=Path, help="GOG's installer, or a folder with the installed game")
    a.add_argument('--for', dest='target', choices=('mac', 'ipad', 'simulator', 'windows'), default=HOST)
    a.add_argument('--universal', action='store_true', help='mac: for Apple silicon and Intel in one app')
    a.add_argument('--id', help='ipad: the bundle identifier to sign with')
    a.add_argument('--check', action='store_true', help='let the finished game play itself, unseen, and look for trouble')
    o = a.parse_args()
    if o.target not in ('mac', 'ipad', 'simulator', 'windows') or (HOST != 'mac' and o.target != 'windows'):
        stop(f'{o.target} apps can only be made on {"a Mac" if o.target != "windows" else "a Mac or on Windows"}.')
    if sys.version_info < (3, 9):
        stop('Python 3.9 or newer is needed.')
    start = time.time()
    BUILD.mkdir(exist_ok=True)
    copy = (o.copy or find_copy()).expanduser().resolve()
    if not copy.exists():
        stop(f'{copy} does not exist.')
    print(
        f"\nKing's Quest: Mask of Eternity, for {dict(mac='Mac', windows='Windows', ipad='iPad', simulator='the iPad simulator')[o.target]}, from {copy.name}\n"
    )
    py = python(*(['ziglang'] if o.target == 'windows' and not shutil.which('zig') else []))
    unpack(copy)
    translate(py)
    draw(py)
    convert_films(py, 'windows' if o.target == 'windows' else 'apple')
    archs = ['arm64', 'x86_64'] if o.universal else [platform.machine()]
    here = (lambda: build_mac(archs)) if HOST == 'mac' else (lambda: build_windows(py))
    if o.target == 'mac':
        exe = build_mac(archs)
        film_previews(py, lambda: exe)
        made = pack_mac(py, exe, archs)
    elif o.target == 'windows':
        exe = build_windows(py)
        film_previews(py, here)
        made = pack_windows(py, exe)
    else:
        sim = o.target == 'simulator'
        build_ipad(sim)
        film_previews(py, here)
        made = pack_ipad(py, o.id, sim)
    if o.check and o.target == HOST:
        with step('Letting it play for a minute'):
            run(py, ROOT / 'tests/play.py', made / 'Contents/MacOS/kq8' if HOST == 'mac' else made, BUILD / 'check')
    print(f'\nDone in {(time.time() - start) / 60:.1f} minutes:\n  {made}')
    if o.target == 'ipad':
        print(f'\nConnect your iPad and put it there:\n  xcrun devicectl device install app --device "NAME OF YOUR IPAD" "{made}"')
    print("\nIt holds the game's own files, so it is for you alone: please do not share it.\n")


if __name__ == '__main__':
    main()
