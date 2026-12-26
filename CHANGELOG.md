# Changelog

Releases of **Case Zero Recomp Forward**, newest first. The numbering continues from the
[original project](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp) by
**wivi514**, which made the port and released v1.0.0 to v1.1.3.

Frame times were measured on two machines: a Mac with an M4 Pro, and a Windows
laptop (i5-13420H, RTX 4050). Each figure comes from the test of that one change, at the
game's busiest street crowd. They do not add up, and your machine will differ.

## [Unreleased]

### Sound

- Windows: connecting a DualSense or DualShock 4 with a USB cable no longer silences the game.
  Windows treats the controller as a speaker and can send all sound to it. The game now keeps
  playing through your computer's own output, and your Windows sound settings are not changed.

## [1.4.0] - 2026-12-26

For Windows, macOS, Linux and the Steam Deck.

### Display and frame pacing

- Less input delay when the frame cap is below the screen's refresh rate, most of all at 30 fps.
  A finished frame no longer waits longer than it needs to. On the Mac at the title screen,
  fullscreen with a 30 fps cap, that wait went from 44 to 21 ms.

### Performance panel

- Three new rows in the settings menu's Game tab. **Panel position** puts the panel in any
  corner. **Panel layout** shows the readings under the graph or beside it. **Panel opacity**
  (50%, 70% or 100%) lets the game show through its background.

### Menus

- All platforms: the prompt to change the storage device is gone from the file selection screen and
  from Help & Options. There is only one place for saves here, so it had nothing to change.
- All platforms: Leaderboards and Achievements are gone from the pause menu, as they already were
  from the main menu. One needs an online service and the other a screen that only an Xbox 360
  has, so neither did anything here.

## [1.3.0] - 2026-12-24

For Windows, macOS, Linux and the Steam Deck. The Linux and Steam Deck builds passed automated
checks but had not been played when this version came out.

### Performance

- All platforms: the busiest crowds run faster, because the two threads that handle the game's
  graphics commands do less repeated work. On the Windows laptop a crowd frame went from 13.1
  to 12.1 ms, or from 20.4 to 19.3 ms in its power-saving mode.
- Windows: the game's own code runs faster, because the compiler may now optimise how it reads
  and writes memory. A crowd frame went from 11.9 to 11.4 ms, or from 19.6 to 18.4 ms in
  power-saving mode.

### Controls

- **Controller layout**, a new row in the settings menu's Game tab: Auto, Xbox, PlayStation or
  Nintendo. Auto follows the controller that is plugged in and names it, and the game's prompts
  show its buttons.
- Every controller is now read by the position of its buttons. A Nintendo Switch Pro controller
  used to go by the letters, which put attack on the top button.
- The left stick moves through the in-game settings, as it does in the launcher.
- When a controller disconnects, another one that is already connected takes over.
- Closing the in-game settings with B no longer closes the Help & Options menu behind them too.

### Performance panel

- **Performance panel**, a new row in the settings menu's Game tab, on every platform. It adds
  CPU load, GPU load, memory and the time each part of the game takes to the frame graph that F6
  already showed. On a Mac or an iPad it also says how hot the system is. F6 turns it on and
  off too, and the choice is now remembered.

### Fixed

- The in-game settings menu is centred on screens taller than 16:9, such as a MacBook's. It
  used to sit to the right.

## [1.2.0] - 2026-12-22

The first release of Case Zero Recomp Forward: everything since v1.1.3. It is for Windows and
macOS; Linux and Steam Deck downloads will follow once this version has been tested there.

### Highlights

- **Faster crowds.** On the Windows laptop, drawing the scene once instead of twice took a
  crowd frame from 16.6 to 12.8 ms. On the Mac, preparing Metal
  commands on another thread, and a third frame ahead, took one from about 12 to about 8 ms.
- **Smoother motion.** Frames are timed to the screen's refresh, and the frame cap offers
  only rates your screen can show evenly.
