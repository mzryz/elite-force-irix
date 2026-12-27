# Star Trek Voyager: Elite Force for SGI IRIX

Raven Software's *Elite Force* (2000) running natively on an SGI Octane: the **single player campaign** and
**Holomatch**, fullscreen, with sound, films and saved games, and drawing on the second processor.

> **This is a beta.** The start of the campaign and Holomatch have been played on one machine, but nobody has
> played the whole campaign with it yet. Save often, and please
> [report what goes wrong](https://github.com/mzryz/elite-force-irix/issues).

It is an unofficial fan port, not made or supported by Raven Software, Activision, Paramount or the projects
it is based on. Please report problems here and not to them. **The game's own files aren't included**, so you
need your own copy.

**Contents:** [Install the package](#install-the-package) · [What works](#what-works) · [Speed](#speed) ·
[Build it yourself](#build-it-yourself) · [Settings](#settings) · [Troubleshooting](#troubleshooting) ·
[For developers](#for-developers) · [Licences](#licences) · [Thanks](#thanks)

## Install the package

Get the `.tardist` file from the [releases page](https://github.com/mzryz/elite-force-irix/releases).

It needs:

- **IRIX 6.5** and OpenGL graphics
- an **R5000, R8000, R10000 or later** processor
- the C++ libraries `c++_eoe.sw.lib` for the campaign
- `pak0.pk3` to `pak3.pk3` from **your own copy of Elite Force**, version 1.2. The version that GOG sells has
  them all

1. Open the file with Software Manager, or install it as root with `inst -a -f` and the file's name.

2. Copy the game's files to one of these places. On IRIX the folder has to be called `baseEF`, with a small b.

   **Only for you**, in your home folder:

       mkdir -p ~/.eliteforce/baseEF
       cp pak[0-3].pk3 ~/.eliteforce/baseEF

   **For everyone who uses the machine**, as root:

       cp pak[0-3].pk3 /usr/local/games/eliteforce/baseEF
       chmod 644 /usr/local/games/eliteforce/baseEF/*.pk3

   If they're already somewhere else, start the game once with `EF` set to the folder that *contains*
   `baseEF`, and it remembers that: `env EF=/usr/games/ef /usr/local/bin/voyager`

3. Log out of the desktop and in again. Then choose **Find > Games** on the Toolchest and open
   **Elite_Force** or **Elite_Force_Holomatch**.

| Command | What it starts |
|---|---|
| `/usr/local/bin/voyager` | The campaign |
| `/usr/local/bin/holomatch` | Holomatch, against bots or other players |
| `/usr/local/bin/holomatchded +map hm_voy1` | A Holomatch server, without graphics |

They start in a window. Add `+set r_fullscreen 1` once to fill the screen, and it's remembered. Settings and
saved games are in `~/.eliteforce/baseEF`, and the logs are `~/.eliteforce/voyager.log` and `holomatch.log`.

## What works

- **Campaign:** menus, missions with their scripts and speech, saved games and map changes. All 66 maps in the
  game's files load in tests on a PC. On the Octane, only the first ones have been played.
- **Films:** a small decoder for the game's Bink films is built in. It gives the same pictures as FFmpeg for all 42
  films in the game.
- **Holomatch:** against bots. Playing online with others hasn't been tried.

Not there, or different:

- Saved games from the PC version can't be used, and the PC can't use these.
- Mouths of talking characters move, but not in time with how loud they speak.
- The expansion pack hasn't been tried.
- Servers that insist on the game code in the `.pk3` files (`sv_pure 1`) use slower interpreted code.

## Speed

Measured on the only machine this has been tested on: an Octane with two 400 MHz R12000 processors and V12
graphics, IRIX 6.5.30.

| | Frames per second |
|---|---|
| Campaign, a busy room in the first mission, 1024x768 | 25 |
| Campaign, a longer stretch of the first mission, 1024x768 | 34 on average |
| Holomatch, a recorded match, 640x480, one processor | 55 |
| The same with both processors | 71 |

The Holomatch figures are without showing the picture, so the monitor doesn't hold it back.

A smaller picture hardly helps in the campaign (3 frames more at 640x480), so 1024x768 is a good choice. All
the campaign figures are with both processors. It will be slower with one.

## Build it yourself

You need MIPSpro 7.4 with C99 (`/usr/bin/c99`) and C++ (`/usr/bin/CC`), and GNU make. The `b` script expects it as
`/usr/sgug/bin/gmake`, so edit that line if yours is somewhere else.

    ./b all modules campaign

It says `BUILD OK` at the end, or look in `build.log`. Then, with `EF` set to the folder that contains `baseEF`:

    env EF=/usr/games/ef ./play campaign
    env EF=/usr/games/ef ./play

Settings and saved games are then in `home/baseEF` in this folder, and the log is `play.log`.

`./package` makes the package in `dist`. It needs SGI's `gendist`, from `inst_dev`, and GNU tar.

## Settings

Add these after the command as `+set name value`, or type them in the console, which the `~` key opens. The game
remembers them. Those marked with * need `/vid_restart` or a new start.

| Setting | What it does |
|---|---|
| `r_fullscreen` * | 1 fills the screen, 0 is a window |
| `r_mode` * | 3 is 640x480, 4 is 800x600, 6 is 1024x768, 8 is 1280x1024 |
| `r_smp` * | 1 draws on a second processor. The package turns it on if there is one |
| `s_mixThread` | 1 mixes sound on another processor when it's free. Needs `/snd_restart` |
| `r_videoSwitch` * | 0 leaves the video output alone, if the monitor shows nothing in fullscreen |
| `r_copyFrame` | 1 doesn't wait for the monitor: slightly faster, but the picture can tear |
| `r_smoothEdges` * | 1 or 2 hides jagged edges, and costs some speed |
| `r_bakeLight` * | Combines walls and their light into one texture. -1 decides by the graphics card |

The engine is the same as in the [Quake III Arena port](https://github.com/mzryz/ioq3), whose README explains these
in more detail.

## Troubleshooting

| Problem | What to try |
|---|---|
| It says the game's files are missing | Check that the folder is called `baseEF` and the files `pak0.pk3` to `pak3.pk3`, in exactly these letters |
| The campaign says it can't find `libC.so.2` | Install `c++_eoe.sw.lib` from the IRIX discs |
| The monitor shows nothing, or "out of range" | Start with `+set r_videoSwitch 0` |
| Can't open the display | Log in to the desktop on the machine, and run `xhost +localhost` there |
| Desktop stuck at the wrong size after a crash | `/usr/gfx/setmon -n 1600x1200_60`, with your own desktop's format |
| Flicker or missing graphics | Try `r_smp 0` |
| Something else | [Open an issue](https://github.com/mzryz/elite-force-irix/issues) with your machine, graphics and the end of the log |

## For developers

| Where | What |
|---|---|
| `code/` | The engine: ioquake3 with Lilium Voyager's Elite Force changes, in `#ifdef ELITEFORCE` |
| `code/irix/` | Video, input and sound for IRIX, without SDL |
| `code/sp/` | What connects the engine to the campaign's game code, and the film decoder |
| `gamecode/` | Raven's Holomatch game code, built as `cgame.so`, `qagame.so` and `ui.so` |
| `gamecode-sp/` | Raven's campaign game code, built as `efgame.so` and `efui.so` |

- **It also builds on Linux**, without sound, which is useful for testing: `make -f Makefile.irix all modules campaign`.
- **After changing a header on IRIX**, run `gmake -f Makefile.irix clean` first. With MIPSpro, the makefile doesn't
  notice which files use it.
- `sp_speeds 1` writes the speed of each part of the campaign to the log, and `r_timeParts 1` that of drawing.

## Licences

This repository holds code under different licences. It is **free of charge, and not for sale or any commercial use**.

| Part | Licence |
|---|---|
| The engine, `code/` | GNU GPL, version 2: [COPYING.txt](COPYING.txt) |
| `code/sp/bink.c`, `binkdata.h`, from FFmpeg | GNU LGPL, version 2.1 or later: [text](misc/irix/package/COPYING-LGPL.txt) |
| libmad, `code/libmad-0.15.1b/` | GNU GPL, version 2 or later |
| Raven's game code, `gamecode/` and `gamecode-sp/` | [Raven's own agreement](misc/irix/package/RAVEN-LICENSE.txt), **not** the GPL. The original is beside the code |

Raven's code was changed for this port: to build with MIPSpro, to work on a big-endian processor, and to run faster.

*Star Trek* and related marks belong to their owners.

## Thanks

- **Raven Software** for the game, and for releasing its source code.
- **[Lilium Voyager](https://github.com/clover-moe/lilium-voyager)**, whose Elite Force support is used here.
- **[VoyagerSP-Android](https://github.com/imjustadudegamer/VoyagerSP-Android)**, which showed how to run the
  campaign on this engine.
- **id Software** and **[ioquake3](https://ioquake3.org)** for the engine.
- **FFmpeg**, for working out the Bink format, and **libmad**.
- **Technomancer**, whose [SDL2 for IRIX](https://github.com/techomancer/SDL/tree/SDL2-irix) showed how to switch
  video formats, and **Nuclear**, for the
  [write-up of the VPro bug](https://nuclear.mutantstargoat.com/blog/105-sgi_vpro_bug.html) behind broken skies.

Developed with help from Claude, Anthropic's AI model.
