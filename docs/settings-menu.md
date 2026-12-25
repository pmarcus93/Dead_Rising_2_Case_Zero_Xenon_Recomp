# The launcher and the in-game settings panel

Two places change the same settings: the launcher, before the game starts, and the panel
opened from the game's PC options screen. Until 2026-12-22 each had its own rows, its own
stepping and its own drawing. This is how they became one, what that found, and what is
still untested.

## One list, two frames

`runtime/host/settings_menu.*` holds every row once: its name, values, default, help line,
what the running game is using, and which environment variable pins it. `settings_menu_draw.cpp`
turns a selection into rectangles and clickable places on a fixed canvas (720x598 for the
launcher, 1280x720 for the panel). Neither includes SDL, Vulkan or guest memory.

| | launcher | panel |
|---|---|---|
| draws the rectangles | `SDL_Renderer`, `window.cpp` | the overlay the renderer blits, `EmitDebugOverlay` |
| turns input into presses | `Host_RunLauncher`'s event loop | `cpu/pc_options.cpp`, on the guest's pad poll |
| the mouse | same loop | looked up on the window thread, queued to the guest side |
| a pad's B | asks, then quits on a second B | closes |
| Enter | PLAY, from anywhere | step the row, or apply a waiting resolution; on the tabs, go to the first row |

A press returns an `Outcome` (what changed, a resolution to apply, close, play) and the
caller acts on it. Only the guest side changes a setting while the game runs.

What keeping two lists had cost, all of it found by reading them side by side:

- FIELD OF VIEW was 0 to 20 by 5 in the launcher and -10 to +30 by 1 in the panel. One
  press in the launcher cut a saved +30 to +20.
- EXPOSURE got darker as its number rose. It is now BRIGHTNESS, 1 to 9. The saved key
  `exposure_x10` and its meaning are unchanged: `brightness = (50 - exposure_x10) / 5 + 1`.
- The launcher offered resolutions larger than the screen. A saved size that does not fit
  now runs as the largest standard one that does, and the file keeps what was saved.
- The panel's thirteenth row (macOS) left it two rows from running off the canvas.
- The footer said RT shadows had no effect whichever row was selected.

## The tabs are part of the list

The menu opens on the tabs. Left and right switch section there, down enters the rows, and up
from the first row comes back. In the first version only Q and E (LB and RB) switched, shown
as two bare letters beside the tabs, and the first feedback was that people would not
understand them. The arrows skipped the tabs: up from the first row went to the last.

`Cursor::row` is -1 on the tabs. The arrows beside them and the missing row highlight say so;
the open section keeps its gold box either way. Q and E still work and are named in the hints
at the bottom, LB and RB beside the tabs.

Left and right at the end of a row's range do not go on to the next section: holding right on
FIELD OF VIEW would then leave it.

## What each row says about itself

`NOT APPLIED` (a resolution stepped in game and waiting for Enter), `NEXT LAUNCH` (saved,
but the running game still uses the old value) and `LOCKED` (an environment variable or
`cz_defaults.env` decides it). A locked row refuses a step and shows no value: the line
below gives the variable and what it is set to, because that is often in another unit
(`CZ_VK_LUM_SCALE=5.0` is BRIGHTNESS 1).

B asks in the launcher because pads are read by position. On one with Nintendo's lettering
the button marked A is B, and the first person to try one pressed it to play and saw the
launcher vanish.

**The left stick is a D-pad in both menus** (`StickDirections`): a direction is entered at about 3/4
deflection and left below 1/4, and repeats like a held button. The panel reads it in
`XamInputGetState` before the pad is hidden from the game. Checked 2026-12-24 on macOS with
synthetic stick entries (`LSRIGHT@200`): the tabs, the rows and a held value all moved.

**The press that closes the panel stays the panel's** (`HeldOver`, applied in `XamInputGetState`).
The panel closes on the way down, so the game's next poll used to find B newly held and left HELP &
OPTIONS as well. What is held at that moment, the left stick included, is now hidden from the game
until it is let go; other buttons pass. Checked 2026-12-24 on macOS with synthetic presses, 150 ms each: one B left the old
build on the main menu and the new one in HELP & OPTIONS, where the next B worked. The route, from
the title screen:
`CZ_FAKE_START_MS=20000 CZ_FAKE_PRESS_MS=1000`
`CZ_FAKE_PRESS_SEQ=START,NONE@3500,DOWN,A,NONE,DOWN,DOWN,DOWN,A,NONE,B,NONE,NONE,B,NONE`.

