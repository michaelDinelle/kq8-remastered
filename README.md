<p align="center">
  <img src="art/butterfly.png" width="72" alt="">
</p>
<h1 align="center">King's Quest: Mask of Eternity, remastered</h1>
<p align="center">
  The 1998 game, running natively on <b>Mac, iPad and Windows</b>.<br>
  True widescreen, smooth motion, modern controls. No emulator, no Wine: the original game code, translated for today's processors.
</p>

<p align="center">
  <a href="https://www.gog.com/en/game/kings_quest_7_8"><img src="https://img.shields.io/badge/Get%20the%20game%20on-GOG-86328a?style=for-the-badge&logo=gogdotcom&logoColor=white" alt="Get the game on GOG"></a>
  <a href="../../releases/download/trailer/kq8-trailer-x.mp4"><img src="https://img.shields.io/badge/Watch-the%20trailer-d6a144?style=for-the-badge" alt="Watch the trailer"></a>
</p>
<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-e24d85" alt="MIT license"></a>
  <a href="https://x.com/michaeldinelle"><img src="https://img.shields.io/badge/follow-%40michaeldinelle-000?logo=x" alt="Follow @michaeldinelle on X"></a>
  <a href="https://ko-fi.com/michaeldinelle"><img src="https://img.shields.io/badge/Ko--fi-support-ff5e5b?logo=ko-fi&logoColor=white" alt="Support on Ko-fi"></a>
</p>

<p align="center">
  <a href="../../releases/download/trailer/kq8-trailer-x.mp4"><img src="media/teaser.webp" width="800" alt="Scenes from the remaster: a beast becomes a unicorn, the Lady of the Lake, a fight in the swamp, the yeti, and a goblin fought by touch on an iPad"></a>
</p>

**This project contains no part of the game.** You bring your own copy, and everything is made on your computer from it.

## Make it yours

1. **Get the game.** It is sold on [GOG as King's Quest 7+8](https://www.gog.com/en/game/kings_quest_7_8). In your library there, download the *offline backup installer* of King's Quest 8.
2. **Get this project.** Green *Code* button, *Download ZIP*, unpack it.
3. **Hand it the installer.**

| On a Mac | On Windows |
|---|---|
| Put the installer into the project's folder. Open Terminal, drag the file `remaster` into it and press Enter. | Drop the installer onto `remaster.cmd`. |

About five minutes later (longer on an older computer) the finished game lies in the folder. If a free tool is missing, it tells you which one and offers to install it. On Windows you also need [Python](https://www.python.org/downloads/); on a Mac it asks for Apple's command line tools if they are not there.

### Or let an agent do it

Open the folder in [Claude Code](https://claude.com/claude-code) or another coding agent, drop the installer into the chat and say *"make this for me"*. [AGENTS.md](AGENTS.md) tells it the rest.

### On your iPad

On a Mac with Xcode and your Apple Account added to it (a free one works, but Apple then asks you to repeat this every seven days):

```bash
./remaster --for ipad
```

## What is new

<p align="center"><img src="media/before-after.webp" width="800" alt="The same hall: modern on the left, the original of 1998 on the right"></p>

| | 1998 | Now |
|---|---|---|
| **Picture** | 640 x 480, 4:3 | Your whole screen at full sharpness, with a wider view instead of a stretched one |
| **Motion** | 15 steps a second | As many as your screen shows, for every body, leaf and flame |
| **Controls** | Arrow keys, Insert, Delete, End | WASD and mouse look, or fingers, all of it adjustable |
| **Aiming and clicking** | Exactly on the spot | Close is good enough |
| **Light** | Lanterns and shadows nobody's computer could carry | On |
| **Menus** | A pointer and a square page | Redrawn in the game's own stone and gold, with little films that show what each setting does |
| **Cutscenes** | Boxed in black, some not skippable | Fill the screen, all skippable |
| **Old bugs** | Blinking shadows, a sliver of the inventory in every scene, a missing disc | Gone |

Puzzles, jumps, damage and pace are Sierra's. Three things are kinder than they were: weapons reach about a third further, things can be used from half as far again, and Connor no longer staggers when he bumps into a wall. If you miss 1998, *Options, Graphics Mode, Original 1998* brings back the square picture and the steps.

<table>
  <tr><td><img src="media/unicorn.webp" alt="Connor and the unicorn"></td><td><img src="media/swamp.webp" alt="The witch's castle in the swamp"></td></tr>
  <tr><td><img src="media/sylph.webp" alt="The Sylph in the Dimension of Death"></td><td><img src="media/gongs.webp" alt="The gongs above the lava, seen through Connor's eyes"></td></tr>
  <tr><td><img src="media/temple.webp" alt="Lucreto in the last temple"></td><td><img src="media/options.webp" alt="The new options, with a live preview"></td></tr>
</table>

## Where it runs

| | What you need | How it was tested |
|---|---|---|
| **Mac** | macOS 11 or newer | Played on Apple silicon with macOS 27. The Intel version was tested on the same Mac, through Rosetta |
| **iPad, iPhone** | iOS 16 or newer | Played on an iPad, checked on phone-sized screens |
| **Windows** | Windows 10 or newer, 64 bits, OpenGL 4.1 | New game, films, options, saving and loading, in Wine. **Not yet on a real PC**, neither the game nor the making of it: [tell us how it goes](../../issues) |
| **Linux, Steam Deck** | The Windows version through Proton | Not tested |

The first worlds have been played most. If something goes wrong later on, the game keeps a report next to your saved games; please [attach it to an issue](../../issues).

<table>
  <tr><td width="50%"><img src="media/mac.webp" alt="In a window on a Mac: Connor fights the yeti"></td><td width="50%"><img src="media/ipad.webp" alt="On an iPad: a stick on the left, buttons on the right, everything else by touch"></td></tr>
</table>

## Controls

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

## How it works

The project reads the machine code of your `Mask.exe` and writes the same steps as C++, which is then compiled for your processor. Around it stands a small stand-in for what Windows and a 3dfx card used to do, and around that the remaster: camera, motion, menus, touch. [The longer story](docs/how-it-works.md).

## Do this to another game

Most of what was learned here is written down as a skill for coding agents: [remaster-game](.claude/skills/remaster-game/SKILL.md). Open this folder with an agent, bring an old game you own, and ask.

## Fair and square

- King's Quest and Mask of Eternity belong to Activision. This is a fan's work, not made, supported or approved by them, Sierra or GOG. Pictures of the game are shown to explain what this does.
- You need your own copy. The finished app contains the game, so **do not pass it on**.
- The code here is under the [MIT license](LICENSE); [other people's work](THIRD-PARTY.md) under theirs.

Thank you, Sierra, for Daventry.
