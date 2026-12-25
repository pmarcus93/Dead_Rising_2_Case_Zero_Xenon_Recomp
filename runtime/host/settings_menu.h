#pragma once
// THE SETTINGS MENU: one list of rows, shown by both the launcher and the in-game panel.
//
// WHY ONE LIST. The two menus were written separately and drifted: the launcher had ten
// rows and the panel twelve, the same setting had two names (FPS CAP / FRAME CAP), and
// FIELD OF VIEW went 0..20 in steps of 5 in one and -10..+30 in steps of 1 in the other,
// so opening the launcher and pressing right on a saved +30 cut it to +20. Here a row's
// name, range, step, default, help text and "what is it running at" exist once.
//
// WHAT IS IN HERE. The rows (settings_menu.cpp), and where they are drawn and clicked
// (settings_menu_draw.cpp). Both are plain computation over the settings store: no SDL, no
// Vulkan, no guest memory, so tools/settings_menu_test.cpp drives the whole menu without a
// window. The two front ends do the rest:
//   * the launcher (host/window.cpp, Host_RunLauncher) on the main thread;
//   * the in-game panel: cpu/pc_options.cpp presses its buttons on the guest thread that
//     polls the pad, host/window.cpp draws it and turns the mouse into actions.
//
// Rows are drawn with the 5x7 font (host/ui_font.h) in the SUBTITLES row's language.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "settings.h"

namespace SettingsMenu
{
// Buttons are XInput's bits, because the in-game panel receives the guest's pad word. The
// keyboard is mapped onto them (NativeKbm_PanelKeyLevel; the launcher's own table).
enum Button : uint32_t
{
    kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008,
    kStart = 0x0010,
    kLB = 0x0100,   // previous tab, Q
    kRB = 0x0200,   // next tab, E
    kA = 0x1000,    // Enter
    kB = 0x2000,    // Esc
    kX = 0x4000,    // X: applies a pending resolution, as it always did
    kY = 0x8000,    // R: puts the row back to its default
};

// The button a key stands for, 0 for none: arrows, Enter or Space = A, Esc = B, X, R = Y,
// Q / E = LB / RB. `vk` is a Windows virtual-key code, on every platform.
uint32_t ButtonForKey(uint16_t vk);

// What is printed on the pad where the Xbox pad has this button (kA, kB, kY, kLB, kRB).
// PlayStation's shapes are characters of the font (host/ui_font.h).
const char* PadButtonName(uint32_t button, CzPadLayout layout);

enum class Tab : int { Display, Graphics, Game, Count };

enum class Row : int
{
    Resolution, DisplayMode, VSync, FrameCap, FieldOfView, MetalFx,
    Shadows, ShadowBias, Msaa, Brightness, ZombieDetail, WorldDetail,
    PadLayout, MouseSensitivity, Subtitles, SkipIntroLogos, PerfPanel,
    PerfPanelCorner, PerfPanelLayout, PerfPanelOpacity,
    Count   // also "no row": the player is on the tabs
};

// What the menu has to know about the machine it is on. Filled by the front end.
struct Machine
{
    bool inGame = false;         // the panel; false = the launcher
    bool padPrompts = false;     // name pad buttons rather than keys
    CzPadLayout padLayout = CzPadLayout::Xbox;   // and whose: Host_PadLayout(), never Auto
    CzPadLayout padDetected = CzPadLayout::Auto; // the pad plugged in; Auto = none
    uint32_t screenW = 0, screenH = 0;                    // 0 = unknown
    std::vector<std::pair<uint32_t, uint32_t>> sizes;     // the Resolution row's list
    uint64_t refreshNs = 0;      // the screen's refresh period (host/refresh_caps.h)
    uint32_t runningW = 0, runningH = 0;                  // 0 in the launcher
    int runningMsaa = 0;         // sample count this run renders with, 0 in the launcher
    bool metalFx = false;        // offer the METALFX row (macOS)
    bool rayTracing = false;     // offer the RT shadow values (parked, normally false)
};

// Where the player is. The tabs are one more stop in the list, above the first row, so
// the arrows alone reach every setting; the menu opens there, because that is where a
// player sees that there are sections. `pending` is a resolution stepped to in game and
// not applied yet.
struct Cursor
{
    Tab tab = Tab::Display;
    int row = kOnTabs;           // index into Rows(tab)
    static constexpr int kOnTabs = -1;
    uint32_t pendingW = 0, pendingH = 0;
    bool quitAsked = false;      // the launcher: a pad's B was pressed once
};

std::vector<Row> Rows(Tab tab, const Machine& m);
Row Selected(const Machine& m, const Cursor& c);
const char* RowName(Row r);      // a fixed English name for log lines

// What a row looks like now.
struct View
{
    const char* label = "";
    std::string value;
    const char* tag = nullptr;        // NOT APPLIED / NEXT LAUNCH / LOCKED
    bool canLeft = false, canRight = false;
    bool sub = false;                 // belongs to the row above it: indented
    bool idle = false;                // and that row is off: grey, and it cannot be changed
    std::string help, detail;         // the two lines under the list
};
View Look(Row r, const Machine& m, const Cursor& c);

// What a press did, for the front end to act on.
struct Outcome
{
    Row changed = Row::Count;    // this row's saved value changed
    uint32_t applyW = 0, applyH = 0;   // the resolution to hand to the renderer
    bool close = false;          // B / Esc
    bool primary = false;        // the launcher's main button: PLAY, or install
};
Outcome Press(uint32_t button, const Machine& m, Cursor& c);

// Whether holding a direction on this row repeats: only ladders. A list that wraps
// (window mode, on/off, language) takes one step per press, because repeating it only
// spins through the same few values, and a display-mode change can block the window
// thread long enough for a tap to look like a hold.
bool Repeats(Row r, const Machine& m);

// TURNS "HELD" INTO "PRESSED": an edge, then after 400 ms a repeat every 100 ms while a
// direction stays down. `debounceMs` drops an edge that follows another too closely.
class Repeater
{
public:
    explicit Repeater(uint32_t debounceMs = 0) : debounceMs_(debounceMs) {}
    uint32_t Update(uint32_t held, uint64_t nowMs, bool leftRightRepeats);
    // Everything held right now is old news until it is released: the press that opened
    // the menu must not act in it.
    void Swallow();

