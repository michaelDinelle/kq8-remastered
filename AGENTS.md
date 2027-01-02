# For agents

This project turns the player's own copy of King's Quest: Mask of Eternity (1998) into a native app. Nothing of the game is, or may ever be, in the repository.

## Someone hands you the game

They have GOG's installer (`setup_kings_quest8_….exe`) or a folder with the installed game.

```bash
./remaster "/path/to/the/installer.exe"             # for this computer; about five minutes, mostly unattended
./remaster "/path/to/the/installer.exe" --for ipad  # needs a Mac with Xcode and an Apple Account in it
./remaster --check                                  # then: the finished game plays itself, unseen and silent, for a minute
```

On Windows it is `python remaster.py` with the same words. Without a path it looks in this folder, its parent, Downloads and Desktop.

- If a tool is missing it stops and prints how to install it. Ask before you install anything.
- It accepts only the program GOG sells and says so if it is another one. Do not work around that: every address in `src` belongs to that version.
- The result is `King's Quest 8.app` or the folder `King's Quest 8`. Open it once to see that it starts, look at the pictures in `build/check`, and tell them where it is.
- For an iPad, the last lines printed say how to install it. Ask first, and never while they are playing: it closes the game. Installing again keeps saved games only if the identifier is the same; `build/ipad.id` remembers it.
- They have no copy? Point them to [GOG](https://www.gog.com/en/game/kings_quest_7_8). Never look for one elsewhere.

## Someone wants a change

Read [docs/how-it-works.md](docs/how-it-works.md), then the file it names. Then:

- `./remaster` again rebuilds only what changed. `build/check` has pictures of the last test: look at them.
- Test on copies, with `KQ_HOME` set. The player's saved games lie in `~/Library/Application Support/King's Quest 8` or `%APPDATA%\King's Quest 8`; never touch them.
- Start at most two games at a time, always with `KQ_HIDDEN=1` and `SDL_AUDIO_DRIVER=dummy`.
- "It crashed": read the newest `crash …txt` next to the saved games.
- Keep the original's puzzles, distances and pace. If a change makes the game easier, ask.
- What a key or a finger does is decided once, in `src/remaster/modern.cpp`, for every system. Keep it so.
- `clang-format` for C++ (`.clang-format`), `ruff` for Python (`ruff.toml`).

## Someone wants this for another game

Use the [remaster-anything](https://github.com/michaelDinelle/remaster-anything) skill. It names this project as its example.
