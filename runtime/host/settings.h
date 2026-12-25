// Persistent host graphics settings — the store behind the resurrected PC options
// screen (part 60).
//
// WHY THIS EXISTS. The title SHIPS a complete PC graphics menu (options_pc.txt in
// data/frontend/fecmn.big — Resolution, DisplayMode, VSync, Shadow and more, with
// every localization string present in str_en.bcs) but the 360 XEX compiled out the
// screen's verb handlers, so the settings the menu names have to live HERE and be
// applied by the host. This module is only the STORE: one struct, one file, one
// mutex. The appliers live where the state they touch lives — window.cpp polls the
// display mode on its own thread (SDL rule, gotcha 99), vk_renderer.cpp consults the
// render scale at init and the present-mode chooser reads vsync.
//
// ENV VARS WIN OVER THE FILE, always. Every one of these settings shadows an existing
// measurement arm (CZ_VK_RES, CZ_VK_SWAPCHAIN_FIFO, CZ_WINDOW_SIZE), and an A/B arm
// that a menu file can silently override is an A/B that cannot be trusted
// (docs/archive/part60-kickoff.md §5). The precedence is enforced at each CONSUMER — the
// consumer knows its own env var — and each consumer logs when it ignores the file.
//
// The file is deliberately human-readable key=value text so an operator can inspect
// or fix it without a tool, and unknown keys are preserved-by-ignoring rather than
// deleted: a settings file written by a NEWER build must survive an older one.
#pragma once

#include <cstdint>
#include <string>

enum class CzDisplayMode : int
{
    Windowed = 0,     // what every run before part 60 was
    Borderless = 1,   // SDL_WINDOW_FULLSCREEN_DESKTOP ("windowed fullscreen")
    Fullscreen = 2,   // SDL_WINDOW_FULLSCREEN, at the desktop display mode
};

// Load the settings file (missing file = defaults, not an error) and remember the
// path for every later Settings_Save(). Called once from main.cpp, after the save
// root exists and BEFORE Host_WindowInit — the display mode is a window-creation
// decision (part 54's note: SDL_WINDOW_VULKAN and fullscreen are creation-time).
void Settings_Load(const std::string& path);

// Write the current values back to the loaded path. Called by every setter, so a
// crash between "changed in the menu" and "process exit" loses nothing.
void Settings_Save();

CzDisplayMode Settings_DisplayMode();
// How many display modes the row offers. 3 everywhere except macOS, where it is 2:
// WINDOW and FULLSCREEN, the latter stored as Borderless (SDL's desktop fullscreen —
// the macOS fullscreen Space). macOS has no exclusive mode to give a third value
// meaning, and SDL_WINDOW_FULLSCREEN there was broken in three ways (measured
// 2026-12-16 on an M4 Pro MacBook): each switch blocked the window thread for seconds
// in the Space animation so queued presses landed out of order, the drawable read the
// whole 2294x1490 panel while the layer stayed 1438/1232 so the swapchain rebuilt
// every frame (631 rebuilds in a minute), and the display read in points emptied the
// Resolution list. A stored Fullscreen loads as Borderless there.
int Settings_DisplayModeCount();
// The display mode's name for the panels, in the UI language: on macOS Borderless
// is called FULLSCREEN, since it is the only fullscreen offered.
const char* Settings_DisplayModeName(CzDisplayMode m);
uint32_t      Settings_RenderScale();   // LEGACY view of the internal res: round(H/720).
                                        // Kept for the shadow-tier footer and the parked
                                        // guest-screen arm; new code reads Settings_InternalRes
bool          Settings_VSync();
int           Settings_ShadowTier();    // 0=low 1=medium 2=high
int           Settings_Msaa();          // EDRAM sample count (part 108): 0 = off,
                                        // 2 (the part-93 default), 4. NEXT LAUNCH
                                        // only — the persistent EDRAM is one image
                                        // and every pipeline states its count.
                                        // CZ_VK_MSAA (the dev arm) wins over this.
int           Settings_FpsCap();        // 0=OFF (the 500 ceiling that never binds),
                                        // else 30/60/90/120/240/480
int           Settings_Fov();           // FIELD OF VIEW (part 61): degrees of
                                        // ADJUSTMENT from the game's own camera,
                                        // -10..+30 in steps of 1; 0 = OG, the
                                        // default and the bit-identical control
