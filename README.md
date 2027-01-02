<p align="center">
  <img src="art/butterfly.png" width="72" alt="">
</p>
<h1 align="center">King's Quest: Mask of Eternity, remastered</h1>
<p align="center">
  The game of 1998, native on <b>Mac, iPad and Windows</b>.<br>
  True widescreen, smooth motion, modern controls, touch. No emulator.
</p>

<p align="center">
  <a href="https://www.gog.com/en/game/kings_quest_7_8"><img src="media/badges/gog.svg" alt="Get the game on GOG"></a>
</p>
<p align="center">
  <a href="LICENSE"><img src="media/badges/license.svg" alt="MIT license"></a>
  <a href="https://x.com/michaeldinelle"><img src="media/badges/x.svg" alt="Follow @michaeldinelle on X"></a>
  <a href="https://ko-fi.com/michaeldinelle"><img src="media/badges/kofi.svg" alt="Support on Ko-fi"></a>
</p>

<p align="center"><img src="media/then-and-now.webp" width="860" alt="The same moment by the lake, side by side. 1998: 4:3, 15 steps a second. Now: widescreen and smooth. Beside Connor, a cursed beast turns into a white unicorn."></p>

**No part of the game is in here.** You bring your own copy, and your computer makes the rest from it.

## Make it yours

1. Buy [King's Quest 7+8 on GOG](https://www.gog.com/en/game/kings_quest_7_8) and download the *offline backup installer* of King's Quest 8.
2. Here: green *Code* button, *Download ZIP*, unpack it.
3. Hand it the installer:

| On a Mac | On Windows |
|---|---|
| Put the installer into the project's folder. Open Terminal, drag the file `remaster` into it and press Enter. | Install [Python](https://www.python.org/downloads/), then drop the installer onto `remaster.cmd`. |

That's all: about five minutes, longer on an older computer. If a free tool is missing, it offers to install it.

- **With an agent:** open the folder in [Claude Code](https://claude.com/claude-code) or another one, give it the installer and say *"make this for me"*.
- **For iPad and iPhone:** `./remaster --for ipad`, on a Mac with Xcode and your Apple Account. With a free account, repeat it every seven days.

## What is new

| | 1998 | Now |
|---|---|---|
| **Picture** | 640 x 480, 4:3 | Any screen, sharp, with a wider view |
| **Motion** | 15 steps a second | As smooth as your screen |
| **Controls** | Arrow keys, Insert, Delete, End | WASD and mouse look, or touch |
| **Menus** | A square page | Stone and gold, with little films of what each setting does |
| **Scenes** | Boxed in black | Full screen, and you can skip them |

Puzzles, jumps and damage are Sierra's. Three things are kinder: weapons reach about a third further, hands half as far again, and Connor no longer staggers when he bumps into a wall. Miss 1998? *Options, Graphics Mode, Original 1998*.

<table>
  <tr><td><img src="media/mac.webp" alt="In a window on a Mac: Connor fights the yeti"></td><td><img src="media/swamp.webp" alt="The witch's castle in the swamp"></td></tr>
  <tr><td><img src="media/ipad.webp" alt="On an iPad: a stick on the left, buttons on the right"></td><td><img src="media/sylph.webp" alt="The Sylph in the Dimension of Death"></td></tr>
  <tr><td><img src="media/gongs.webp" alt="The gongs above the lava, seen through Connor's eyes"></td><td><img src="media/options.webp" alt="The new options, with a live preview"></td></tr>
</table>

<details>
<summary><b>Controls</b></summary>

| | Keyboard and mouse | Fingers |
|---|---|---|
| **Move** | W A S D | Stick on the left |
| **Look** | Mouse, wheel to zoom | Drag anywhere, pinch to zoom |
| **Use, talk, take, attack** | Click | Tap it, or the big button |
| **Jump, backflip** | Space, S + Space | Arrow button, with the stick pulled back |
| **Weapons** | Tab changes them, F draws or puts away | Sword button |
| **Through Connor's eyes** | V | Eye button |
| **Inventory and map** | Hold Q for the pointer | Bag button |
| **Menu** | Esc | Butterfly |

Every key can be changed under *Options, Controls*.
</details>

## Good to know

- **Mac:** macOS 11 or newer. Played on Apple silicon; the Intel version ran on the same Mac, through Rosetta. The first worlds have been played most.
- **iPad, iPhone:** iOS 16 or newer. Played on an iPad, checked on phone-sized screens.
- **Windows:** 10 or newer, 64 bits, OpenGL 4.1. Tried in Wine, **not yet on a real PC**: [tell us how it goes](../../issues).
- **Not tried yet:** Linux and Steam Deck, with the Windows version through Proton.
- **Something broke?** [Open an issue](../../issues) with the report the game keeps next to your saved games.

Curious? [How it works](docs/how-it-works.md). Another game? The [remaster-anything](https://github.com/michaelDinelle/remaster-anything) skill teaches your agent. Made the same way: [Philosopher's Stone](https://github.com/michaelDinelle/hp1-remastered), [Chamber of Secrets](https://github.com/michaelDinelle/hp2-remastered) and [Prisoner of Azkaban](https://github.com/michaelDinelle/hp3-remastered).

## Fair and square

- A free fan project. King's Quest and Mask of Eternity belong to Activision. Neither they, nor Sierra, nor GOG made, support or approved this.
- The finished app contains the game, so **do not pass it on**.
- Our code: [MIT](LICENSE). [Other people's work](THIRD-PARTY.md): under their licenses.
- You hold rights in this and want something changed? [Open an issue](../../issues) and it will be dealt with right away.

Thank you, Sierra, for Daventry.
