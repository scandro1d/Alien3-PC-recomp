# Alien 3 Recomp (v1.0)

An unofficial PC port of the SNES game **Alien 3 (USA)**, made by static recompilation: the
game's 65816 code is translated to C and compiled into a native Windows program. The SNES
graphics (PPU), DMA and sound (SPC700 + DSP) chips are provided by an enhanced copy of
[LakeSnes](https://github.com/angelo-wf/LakeSnes) (MIT).

**No game data is included.** You need your own ROM dump. The build turns it into
`Alien3.exe` on your PC; `gen/` and `build/` contain code derived from the ROM, so don't share them.

## Features
- Native x64 executable (OpenGL 3.3), the game logic runs as recompiled C
- **Widescreen** 16:10 / 16:9: renders extra level and enemies to the sides, per-layer control. The
  game's edge-darkening overlay is stretched to the real screen edges (or can be turned off).
  Title, menu and other static screens keep black sides instead of repeating their logos/text
- **Fast music loading** (Audio menu, on by default): the game goes silent while it uploads
  each new song to the sound chip (the pause on the "Get Ready" screen). The sound chip runs
  8x faster during those uploads, which cuts the silence roughly in half. The music itself is
  unchanged
- **60-240 Hz**: frame pacing locks the game to 60/120/180/240 Hz displays for perfectly even
  motion; other rates (75, 144, 165 Hz) are paced by clock. **Black frame insertion** on 120 Hz+
- **Screen effects**: CRT aperture grille, CRT slot mask, CRT shadow mask (with curvature),
  scanlines, LCD grid, composite video. Adjustable scanlines, phosphor mask, curvature, bloom,
  vignette, frame blending (phosphor persistence)
- **Upscaling filters**: nearest, sharp bilinear, bilinear, Scale2x smoothing
- **Colour**: CRT-like colour profile, brightness, contrast, saturation, gamma
- Aspect ratio 4:3 (original TV) / square pixels / stretch, integer scaling, blurred-game border
- **Remove sprite limit** (no flicker or disappearing sprites), **fast CPU** option (less slowdown)
- Keyboard + any SDL-supported gamepad (Xbox, PlayStation, Switch Pro...), all rebindable in game,
  two keys per button, analog stick as D-pad
- Save states (F5 / F7), screenshots (F12), fast forward (hold Tab)

## Building
You need:
- Windows 10/11 x64
- **Visual Studio 2022 Build Tools** (free, or any Visual Studio 2022 edition): in the
  installer pick *Desktop development with C++* and make sure **C++ CMake tools for Windows**
  and **C++ Clang tools for Windows** are ticked
- **Python 3.8+** from python.org (tick *Add python.exe to PATH* when installing)
- Your own **Alien 3 (USA)** ROM (SHA-1 `7c29a915c28c534c8a67a940e86d8346958f4fa1`;
  headered .smc files are accepted)

### With the builder (release zip)
1. Unzip the release anywhere (a short path without special characters is safest).
2. Run **Builder.exe**, choose your ROM, and an output folder (default: `Alien3` next to the builder).
3. Click **Build**. The first build takes a few minutes; progress and the full log are shown
   (also saved to `builder_log.txt`). At the end, click **Play**.

The output folder gets `Alien3.exe`, `SDL2.dll` and an `alien3.ini` that points at your ROM.
While you play, the game notes any code it had to interpret in `entries_found.txt`; building
again picks those up and recompiles them too.

### From the command line
```
build_game.bat "C:\path\to\Alien 3 (USA).sfc" "C:\Games\Alien3"
```
does the same as the builder. For development, `build.bat "C:\path\to\Alien 3 (USA).sfc"`
builds `build\Release\Alien3.exe` and `a3_selftest.exe` in place and remembers the ROM path
(`rom_path.txt`). `builder\build_builder.bat` rebuilds Builder.exe; `tools\make_release.ps1`
packs the release zip (sources only, nothing from the ROM).

## Playing
Run `build\Release\Alien3.exe`. It finds the ROM from `alien3.ini`, the command line, or a
file picker on first start.

| Action | Keyboard | Gamepad |
|---|---|---|
| D-pad | Arrow keys | D-pad / left stick |
| B / A / Y / X | Z / X / A / S | A / B / X / Y (SNES layout) |
| L / R | Q / W | LB / RB |
| Start / Select | Enter (or Space) / Right Shift | Start / Back |
| Settings menu (open / close) | F2 (or Esc) | L3 + R3 (click both sticks), or Guide |
| Fullscreen | F11 or Alt+Enter | |
| Save / load state | F5 / F7 | |
| Fast forward | hold Tab | |
| Screenshot | F12 (saved to `screenshots\`) | |

The settings menu pauses the game and holds every option, plus save/load state,
**Restart game** (a full power cycle) and **Close game**; both ask for confirmation first.
In the menu: arrows / D-pad to move, Enter / A to select, Left/Right to change a value,
Esc / Backspace / B to go back. The Menu hotkey can be rebound under *Hotkeys*; F2 and Esc
always work. Settings are saved to `alien3.ini` next to the exe. No setting needs a restart.
Out of the box the game starts fullscreen, in 16:9 widescreen, with no CRT effect (*Screen
effects* -> *Screen type*: Clean); delete `alien3.ini` to get back to these defaults.
Settings marked **\*** change how the game itself runs or is drawn (widescreen, layers, sprite
limit, CPU speed, ...); the game is paused while the menu is open, so they show as soon as
you close it.
The menu is drawn with the game's own 8x8 menu font and plays the game's menu "blip" (sound
command `$64`, the one its options screens use) when you move or change an option. The font
is read from your ROM at startup; nothing from the game is stored in the source. The sound is
made by the game's own sound driver, on two scratch copies of the sound chip: one gets the
command, the other doesn't, and only the voice the effect takes over is heard, so the music
doesn't leak in. That needs the driver to be running, so it's rendered in the background once
the game has started (after the intro logos) and saved as `menusound.bin` next to the exe;
later starts have it from the first frame.

## How the recompilation works
- `tools/recomp.py` walks the code from the reset/NMI/IRQ vectors (plus known entry points in
  `config/entries.txt`), tracks the 8/16-bit register modes, and emits every basic block as a C
  function in `gen/`.
- `src/rt.c` dispatches blocks by (address, M, X flags) and keeps the hardware in sync. Anything
  not recompiled (code in RAM, jump targets found only at runtime) runs on LakeSnes's interpreter
  and its address is written to `entries_found.txt`. The next `build.bat` folds those into
  `config/entries.txt` and recompiles them, so coverage grows as you play. Currently about 99.9%
  of executed instructions run as recompiled code. Turn on *Show FPS / stats* to see the
  interpreted count per frame.
- `a3_selftest.exe` runs every recompiled block against the interpreter from random CPU states
  and compares registers, flags and memory: `build\Release\a3_selftest.exe "path\to\rom.sfc"`.
- Test mode: `Alien3.exe --test --frames=N --dump=f1,f2 --press=START@500+4 --ws=2 --render=1920x1080`
  runs without a window and writes frame dumps, stats and every screen effect as BMPs.
  `--trace=FROM-TO` runs those frames on the interpreter and logs every I/O write with the
  instruction address that made it (how the streaming and sprite code was found).
  `--watchobj` logs, every frame, each game object on screen and how many sprite pieces were
  drawn near it (a summary of side-area misses goes to the log).
  `--watchdel` logs every object deletion with its screen position (`--nomargin` keeps the
  original ranges for comparison; `--noobjmargin` / `--nostreammargin` turn off one half).
  `--defaults` (first option) ignores `alien3.ini`. `--wav` records the audio next to the dumps,
  `--fastmusic=0/1` overrides the fast music loading setting. `--poke=FRAME@ADDR=VALUE,...`
  writes 16-bit values to work RAM (hex) before a frame, e.g. `--poke=1500@1616=0140` moves
  the player down to force vertical scrolling. `--wsat=FRAME:MODE` switches widescreen during
  the run. `--watchsfx` logs every sound-driver command the game sends (`<out>_sfx.txt`);
  `--sfxwav=ID` renders that command the way the menu does and saves it as a WAV, `--sfxwav=all`
  lists every command that makes a sound from the final state.
  `--menu=Up,Return,Pad:a,...` opens the settings menu, replays those keys / gamepad buttons
  and saves the menu image after each step.

## Known limitations
- **Widescreen.** Level tile streaming, sprite drawing and the game's object range checks
  (spawning, activity, and deleting objects that leave the screen) are widened to match the
  chosen width (see `config/imm_overrides.txt`), so enemies walk in from the real screen edge
  and stay visible until they leave it. Because the game now treats the wider view as "on
  screen", enemies spawn and wake up a little earlier than on the original. With widescreen off
  the game behaves exactly like the original. Vertical ranges are unchanged. When the camera
  scrolls vertically, the new tile rows are built across the whole widened band (the original
  builds 320 px, which left stale tiles from other rows in the right side area). Side-area
  columns beyond the current room (outside the camera limits 0..$11A6, e.g. the other side of
  a door) hold unrelated tiles, so they are drawn black. A few sprite
  pieces attached to the player only store 8 bits of X; with the wider sprite window they
  could wrap around into the middle of the screen, so their off-screen bit is set from the
  full position (hook at `818700`).
- **Static screens** are recognised by their background layers: a layer that does not scroll
  sideways is left out of the side areas when its map is one screen wide, or when no level is
  being played (a level counts as "on" from the first frame its tile streaming runs until the
  next screen fade).
- **Music.** The title screen is silent until Start is pressed, and each level's music starts
  after the upload that follows "Get Ready". This is the original game's behaviour;
  *Fast music loading* only shortens it.
- **High refresh rates** give smoother pacing, lower latency and black frame insertion. The game
  itself still updates 60 times a second; there is no motion interpolation.
- The phosphor masks need a high pixel density to look right; on 1080p or smaller, lower *Phosphor mask*.

## Layout
```
tools/recomp.py           65816 -> C static recompiler
tools/patch_lakesnes.py   applies the widescreen / sprite-limit / output changes to src/snes
src/                      runtime, frontend (main, video, menu, config, input), self-test
src/snes/                 LakeSnes (MIT, see LICENSE-LakeSnes.txt) with the patches applied
third_party/              SDL2 (zlib license), pristine LakeSnes checkout
config/entries.txt        extra code entry points discovered at runtime
config/imm_overrides.txt  game patches: immediates made runtime-adjustable (widescreen margins)
tools/dis.py, xref.py, findcmp.py   investigation helpers (disassemble, cross-reference, range checks)
```