// EXPOSURE (2026-09-23, operator's spec: default 2.5, 1.0..5.0 in steps of 0.5).
// Stored in TENTHS so the whole store stays integer key=value text.
//
// It scales the luminance handed to the title's own auto-exposure controller, which
// drives the exposure the other way: a LARGER value reports more light and settles the
// picture DARKER. It exists because no single value is right everywhere — the operator
// preferred ~3.0 in daylight while the 19:00 safehouse that was verified in part 120
// wants ~1.0, and that incompatibility is measured, not assumed (phase5-notes §6fe §8).
// Until the underlying defect is found — our scene carries about half the luminance the
// engine expects, concentrated in the highlights — this is the player's control over
// the trade. Applies LIVE; CZ_VK_LUM_SCALE and CZ_VK_LUM_SCALE_FILE win over it.
int           Settings_ExposureX10();       // 10..50, step 5; 25 = the 2.5 default
void          Settings_SetExposureX10(int); // clamped and snapped to the step

// ZOMBIE DETAIL (2026-10-08, operator's spec: default 2.0, up to 5.0). The crowd
// renderer's LOD quality scale, which the 360 left at 1.0: Q multiplies how many zombies
// get each model and divides the on-screen size each model needs, so 2.0 is twice the
// close-model count at twice the distance (cpu/crowd_lod.cpp has the derivation).
// Stored in TENTHS like EXPOSURE. 0.5..5.0 step 0.5; 1.0 is the title's own. Applies
// LIVE; CZ_CROWD_LOD wins over it.
int           Settings_CrowdLodX10();       // 5..50, step 5; default 20 (2.0), 10 on
                                            // the Deck build (CZ_DECK_DEFAULTS)
void          Settings_SetCrowdLodX10(int); // clamped and snapped to the step

// WORLD DETAIL (default 1.0, the title's own value). Scales every static-geometry LOD
// switch distance — when a building, a rooftop
// prop or a sign's lettering streams in its detailed version (cpu/world_lod.cpp has the
// derivation). Tenths, 1.0..4.0 step 0.5. Applies LIVE; CZ_WORLD_LOD wins over it.
int           Settings_WorldLodX10();       // 10..40, step 5; default 10 (1.0)
void          Settings_SetWorldLodX10(int); // clamped and snapped to the step

// SHADOW BIAS (2026-10-10, operator-verified at 0.25). Scales the title's per-cascade
// shadow depth bias (pixel constant c47.xyz, `gShadowMapPackedParams[3]` in DR2 PC's
// shaders). The title's own value eats the shadow a thin caster throws on the surface it
// is attached to (an awning on its wall) until the camera is close. Hundredths,
// 0.25..1.00 step 0.25; 1.00 is the title's own, 0.25 the default. Applies LIVE;
// CZ_SHADOW_BIAS wins over it (gpu/vk_renderer.cpp, ShadowBiasFactorThisFrame).
int           Settings_ShadowBiasX100();       // 25..100, step 25; default 25
// METALFX (macOS): upscale the finished frame with MetalFX's spatial scaler instead of
// the bilinear blit whenever the window is larger than the internal resolution. The
// panel offers the row only where MetalFX can run (VkRenderer_MetalFxAvailable);
// applies LIVE; CZ_VK_METALFX=0/1 wins over it. Default off.
//   0 OFF, 1 ON (renders at the Resolution row's choice). While it is ON a windowed
//   window keeps its size when a resolution is applied, so there is something to upscale
//   into (gpu/vk_renderer.cpp, the live apply). QUALITY / BALANCED / PERFORMANCE presets
//   (render scales of 1/1.5, 1/1.7, 1/2 of the window) were removed 2026-12-18: MetalFX's
//   spatial scaler has no quality setting of its own, and choosing the resolution is the
//   same control with familiar numbers. A saved 2..4 loads as ON.
bool          Settings_MetalFx();        // mode != 0
int           Settings_MetalFxMode();    // 0..1
// The mode's name for log lines (English, upper case): OFF or ON. The panel uses UiText
// for its own labels.
const char*   Settings_MetalFxModeName(int mode);
void          Settings_SetMetalFxMode(int mode);
void          Settings_SetShadowBiasX100(int); // clamped and snapped to the step

int           Settings_RtShadows();     // RT tier (part 64): 0 = none (the raster
                                        // cascade), 1/2/3 = RT LOW/MEDIUM/HIGH.
                                        // Env CZ_VK_RT_SHADOWS wins over this.
                                        // NON-ZERO REPLACES the raster shadow — the
                                        // operator's spec: one SHADOW row whose RT
                                        // values remove the normal shadow rather
                                        // than adding to it.