**CONTROLLER LAYOUT** (`controller_layout`, 0 auto, 1 Xbox, 2 PlayStation, 3 Nintendo) says whose
button names the prompts carry; it never moves a button. SDL's own default goes by the letter
for pads it knows to be Nintendo's and by position for the rest, so two pads with the same
lettering played differently. `ReadPadsByPosition` (`host/window.cpp`) turns that off. Checked
with SDL's virtual pads: a Switch Pro id's first button reads as B by default and as A with the
hint at 0, and Xbox, PS4, PS5 and 8BitDo ids read as A both ways. The iPad ignores the hint and
needs its own swap (`ipad.md`). AUTO asks
`SDL_GameControllerGetType`; a pad SDL cannot name counts as Xbox, which is why the row exists.
The row shows what AUTO found, `AUTO (PLAYSTATION)`, and plain `AUTO` with no pad plugged in.
The menu's own hints follow it too (`PadButtonName`); PlayStation's shapes are three extra
characters of the 5x7 font.

**PERFORMANCE PANEL** (`perf_panel`) shows the frame graph and the CPU, GPU, memory and heat
readings (`instruments.md`). F6 is the same switch and is saved too. Three rows say how it looks:
**PANEL POSITION** (`perf_panel_corner`, 0 top left, 1 top right, 2 bottom left, 3 bottom right),
**PANEL LAYOUT** (`perf_panel_wide`, 0 the readings under the graph, 1 beside it at the same height)
and **PANEL OPACITY** (`perf_panel_opacity`, 50, 70 or 100; only the background fades). All apply at
once. They are indented under it, and grey while the panel is off: hiding them would resize the
menu at each switch.

Ladders (field of view, brightness, detail) stop at their ends and repeat while held, after
400 ms and then every 100 ms. Lists without an order (display mode, language, on/off) wrap
and never repeat: a held key on DISPLAY MODE would flip the window ten times a second.
Enter in the panel steps a row as the right arrow does, and stops where it stops. Up or
down together with left or right only moves.

## Checking it without a window

`settings_menu_test` drives every row and lays out every tab, in four languages, for keys
and for a pad, in both frames: 7,040 pictures, each checked for text or boxes past their
edge and for characters the 5x7 font does not have. `--dump DIR` writes them as PPM files.
It was run against four deliberate faults (a longer label, a wrong brightness step, a slower
repeat, a click area moved 37 pixels) and each failed the prediction that covers it; so did
three in the tabs (up skipping them, a switch that drops to the rows, a held key turning on).

For another port: a menu drawn as rectangles from plain data can be checked in every
language in seconds, and the faults it finds are the ones nobody sees on their own screen.

`package_install_test` does the same for the install, on made-up packages. The launcher's
event loop is driven by `CZ_LAUNCHER_PAD_TEST` (`instruments.md`).

## A trap: two keyboard paths

The panel reads the keyboard itself (`NativeKbm_PanelButtons`). While it was up, the older
keyboard-to-pad merge in `ReadKeyboard` was active too, and there E is the pad's X and Q its
Y. With Q and E on the tabs, each switch would also have pressed APPLY or RESET. `ReadKeyboard`
returns early while the panel is open.

## Installing

PLAY without a game used to close the launcher and do nothing else. The big button now
reads INSTALL THE GAME until there is one, and opens the system's file window
(`host/file_picker.*`); a dropped file or folder works too. `host/package_install.*` accepts
only this title (title ID `58410A8D` at 0x360, content type `000D0000` at 0x344 of the
package header), copies under a `.part` name that is dropped when the copy is whole, and
says in the box why anything was refused. The same test decides whether a package waiting
in `assets/package` counts as the game, for the launcher and for the boot.

If the game still cannot start after PLAY, a message box says why
(`Host_ShowBootFailure`). The console refusal is unchanged.

Run by hand on Windows with the real package: PLAY with nothing installed; a `.wav`, another
game's package and a folder dropped; the file window cancelled and used; PLAY with a package
never unpacked, through to the title screen; a package cut short; a `default.xex` cut short.

## Run on macOS

2026-12-22, M4 Pro, 5120x2160 display, macOS 27, together with the MoltenVK device pick
(PR #30): it compiles, `--smoke` and the three test programs pass, and scripted input drove
the launcher's tabs, steps, reset and saving. PLAY unpacked the real package (256 files,
identical to an earlier unpack) and went on into the game. A person then used the launcher
and played for about 7,200 frames, with a clean exit and no error in the log.

`CZ_LAUNCHER_PAD_TEST=DROP:path` cannot be used there with Homebrew's `sdl2-compat`
(2.32.76): it crashes converting any pushed `SDL_DROPFILE`, in a ten-line program too. A
real drop brings its path from SDL3 and does not hit this.

INSTALL THE GAME's file window and a drop from Finder were then used by hand on master
`adbdbed`, each into an empty folder: both package copies are byte-identical to the
original, and all 256 unpacked files match an earlier unpack.

## Not tested

On **Linux** nothing here has been
run: the files without SDL compile with a cross compiler, `window.cpp` and `pc_options.cpp`
have not been compiled. On Windows only 125% scale was measured. The **Steam Deck** build
has no launcher, so it gets the panel only, also untested. The launcher was tried with one
physical pad (8BitDo Ultimate 2, Windows); the panel has only had pad input pushed as SDL
events.