    static constexpr uint32_t kDelayMs = 400, kPeriodMs = 100;

private:
    uint32_t debounceMs_;
    uint32_t prev_ = 0;
    uint64_t lastEdge_ = 0;
    uint64_t next_ = UINT64_MAX;
};

// The left stick as a D-pad, one axis at a time: `held` with this axis brought up to date.
// `less` and `more` are the buttons for its negative and positive ends. A direction is
// entered at about 3/4 deflection and left below 1/4, because with a single threshold a
// stick resting near it chatters.
uint32_t StickDirections(uint32_t held, int value, uint32_t less, uint32_t more);

// The other direction: the press that closed the panel must not act in the game. The panel
// closes on the way down, so for as long as that finger rests the game would find a button
// it had not seen before, and B backed out of the Options menu too.
class HeldOver
{
public:
    // Call on every poll with what is held; returns the part the game must not see.
    uint32_t Update(uint32_t held, bool panelUp);

private:
    std::atomic<uint32_t> hidden_{ 0 };      // the title polls from more than one thread
};

// ---- drawing and the mouse -------------------------------------------------------

struct Fill
{
    int x, y, w, h;
    uint8_t r, g, b, a;
};

// Something the pointer can do. Hovering a row selects it; the rest needs a click.
struct Action
{
    int row = -1;                // select this row first
    int tab = -1;                // switch to this tab
    uint32_t button = 0;         // then press this
};

struct Target
{
    Action action;
    int x, y, w, h;
};

struct Picture
{
    int x = 0, y = 0, w = 0, h = 0;   // the menu's own rectangle on the canvas
    std::vector<Fill> fills;          // back to front
    std::vector<Target> targets;      // a later one lies on top of an earlier one
    std::vector<std::string> overflow;   // text that did not fit, for the test
};

// The in-game panel, centred on a canvas (1280x720 for the swapchain overlay).
Picture DrawPanel(const Machine& m, const Cursor& c, int canvasW, int canvasH);

// The launcher's big box: PLAY, or how to install, or why that failed, or a progress bar.
struct LauncherBox
{
    enum Kind { Play, Install, Problem, Busy } kind = Play;
    std::string title, line, line2;   // Play and Install fill these in themselves
    float progress = 0.0f;            // Busy
};
constexpr int kLauncherRows = 8;       // of the longest tab: the launcher's height is fixed
constexpr int kLauncherW = 720, kLauncherH = 326 + kLauncherRows * 34;
Picture DrawLauncher(const Machine& m, const Cursor& c, const LauncherBox& box);

// What lies under the pointer, if anything.
bool Hit(const Picture& p, int x, int y, Action& out);
// The pointer moved onto (click = false) or was pressed on (click = true) an action.
Outcome Point(const Action& a, bool click, const Machine& m, Cursor& c);
// One wheel notch over an action's row; up is right, towards more.
Outcome Wheel(const Action& a, int notches, const Machine& m, Cursor& c);

// ---- the in-game panel's shared state ---------------------------------------------
// The guest thread moves the cursor, the renderer thread draws it and the window thread
// hit-tests the mouse against it, so it lives here behind a lock. Mouse input is queued
// and applied by the guest thread's pump, which stays the only writer.
Cursor PanelCursor();
void SetPanelCursor(const Cursor& c);

struct PanelInput
{
    enum Kind { Hover, Click, WheelNotch } kind;
    Action action;
    int notches = 0;
};
void QueuePanelInput(const PanelInput& in);
std::vector<PanelInput> TakePanelInput();
// Opening or closing the panel: back to the tabs, nothing pending, queue emptied.
void ResetPanel();
} // namespace SettingsMenu
