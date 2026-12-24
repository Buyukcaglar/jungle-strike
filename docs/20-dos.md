# 20 - The DOS versions: Desert Strike and Jungle Strike

Both are real-mode 386 programs on one engine (Gremlin, 1995); the CD's `DESERT.DAT` / `JUNGLE.DAT` holds the program as its
entry `!`.

* **Recompiler** (`tools/x86`): follows the code from the seeds (`tools/x86/seeds`, addresses only) and writes one C function a
  block. A block runs only while the bytes it was made from are in memory; everything else goes to the interpreter
  (`src/dos/x86.c`). Both give the same state: time is counted in instructions.
* **Machine** (`src/dos`): DOS, EMS, VGA, timer, keyboard, Sound Blaster and FM, an MPU-401, files from a folder or a CD
  image. What the games write goes to `GAME-saves` beside the program.
  * Interrupts that wait while the program has them off are taken as soon as it turns them on (`sti`, `popf`, `iret`).
    Desert's wait routine has them off nearly all the time; when they were taken only at the next timed event, the
    timer lost cycles, its lock to the picture lost frames, and menus, music and missions ran at about 60%.
  * A read from the disc takes as long as on a fast CD drive (2 MB/s), with the game's interrupts going on. Desert asks
    for a black palette and then reads its logo film: the film's colours must come after the black, at the next blank.
  * The games write their options to `GAME.CFG` only when they are left through their own menu. As a window is simply
    closed, `pc_keep_options` writes the same file (the block of options, its last byte a sum) when they have changed.
* **The options menu in a mission** (Esc) is worked by F keys the window uses, too. A byte 31 before its text "F1 Sounds" is 1
  while it is shown (`mach_menu`); the F keys and P go to the game then.
* **Roland music** (`synth.cpp`): the games' own options choose the device (SOUND CARD: ROLAND MT-32, ROLAND SOUND
  CANVAS). The MPU-401 answers only if the ROMs of the chosen one are in `roms` beside the program; else the game finds
  no card and drops the choice, as without the real one. The MT-32 is Munt's mt32emu, the Sound Canvas Nuked-SC55 (J.C.
  Moyer's library form); both know ROMs by their hashes. They run on a thread of their own: each MIDI byte goes with the
  sound frame it came at, and the mix takes their sound 2,048 frames (43 ms) late.
  * A SoundFont can stand in for the Sound Canvas (`Font` in `src/dos/synth.cpp`, TinySoundFont): GS and GM reset, master
    volume, and the channel messages. `canvas` in GAME.ini (`--canvas` headless): 0 ROMs, else SoundFont; 1 SoundFont;
    2 ROMs only.
* **World beyond the screen** (`scene.c`, `scene_desert.c`, `scene_jungle.c`): before the game draws a tick, the machine is
  borrowed: the game's own routines list the things of a larger piece of the map and draw each picture once, on other memory;
  then everything is put back. The background is read from the map. Status texts are kept apart. The scene appears when the
  screen shows the very picture the game made of that tick; otherwise (cockpit, menus) the game's own picture does.
* **Films** (`film.c`): played in place of `PLAYGDV.EXE`; the game stands still meanwhile; any key or button ends one.

## Speed
All of this gives the very state, picture and sound of single instructions; that was checked for each step (`docs/30-vita.md`).

* `loop $`, two thirds of all instructions, is computed at once (`rec_delay`), and so are whole rounds of the loops in which the
  games wait for an interrupt or the blank (`idle` in `rec.c`, the places in `rec_idle` of `scene_GAME.c`): when a round brought the
  processor back to the same state and nothing can happen before a known time (`pc_quiet`). A look through the table of keys
  is one step (`scan`).
* Both games write themselves 512 small routines that draw eight pixels each; `row` in `rec.c` does what they do.
* A block remembers where it led, and its bytes are compared again only when their 256 bytes were written to (`x86_dirty`). The
  same marks tell `pc_borrow` what to copy.
* Each scene keeps its own map and draws only tiles that are new or changed (`scene_tiles`); the texts in front are made
  again only when they or the colours change (`scene_overlay`).
* The rows of a tile, which the games copy one by one, are one step (`movsd_rows`).
* The planes of the video memory are kept in an order in which 320x200 in 256 colours is one plain piece (`vga.c`).

## Checks

* `GAME_headless CD --frames N --input ... --view` compares every tick's scene with the game's own picture, pixel by pixel.
  2026-12-18: no pixel differs in 2,494 ticks of Jungle Strike and 2,409 of Desert Strike (first missions: flight, all
  weapons, cockpit, options menu).
* `--hash N` with and without `--view` or `--interp`: the same state in both games, through the first minutes of a mission.
* Films: the 26 of Q and V are the same as FFmpeg's, every picture. FFmpeg cannot decode the 13 S films; here every picture's
  data ends exactly at its last pixel.

* Roland: `GAME_headless CD --midi FILE` makes both synthesizers "present" as a beep while a note sounds, and writes every
  MIDI byte with its frame. 2026-12-18: in both games the choice in the options resets the MPU-401 and starts the
  synthesizer chosen; Desert sends an MT-32 reset and its music, Jungle a GS reset for the Sound Canvas; the beeps
  begin 2,048 frames after their notes. Run with real MT-32 and SC-55 ROMs; checked by measuring, not by ear.

## Not known yet

Nobody has played a campaign through: the runs below move the helicopter by force and win by force. If a place shows a wrong
picture, F6, F7 off and zoom at 100% leave the game's own picture.

## Later campaigns
All five campaigns of Desert Strike and all ten of Jungle Strike were started by script (`--poke` sets the campaign number
in the menu), flown a little, and then toured: `--tour` moves the helicopter over the map, line by line, with
its guns firing now and then. The lines are 200 pixels apart, and 35 to 59% of each map was in the picture (it is
measured). Every tick of all runs was equal to the game's own picture (`--view`), but for one tick of Jungle's last
campaign (21 pixels; not looked into).
- Campaign number: word at image 0x1b96a (Desert, set at frame 3050) and 0x1c89a (Jungle, 2050).
- Endings: with the last campaign, the state word (0x1b8e6, 0x1c816) set to 0x2e ends the mission as won. Both endings
  play and return to the main menu.
