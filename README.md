# Jungle Strike 64bit

A project to play *Jungle Strike* as a native 64-bit Windows program, and as a native program of the PS Vita, by recompiling the
original game.

**Version 1.1.** Every campaign starts and the ending is reached in scripted tests; a complete playthrough by hand has not been
reported yet, so reports are welcome.

| Made from | Checked by | SHA-1 |
|---|---|---|
| DOS, CD (with Desert Strike) | `JUNGLE.DAT` on it | `1406dc0d29e6809312d4e8bd67c43c692a781481` |
| Genesis, USA/Europe/Japan | the cartridge image, 2097152 bytes | `7a7568e39341b1bb218280ee05c2b37c273317b5` |

The DOS version is the better one (more colours, music on Roland devices); each version makes a program of its own.

**You need your own copy of the game.** This repository contains scripts and the project's own code only, no
game files and no code generated from them: on Windows your build is made from your own file, on your own computer. The
packages for the PS Vita on the release page hold the recompiled program, but no game files: they play nothing without your copy.

## Installing (Windows 10 or 11, 64-bit)

1. Download [`Jungle-Strike-Setup.exe`](../../releases/latest/download/Jungle-Strike-Setup.exe) and start it.
2. Show it your copy of the game: the image of the CD (`.bin` or `.iso`) or the cartridge image (`.bin`, `.md` or `.gen`). It can also search a folder or a CD for it.
3. Wait some minutes, then press "Play now". The game is on the desktop and in the Start menu.

No administrator rights and no other programs are needed. The installer contains nothing of the game: it downloads a
compiler (about 210 MB in all, removed afterwards; 2.5 GB must be free meanwhile), builds the game from your file on your
computer, and puts it into `%LOCALAPPDATA%\Programs\Jungle Strike 64bit`. Remove it in Windows' settings under Apps.

The installer has no paid signature, so Windows may say that it "protected your PC". The release page gives its SHA-256 for
checking the download; "More info", "Run anyway" starts it. If you would rather not, build it yourself as below.

The releases also hold a `.zip` with a portable program, for launchers and for playing without installing: it builds the game at
the first start into a folder `data` beside itself.

## PS Vita

For a console that runs homebrew (HENkaku or later), with VitaShell. The picture is 960x544, the screen's own size, 60 pictures a second.

1. Download the package from the [release page](../../releases/latest) and install it with VitaShell.
2. Copy your game file into the folder of the table, with any file name. The program makes the folder when it is started, and
   goes on by itself as soon as the file is there.

| Package | Folder | File |
|---|---|---|
| `Jungle-Strike-v1.1-PSVita-DOS-nodata.vpk` | `ux0:data/JungleStrike` | the image of the DOS CD (`.bin` or `.iso`), or all files of that CD |
| `Jungle-Strike-v1.1-PSVita-Genesis-nodata.vpk` | `ux0:data/JungleStrikeGenesis` | the cartridge image (`.bin`, `.md` or `.gen`) |

The panel with the settings and the buttons, which can all be changed, is on Select. More: [`docs/30-vita.md`](docs/30-vita.md).
The packages were tested on a console with scripted runs; nobody has reported a complete playthrough by hand yet.

## Building it yourself

1. Install [Python](https://www.python.org/downloads/) 3.11 or later, with "Add to PATH".
2. Download this repository and put your game file into a folder `games` in it, with any file name: the image of the CD (`.bin` or `.iso`) or the cartridge image (`.bin`, `.md` or `.gen`).
3. Start `build.cmd`. The first time it downloads a compiler and other parts that it needs (about 200 MB), then it
   recompiles your game.
4. Start `build\bin\jungle.exe` or `build\bin\jungle-gen.exe` (Genesis). If it does not know yet where your copy of the game is, it asks for the file,
   or for a folder to search. Settings and controls are in the game: F1. The program contains code made from your copy
   of the game: keep it to yourself.

To play on another computer copy the whole folder `build\bin`, and your game file with it; there, the game asks once
where its file is.

| Key | |
|---|---|
| Arrows; Z, X, C; A, S, D; Enter | direction pad; A, B, C; X, Y, Z; Start (defaults, can be changed) |
| Game controller | direction pad or left stick; X, A, B are A, B, C; LB, Y, RB are X, Y, Z; Menu is Start (can be changed) |
| Alt+Enter, P | full screen, pause |
| DOS version | arrows; C gun, X hydra, Z hellfire, left Ctrl jink; Tab map, F3 status, Space leaves them, Esc the game's options (there the F keys are the game's: F10 abandons the game, F12 ends the program; elsewhere hold Shift for them) |
| F1, or View on a controller | panel: settings, and on its second page (Tab) the keys and buttons; the game waits meanwhile |
| F5, F11 | quick save and quick load: the game goes on from that very moment, also after a new start. Five slots, chosen in the F1 panel (first two rows; with a controller and on the PS Vita both are done there). The files are `*.quick` beside the program; they contain parts of the game, so keep them to yourself. A new version of the program may refuse older ones |
| F6, F7 | widescreen; smooth motion between the game's ticks |
| mouse wheel, Ctrl with + - 0 | zoom |
| F8 | CRT filter: off, scanlines, full tube |
| F9, F10 | television or square pixel shape; integer scaling |
| About | version and licences: in the menu of the window's icon (Alt+Space), or the last row of the F1 panel |

## Roland music (DOS version)

The game can play its music on a Roland MT-32 or a Roland Sound Canvas, as on a PC of 1995, if you have the ROMs of one:

* **MT-32 or CM-32L**: the control ROM and the PCM ROM, played by Munt's emulator.
* **Sound Canvas** (SC-55, SC-55mk2 and the others Nuked-SC55 knows): all of its ROMs, played by Nuked-SC55.
* **Without Sound Canvas ROMs**: a SoundFont (`.sf2`) of your choice, played by TinySoundFont. It is near to the real
  device only (no reverb or chorus), but light. The setting "Sound Canvas by" (F1) chooses between the ROMs and the
  SoundFont; with several `.sf2` files the first by name is used.

Put them into a folder `roms` beside the program (`%LOCALAPPDATA%\Programs\Jungle Strike 64bit\roms`, or `build\bin\roms` if
you built it yourself); they are recognised by their contents, any file
names, in any folder below it. Then choose the device in the game: CONFIGURE GAME OPTIONS, SOUND CARD; the choice is
used when you go back to the main menu, and the game keeps it. A message tells which synthesizer plays, or that its ROMs
were not found.

## Documents

* The widescreen picture and smooth motion: [`docs/10-scene.md`](docs/10-scene.md)
* Quicksaves: [`docs/40-quicksaves.md`](docs/40-quicksaves.md)
* The DOS version: [`docs/20-dos.md`](docs/20-dos.md)
* The PS Vita version: [`docs/30-vita.md`](docs/30-vita.md)

## Licence

The project's own work is under the GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)). Code in
`third_party/` keeps its own licences.
So do the two synthesizers that `tools/fetch.py` downloads and the build compiles in:
[mt32emu](https://github.com/munt/munt) (GNU LGPL v2.1 or later) and
[Nuked-SC55](https://github.com/jcmoyer/Nuked-SC55) by nukeykt and J.C. Moyer (GNU GPL v2 or later). SoundFonts are
played by [TinySoundFont](https://github.com/schellingb/TinySoundFont) by Bernhard Schelling (MIT).
The game is the property of its rights holders; this project is not affiliated with them.
