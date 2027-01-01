# How it works

```mermaid
flowchart LR
    A[Your GOG installer] --> B[Unpack]
    B -->|Mask.exe| C[tools/recomp.py<br>x86 to C++]
    C --> D[Compiler]
    E[src/runtime<br>what Windows and 3dfx did] --> D
    F[src/remaster<br>camera, motion, menus, touch] --> D
    B -->|pictures| G[tools<br>butterfly, icon]
    B -->|films| H[ffmpeg<br>H.264]
    D --> I[The game]
    I --> J[films its own previews]
    G & H & J --> K[Finished app]
    B -->|worlds, voices, music| K
    I --> K
```

## The parts

| Where | What |
|---|---|
| `remaster.py` | Does all of it in order, and only what has changed since the last time |
| `tools/recomp.py` | Reads the program's 12,000 or so functions and writes each as C++. Lists at its top name the functions that are replaced or listened to |
| `src/runtime` | The parts of Windows, the C library, Glide (3dfx) and DirectSound that the game calls, on top of SDL and OpenGL. What differs between systems is in `platform_*` and `film_*` |
| `src/remaster` | `modern` controls and camera, `smooth` motion, `menu` and `preview` for the options, `touch` for fingers |
| `blood` | What makes the game's files small, and small ones playable, written in [Blood](https://github.com/anomalyco/blood). `lib/blood` has it ready-made; `blood/build.sh` makes it again |
| `platform` | What each system wants around a program |
| `tests` | `play.py` lets the finished game play itself, unseen; `warps.py` walks Connor through every door between two worlds |

## The interesting bits

**Memory.** The game's 4 GB lie in one piece at a fixed place, so an address in the game is an address on your computer plus a constant. The first 64 KB may not be touched: null pointers stop where they happen.

**Doors, saving, a new game.** The game draws its progress bar again after every small file, hundreds of times a second. `draw_all()` in `glide.cpp` lets it do so 30 times a second while it saves or enters a world. And new pixels always go into a new texture (`new_texture()`): in one that the last picture still uses, the whole game would stop until the graphics chip is done with it.

**The start.** Opening a window takes macOS longer than all the rest, and only the main thread may do it. Meanwhile the other cores unpack what every start reads (`first_files` in `main.cpp`) and find out the real sizes of the 6,000 files the game lists (`list_ahead()` in `crt.cpp`).

**Motion.** The world still moves 15 times a second. `smooth.cpp` keeps the last two steps and draws the time between them: where bodies are, how they are turned, and the shape of each one, point by point. So what you see is up to a fifteenth of a second behind; where you look is not.

**Wide.** The game's own lens is set wider. Its bars, boxes and map keep their shape and stay in the middle.

**Clicking.** The game still decides what can be used. `modern.cpp` asks it about several spots around the middle of the screen, nearest first.

**Size.** Nothing is lost: every file in the app is unpacked again and compared while it is packed.

- Voices, effects and music go through `blood/ear`. It listens for how each sound moves, predicts the next of Sierra's sound steps and writes down only the surprise. That takes 40% off files that ordinary packing leaves almost as they were. They stay packed: a sound is unpacked while it plays, and the first second of every sound in a world is ready before you get there.
- Everything else lies in one store, each thing once. The game's own archives now hold tickets for it, and so does the copy of a world that the game makes before you enter.
- `blood/eye` (pictures of 256 colours) and `blood/mouth` (speech that was MPEG already) do the same for the [two](https://github.com/michaelDinelle/hp1-remastered) [Harry Potter](https://github.com/michaelDinelle/hp2-remastered) games. `blood/mind` is the part of them that learns.

On Windows and Intel Macs the files stay as large as they were.

**Previews.** The little films in the options are recorded on your computer by the game you just built, once with a setting and once without.

## Working on it

```bash
./remaster                    # again after every change: only that is rebuilt
./remaster --check            # and let it play itself for a minute
```

The game listens to a few variables, all for tests:

| Variable | |
|---|---|
| `KQ_HOME=folder` | Keep saved games and files there instead of the usual place |
| `KQ_HIDDEN=1` | No window |
| `KQ_INPUT=file` | Play from a file of `milliseconds command` lines; see `script_input()` in `src/runtime/user.cpp` |
| `KQ_WATCH=1` | Say more in the report |
| `KQ_FPS=1` | Note the speed every five seconds |
| `SDL_AUDIO_DRIVER=dummy` | No sound |

The report, `log.txt`, lies next to the saved games: `~/Library/Application Support/King's Quest 8` on a Mac, `%APPDATA%\King's Quest 8` on Windows.
