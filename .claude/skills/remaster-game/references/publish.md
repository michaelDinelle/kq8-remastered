# Publishing it

## What may be in the repository

Your own code, your own art, free libraries with their licences. **Not**: the game's files, code translated from them, films, sounds, fonts, icons or textures from it, or sentences copied from its manual, not even reworded ones. The finished app holds the game: put `*.app` and every file type of the game into `.gitignore` *before* the first commit, because one `git add -A` is enough. Check the *history* as well: an icon removed today is still in yesterday's commit. Start a clean history if in doubt.

Everything else is made on the player's computer from the copy they own. Compare a checksum of the program first, and say kindly what to do when it is another version. Screenshots and a trailer are customary, not a right: keep them few, credit the owner, take them down if asked. Say that you are not affiliated. You are not a lawyer, so tell the person that too.

## One command

`./remaster INSTALLER` and a finished app. Dropping the installer on a file does the same. It finds the installer by itself in the usual places, offers to install missing free tools, says in one line what it is doing and how long it took, and does only what changed the next time. Errors name the next step.

An agent is a user as well: `AGENTS.md` says what to run when someone hands over an installer, and how to check the result.

**Make it quick.** People judge a project by its first minute. Put a stopwatch on every command before changing any. What it was for us, from 70 seconds to 13, with the same bytes at the end: the translator on all cores (deal the code out in blocks, let each worker follow its own paths and hand on the rest); the project's own code compiled while the disc unpacks; pictures painted and the app assembled while the compiler works; `-O1` instead of `-O2` for translated code after measuring that the *game* is no slower; `-O0` for libraries that must be there but never run, such as a level editor. Keep the old output and compare: faster and different is a bug.

**Prove it.** Copy the repository to an empty folder, give it nothing but the installer, and let the finished game play itself: new game, walk, save, load. Do it again on every system you name on the page. Name only what you have seen work.

## The trailer

- Tell one small story with the *game's own* scenes, voices and music. No text, no beats, no effects of yours: they read as advertising.
- Open on the best second you have, not on a logo or a menu. Show the modern version first, the old one for a moment beside it.
- Film with a clock of your own: every picture lasts exactly a sixtieth of a second, however long it takes to draw, and the sound is mixed for the same span. Then every take can be repeated to the frame, in better quality than the screen has. It also lets two devices play the same move, so that the film can cut from one to the other in mid-flight.
- Go to places as the story does. A map opened by itself may show the end of the game, with the wrong clothes on.
- Play like a person. No running against walls, no stumbling, no swinging at air, no cheating that shows. Write checks for these and let the edit refuse to build when one fails.
- Whole sentences: never cut inside a phrase, leave a breath between two speakers. One piece of music carries the film and steps back for voices.
- Watch every cut, both sides, at full size, before anyone else does.
- Quieter than you think. 1080p, 60 pictures a second, H.264, AAC, about a minute.

### Playing it inside a GitHub page

GitHub only shows a player for files on its own attachment server; links to a release or to a file in the repository are removed. Upload from the command line, no browser needed:

```bash
ID=$(gh api repos/OWNER/REPO --jq .id)
gh api --method POST "https://uploads.github.com/user-attachments/assets?name=trailer.mp4&content_type=video%2Fmp4&repository_id=$ID" -H "Content-Type: application/octet-stream" --input trailer.mp4
```

Put the address it returns on a line of its own in the README. The limit is 10 MB for a repository on a free plan, 100 MB on a paid one. For 90 seconds: two-pass H.264 at 1280x720, 60 pictures a second, about 760 kbit/s, level 4.0 with 4 reference frames (older phones refuse more), AAC at 96 kbit/s, `+faststart`. Releases are for versions of the software, not for the video.

## The page

The picture first, then one sentence, then how to do it. A link to buy the game at the top. What is new in a table. Honest limits. The long explanations live in `docs/`. The first picture has to explain itself: the same moment then and now, both sides labelled, with a person in it and something happening; two views of a wall say nothing. Then cut the text by half, and fold the key table away.