- **The freeze on Apple Silicon is fixed.**
- **Chuck no longer smears** when the camera is close to him.
- **MetalFX upscaling and sharp Retina rendering** on Macs.
- **A new launcher and settings menu**, with mouse support and a guided install.

### Performance

- The console drew the scene in two halves, and the port repeated the work for each. It now
  draws it once. The Mac gains less: about 0.3 ms.
- Windows: the thread that reads the game's graphics commands no longer oversleeps. 20.0 to
  17.4 ms with a 75 fps cap.
- Windows: a frame that just misses the frame cap is shown at once instead of waiting for the
  next step. The slowest 1% of frames went from 21.0 to 17.3 ms.
- Windows: no more uneven frame rate on laptop processors with four or fewer performance
  cores. The slowest 1% went from 28-37 to 22-23 ms.
- macOS: Metal commands are encoded on another thread, and three frames are prepared at a
  time instead of two. The third adds up to one frame of input delay.
- macOS: waiting for the graphics no longer keeps a processor core busy, and about 1 GB less
  memory is used.
- All platforms: the game's own translated code is leaner. On the Mac its two main threads
  use 24% and 34% less processor time from the largest step of that work.
- All platforms: textures load on background threads, and each draw costs less.

### Display and frame pacing

- Frames are timed to the display wherever the graphics driver allows it, at caps that do
  not divide the refresh rate too. On a 144 Hz screen capped at 60 fps, uneven frames went
  from about 29% to 3%.
- The frame cap lists only rates that divide your screen's refresh rate. A saved cap that
  does not fit runs at the nearest one that does: 60 on a 144 Hz screen becomes 48. Your
  saved choice is kept for other screens.
- Changing the frame cap in the menu no longer leaves the pacing uneven until a restart.
- **F6** shows a live graph of frame pacing.
- The game opens on the screen its launcher was on.
- A saved resolution too large for the screen runs as the largest one that fits.

### Launcher and settings

- The launcher and the in-game settings show the same settings, in three tabs, and both take
  keyboard, controller and mouse.
- **Install the Game** opens a file window. You can also drop the package, or a folder that
  holds it, on the launcher. It accepts only this game and says why when it refuses a file.
- Exposure, which got darker as its number rose, is now Brightness. Your setting carries over.
- One press no longer moves a setting twice.
- If the game cannot start, a window says why.
- The launcher is sharp on high-resolution screens.

### macOS

- **MetalFX upscaling**: choose a lower resolution and have it upscaled to the window.
- The game draws at the full resolution of Retina and other high-density screens.
- Turning VSync off now works.
- The resolution list has the usual sizes, and the display modes are Window and Fullscreen.
- The app always uses the graphics driver inside it, so drivers installed with Homebrew no
  longer stop it from starting.
- Clicking the title bar no longer makes the window jump.
- If the graphics cannot start, the message gives advice for a Mac instead of telling you to
  update an AMD, Intel or NVIDIA driver.

### Fixed

- Apple Silicon: the game froze after a while, often when left idle.
- Chuck smeared across the screen when the camera was close to him. The cause was a rounding
  error in the translated code.
- 87 of the game's functions stopped one step short of their end after translation, including
  the one that clears memory.
- A crash at very high frame rates, seen on macOS.
- Held items could show another object's texture. Two causes are fixed, but nobody has yet
  confirmed it in play.

### Changed

- The project is now called **Case Zero Recomp Forward**. Downloads and folders are named
  `CaseZeroRecompForward`. The game's executable is still `cz_runtime`, and saves and
  settings stay where they were.
- The Mac app needs macOS 15 or later.
- The launcher, the first line of `cz_runtime.log` and `--diag` show the version.
- There are no plans to implement online functionality in this project. Online co-op stays
  with the original v1.1.3, and Join Co-op Game and Leaderboards are gone from the main menu.
- Achievements is gone from the main menu too. It opened a screen that only an Xbox 360 has,
  so it did nothing here.
- F9 bug reports are now for this project's GitHub issues.

## 1.1.3 and earlier

Released by wivi514. See the
[original releases](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp/releases).