// The single SHADOW row the panel shows (operator revision, part 64): index 0..5 =
// LOW / MEDIUM / HIGH / RT LOW / RT MEDIUM / RT HIGH, derived from the two stored
// values above so an existing cz_settings.txt keeps its meaning.
int           Settings_ShadowRow();
void          Settings_SetShadowRow(int row);
int           Settings_Aspect();        // LEGACY: 1 when the internal res is wider than
                                        // 16:9. Derived; new code reads Settings_InternalRes

// THE INTERNAL RESOLUTION (part 60, operator revision 3). The store carries an
// explicit WIDTH x HEIGHT instead of a scale+aspect pair, because the menu now
// lists the DISPLAY'S OWN MODES (the operator: "show all resolution compatible
// with the player monitor" — 1920x1080 and friends, which no integer multiple of
// 1280x720 can express). The renderer scales RATIONALLY: Y by H/720, X by W/1280,
// both TRUNCATING (gotcha 373's overrun guarantee holds for any fixed rational).
// Valid: any height from 720 to 2880 (the rational converters do not care whether
// H/720 is "nice" — 900 works as well as 1080), width even, at least 16:10 for the
// height (part 108: 16:10 renders as NARROW MODE — the world vert-plus inside a
// widened game frustum, the UI letterboxed at full width — the mirror of 21:9's wide
// mode; 4:3 and 5:4 stay refused), and at most 6880 wide. Legacy render_scale/aspect keys still load and are
// converted, so an existing cz_settings.txt keeps its meaning.
bool Settings_ValidInternalRes(uint32_t w, uint32_t h);
// THE STANDARD RESOLUTION LADDER: the familiar 16:9, 16:10 and 21:9 sizes, ordered by
// height then width. The launcher cycles it; on macOS the in-game Resolution row uses it
// too (the display's own mode list there is the "looks like" scaled sizes, which never
// include 1280x720 and hold odd sizes like 2294x1432), and the MetalFX presets snap to
// it. Not every entry is valid on every display: filter with Settings_ValidInternalRes
// and the display's size.
extern const uint32_t kStandardRes[][2];
extern const int kStandardResCount;
// THE LARGEST RESOLUTION A SCREEN CAN SHOW, for a saved one that does not fit it. A
// saved size that fits comes back unchanged; one that is too wide or too tall becomes the
// screen's own size, or, when the renderer cannot produce that (a 4:3 or 5:4 screen), the
// largest kStandardRes entry that fits. 1280x720 is the floor. An unknown screen (0x0)
// changes nothing. The renderer runs this at boot and both menus show it, so what a row
// says is what is running. The file is not rewritten: on the larger screen the saved
// size comes back.
void Settings_FitInternalRes(uint32_t& w, uint32_t& h, uint32_t screenW, uint32_t screenH);
void Settings_InternalRes(uint32_t& w, uint32_t& h);
void Settings_SetInternalRes(uint32_t w, uint32_t h);

void Settings_SetDisplayMode(CzDisplayMode m);
void Settings_SetRenderScale(uint32_t s);
void Settings_SetVSync(bool on);
void Settings_SetShadowTier(int tier);
void Settings_SetMsaa(int n);            // 0/2/4 only; anything else is ignored
void Settings_SetFpsCap(int fps);
void Settings_SetFov(int deg);

// THE MOUSE (part 91). The census found no usable PC input in the 360 package —
// leftovers only (a MOUSE SENSITIVITY row in options_pc.txt, `always_show_mouse` in
// the image, handlers compiled out per part 60's verb-hash proof) and zero KB/M
// prompt icons — so the mouse is host-made: window.cpp turns relative deltas into
// right-stick camera (LMB=X, RMB=RT, MMB=Y, X1/X2=LB/RB). ALWAYS ON by operator
// instruction (the release session): the ON/OFF row cost a keyboard player a trip
// into Visuals before their mouse worked at all, and a pad player is unaffected
// anyway — capture still requires keyboard focus and releases for every panel,
// and touching the pad flips the prompts back (the device-follow). The old
// mouse_cam settings key is ignored if present in an existing file.
int  Settings_MouseSens();    // 1..10, default 5
void Settings_SetMouseSens(int s);

// SUBTITLE/UI LANGUAGE (part 99): the Xbox console-language ID both HLE sites
// (ExGetXConfigSetting 3/9 and XGetLanguage) answer with. The disc ships six
// banks — 1=en 2=ja 4=fr 5=es 6=it 7=ko — and the setter clamps to those. Read
// ONCE by the guest at boot (A1), so only the launcher offers it; a live in-game
// row would silently not apply. CZ_LANGUAGE=N (dev arm) wins over this.
int  Settings_Language();
void Settings_SetLanguage(int id);

// SKIP INTRO LOGOS (part 99): jump the boot straight from Startup to FrontEnd,
// past the LegalScreen (Capcom / Blue Castle / Dolby) and BCGIntro states — the
// hook is cpu/boot_skip.cpp. Default OFF: they are legal notices, so the skip is
// opt-in. Read once at boot; the launcher is its home. CZ_SKIP_INTRO=1|0 (dev
// arm) wins over this.
bool Settings_SkipIntroLogos();
void Settings_SetSkipIntroLogos(bool on);

// PERFORMANCE PANEL: the frame graph with the CPU, GPU, memory and heat readings
// (host/pacing_graph.h). F6 is the same switch; the row is for a machine with no keyboard.
bool Settings_PerfPanel();
void Settings_SetPerfPanel(bool on);
// Which corner it sits in, whether the readings are under the graph or beside it, and how
// solid its background is, in percent. The text and the graph are always solid.
enum class CzPanelCorner : int { TopLeft = 0, TopRight = 1, BottomLeft = 2, BottomRight = 3 };
CzPanelCorner Settings_PerfPanelCorner();
void Settings_SetPerfPanelCorner(CzPanelCorner corner);
bool Settings_PerfPanelWide();
void Settings_SetPerfPanelWide(bool wide);
constexpr int kPerfPanelOpacity[] = { 50, 70, 100 };
int Settings_PerfPanelOpacity();
void Settings_SetPerfPanelOpacity(int percent);   // one of kPerfPanelOpacity

// CONTROLLER LAYOUT: whose names and shapes the button prompts carry. It never moves a
// button: every pad is read by position (host/window.cpp, ReadPadsByPosition). AUTO takes
// what SDL says about the pad that is plugged in (Host_PadLayout); the other three are for
// pads that do not say what they are, such as an 8BitDo with Nintendo's lettering.
enum class CzPadLayout : int { Auto = 0, Xbox = 1, PlayStation = 2, Nintendo = 3 };
CzPadLayout Settings_PadLayout();
void Settings_SetPadLayout(CzPadLayout layout);
const char* Settings_PadLayoutName(CzPadLayout layout);
void Settings_SetRtShadows(int tier);
void Settings_SetAspect(int aspect);

// The live-apply seam for the display mode: window.cpp polls this from its own
// thread each loop and applies + clears it. Returns -1 when nothing is pending.
// (A direct SDL call from the guest thread that runs the menu verb would violate
// the one-thread rule that window.cpp exists to keep.)
int  Settings_ConsumePendingDisplayMode();

// The HOST-RENDERED settings panel (part 60's pivot). The shipped PC options
// screen turned out to be a shell — layout and strings present, every behavior
// (input, focus, exit handshake) compiled out of the 360 XEX — so the menu the
// operator asked for is drawn by the host over the game's own options hub and
// driven from the pad seam. This state lives HERE because both sides need it:
// window.cpp draws it, the guest-side input pump mutates it. Where the player is in it (tab,
// row, a resolution not applied yet) is SettingsMenu's (host/settings_menu.h).
bool Settings_OverlayVisible();
void Settings_SetOverlayVisible(bool on);

// WHAT A FRESH INSTALL HAS, for the menu's reset key and its "DEFAULT ..." line. Differs
// on the Steam Deck build (settings.cpp's State).
struct CzSettingsDefaults
{
    CzDisplayMode displayMode;
    uint32_t resW, resH;
    bool vsync;
    int shadowTier, msaa, fpsCap, fov, exposureX10, crowdLodX10, worldLodX10,
        shadowBiasX100, metalfx, mouseSens, language;
    bool skipIntroLogos;
    CzPadLayout padLayout;
    bool perfPanel;
    CzPanelCorner perfPanelCorner;
    bool perfPanelWide;
    int perfPanelOpacity;
};
CzSettingsDefaults Settings_Defaults();

// What the file said when it was last loaded, for the two settings the title reads once
// while booting. A later change to either applies at the next launch, and the in-game
// menu compares against these to say so.
int  Settings_BootLanguage();
bool Settings_BootSkipIntroLogos();
