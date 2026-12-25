// The persistent-settings store. See settings.h for why it exists and the
// env-wins rule its consumers enforce.

#include "settings.h"
#include "settings_menu.h"
#include "ui_strings.h"

#include <iterator>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace
{

struct State
{
    // THE STEAM DECK VARIANT (CZ_DECK=ON; v1.0.2-steamdeck by hand, scripted for v1.1.0).
    // Every Deck model — LCD and OLED — has a 1280x800 panel, so that is the shipped
    // default here rather than the desktop build's 1280x720 windowed one, and the
    // window is fullscreen-desktop because a Deck has no desktop to be a window on.
    // 1280x800 is exactly the narrowest aspect Settings_ValidInternalRes admits
    // (w*10 >= h*16), so it is a rung the panel and the launcher ladder already offer
    // on this hardware, not a new special case.
    //
    // These are DEFAULTS, not pins — the Deck artifact's cz_defaults.env carries the
    // pin (CZ_VK_RES=1280x800), which wins over a migrated settings file.
#ifdef CZ_DECK_DEFAULTS
    CzDisplayMode displayMode = CzDisplayMode::Borderless;
    uint32_t resW = 1280, resH = 800;   // the INTERNAL resolution (primary since rev 3)
#elif defined(CZ_IOS_DEFAULTS)
    CzDisplayMode displayMode = CzDisplayMode::Borderless;
    uint32_t resW = 1280, resH = 720;   // the INTERNAL resolution (primary since rev 3)
#else
    CzDisplayMode displayMode = CzDisplayMode::Windowed;
    uint32_t resW = 1280, resH = 720;   // the INTERNAL resolution (primary since rev 3)
#endif
    uint32_t renderScale = 1;           // legacy mirror, kept in sync for old readers
    bool vsync = false;         // false = MAILBOX (the part-54 default), true = FIFO
    int shadowTier = 2;         // the title rendered at full shadow resolution until now
#ifdef CZ_IOS_DEFAULTS
    int msaa = 0;               // a fanless tablet: no MSAA, and a 30 fps cap below
#else
    int msaa = 2;               // EDRAM sample count: 0 = off (single-sample), 2, 4.
                                // The part-93 default is 2x. Applies at the NEXT
                                // LAUNCH (the persistent EDRAM is one image and every
                                // pipeline states its count); CZ_VK_MSAA wins (part 108).
#endif
#ifdef CZ_IOS_DEFAULTS
    int fpsCap = 30;
#else
    int fpsCap = 0;             // 0 = OFF, i.e. the part-54 500-ceiling that never binds
#endif
    int fov = 0;                // degrees of fov adjustment, -10..+30; 0 = OG (part 61)
    int aspect = 0;             // 0 = 16:9 (the title's own), 1 = 21:9 (part 60 wide mode)
    int rtShadows = 0;          // 0 = none (default), 1/2/3 = RT LOW/MED/HIGH.
                                // Non-zero REPLACES the raster cascade (part 64,
                                // operator's spec).
    int exposureX10 = 25;       // EXPOSURE, in tenths: 10..50 step 5, default 2.5
                                // (operator's spec, 2026-09-23). Scales the luminance
                                // reported to the title's auto-exposure controller, so
                                // a LARGER value settles the picture DARKER. No single
                                // value is right everywhere — see settings.h and
                                // phase5-notes §6fe §8 for why this is a player choice
                                // and not a constant.
    // ZOMBIE DETAIL, in tenths: 5..50 step 5 (operator's spec, 2026-10-08). The crowd
    // LOD scale; the title's own is 1.0 (cpu/crowd_lod.cpp). 2.0 on the desktop, 1.0 on
    // the Deck "for performance reason" — twice the close-model zombies is twice their
    // draws, and the Deck is the GPU that cannot spare them. A setting the player has
    // saved wins over either default.
#if defined(CZ_DECK_DEFAULTS) || defined(CZ_IOS_DEFAULTS)
    int crowdLodX10 = 10;
#else
    int crowdLodX10 = 20;
#endif
    // WORLD DETAIL, in tenths: 10..40 step 5. The title's own scale is 1.0
    // (cpu/world_lod.cpp), now the default on every platform.
    int worldLodX10 = 10;
    // SHADOW BIAS, in hundredths: 25..100 step 25 (2026-10-10). The scale on the title's
    // per-cascade shadow depth bias; 100 is the title's own. 25 everywhere, the Deck
    // included: it changes one multiply per constant copy and costs nothing.
    int shadowBiasX100 = 25;
    int metalfx = 0;            // macOS: 0 off, 1 on
    int mouseSens = 5;          // 1..10, the panel's MOUSE SENS row. The mouse
                                // CAMERA itself is always on now (settings.h).
    int language = 1;           // Xbox console-language ID (1=en 2=ja 4=fr 5=es
                                // 6=it 7=ko — the six banks the disc carries).
                                // Read ONCE at boot by the two HLE sites, so the
                                // launcher (pre-boot) is its home (part 99).
    bool skipIntroLogos = false; // skip LegalScreen/BCGIntro at boot (part 99).
                                 // OFF by default: they are legal notices.
    CzPadLayout padLayout = CzPadLayout::Auto;
    bool perfPanel = false;
    CzPanelCorner perfPanelCorner = CzPanelCorner::TopLeft;
    bool perfPanelWide = false;
    int perfPanelOpacity = 100;
};

// The frame cap: 0 (OFF) or 20..500 fps. Until 2026-12-21 a set (30 60 90 120 240 480);
// the menu now offers the screen's own divisors (host/refresh_caps.h: 144 Hz -> 144, 72,
// 48, 36, 29, 24, 21 as saved), and any saved value is snapped to the current screen's
// nearest divisor at runtime (gpu/vd.cpp), so the file may hold any whole number in the
// range. Outside it is clamped to OFF loudly, as before.
bool ValidFpsCap(long v)
{
    return v == 0 || (v >= 20 && v <= 500);
}

std::mutex g_mutex;
State g_state;
std::string g_path;
int g_bootLanguage = 1;          // see Settings_BootLanguage
bool g_bootSkipIntroLogos = false;

// -1 = nothing pending. Written by Settings_SetDisplayMode from whichever guest
// thread runs the menu verb, consumed by the window thread's loop.
std::atomic<int> g_pendingDisplayMode{ -1 };

void SaveLocked()
{
    if (g_path.empty())
        return;
    FILE* f = fopen(g_path.c_str(), "w");
    if (!f)
    {
        // Loudly: a menu whose changes silently do not survive a restart is the
        // gamma slider all over again.
        fprintf(stderr, "[settings] COULD NOT WRITE %s — changes will not survive "
                        "a restart\n", g_path.c_str());
        return;
    }
    fprintf(f,
            "# Dead Rising 2: Case Zero — graphics settings (Case Zero Recomp Forward).\n"
            "# Written by the in-game PC Settings screen; safe to edit by hand.\n"
            "# Env vars (CZ_VK_RES, CZ_VK_SWAPCHAIN_FIFO, ...) always win over this file.\n"
            "display_mode=%d\n"     // 0 windowed, 1 borderless, 2 fullscreen
            "res_w=%u\n"            // internal render resolution (primary)
            "res_h=%u\n"
            "render_scale=%u\n"     // legacy mirror: round(res_h/720), for old builds
            "vsync=%d\n"
            "shadow_tier=%d\n"     // 0 low, 1 medium, 2 high
            "msaa=%d\n"            // 0 off, 2, 4 — next launch; CZ_VK_MSAA wins
            "fps_cap=%d\n"         // 0 = off, else 20..500, snapped to the screen's refresh/n
            "fov=%d\n"             // field-of-view adjustment in degrees, -10..+30, 0 = OG
            "aspect=%d\n"          // 0 = 16:9, 1 = 21:9 (applies at next launch)
            "rt_shadows=%d\n"     // 0 = OG, 1 = RT LOW (needs a ray-query device)
            "exposure_x10=%d\n"   // EXPOSURE in tenths: 10..50 step 5, 25 = 2.5
            "crowd_lod_x10=%d\n"  // ZOMBIE DETAIL in tenths: 5..50 step 5, 20 = 2.0
            "world_lod_x10=%d\n"  // WORLD DETAIL in tenths: 10..40 step 5
            "shadow_bias_x100=%d\n" // SHADOW BIAS in hundredths: 25..100 step 25, 100 = OG
            "mouse_sens=%d\n"     // 1..10
            "language=%d\n"       // Xbox ID: 1=en 2=ja 4=fr 5=es 6=it 7=ko
            "skip_intro_logos=%d\n" // 1 = jump straight to the title screen
            "metalfx=%d\n"       // macOS: 0 off, 1 on
            "controller_layout=%d\n" // 0 auto, 1 Xbox, 2 PlayStation, 3 Nintendo
            "perf_panel=%d\n"       // 1 = the frame graph and the CPU/GPU readings (F6)
            "perf_panel_corner=%d\n" // 0 top left, 1 top right, 2 bottom left, 3 bottom right
            "perf_panel_wide=%d\n"   // 1 = the readings beside the graph, 0 = under it
            "perf_panel_opacity=%d\n", // its background: 50, 70 or 100 percent
            int(g_state.displayMode), g_state.resW, g_state.resH, g_state.renderScale,
            g_state.vsync ? 1 : 0, g_state.shadowTier, g_state.msaa, g_state.fpsCap,
            g_state.fov, g_state.aspect, g_state.rtShadows, g_state.exposureX10,
            g_state.crowdLodX10, g_state.worldLodX10, g_state.shadowBiasX100,
            g_state.mouseSens,
            g_state.language, g_state.skipIntroLogos ? 1 : 0, g_state.metalfx,
            int(g_state.padLayout), g_state.perfPanel ? 1 : 0,
            int(g_state.perfPanelCorner), g_state.perfPanelWide ? 1 : 0,
            g_state.perfPanelOpacity);
    fclose(f);
}

} // namespace

static void LoadLocked(const std::string& path);

void Settings_Load(const std::string& path)
{
    // CZ_TEST_PANEL=1 — open the settings panel immediately, headlessly: the
    // presentation repro for "the row shows 720p at open while the store says
    // otherwise". Display-only; no input needed.
    if (getenv("CZ_TEST_PANEL"))
        Settings_SetOverlayVisible(true);
    std::lock_guard<std::mutex> lock(g_mutex);
    LoadLocked(path);
    g_bootLanguage = g_state.language;
    g_bootSkipIntroLogos = g_state.skipIntroLogos;
}

static void LoadLocked(const std::string& path)
{
    // CZ_SETTINGS_FILE=path — read AND write this file instead of the player's. A
    // measurement arm: A/B runs need fixed settings (VSync, MSAA, detail), and
    // editing the player's own file for them and restoring it after is how a
    // crashed run leaves someone playing on bench settings.
    const char* override = getenv("CZ_SETTINGS_FILE");
    g_path = override && *override ? override : path;
    if (override && *override)
        fprintf(stderr, "[settings] CZ_SETTINGS_FILE: using %s instead of %s\n",
                g_path.c_str(), path.c_str());
    FILE* f = fopen(g_path.c_str(), "r");
    if (!f)
    {
        // Printed FROM the defaults rather than as a fixed string: this line said
        // "windowed, 1280x720" whatever the build's defaults were, and the Deck
        // variant would have had it stating the wrong resolution on the one run
        // where the player has nothing else to read.
        static const char* const kModeName[4] = { "windowed", "borderless fullscreen",
                                                  "fullscreen", "?" };
        fprintf(stderr, "[settings] no %s yet — using defaults (%s, %ux%u, "
                        "vsync off, shadow high)\n", g_path.c_str(),
                kModeName[unsigned(g_state.displayMode) & 3], g_state.resW, g_state.resH);
        return;
    }
    char line[256];
    bool sawResWH = false;
    uint32_t legacyScale = 0;
    int legacyAspect = -1;
    while (fgets(line, sizeof(line), f))
    {
        if (line[0] == '#')
            continue;
        char* eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        const char* key = line;
        const long v = strtol(eq + 1, nullptr, 10);
        if (!strcmp(key, "display_mode") && v >= 0 && v <= 2)
            g_state.displayMode = CzDisplayMode(v < Settings_DisplayModeCount() ? v : 1);
        else if (!strcmp(key, "res_w") && v > 0)
        {
            g_state.resW = uint32_t(v);
            sawResWH = true;
        }
        else if (!strcmp(key, "res_h") && v > 0)
        {
            g_state.resH = uint32_t(v);
            sawResWH = true;
        }
        else if (!strcmp(key, "render_scale") && v >= 1 && v <= 4)
            legacyScale = uint32_t(v);
        else if (!strcmp(key, "vsync"))
            g_state.vsync = v != 0;
        else if (!strcmp(key, "metalfx"))
            // 2..4 were the QUALITY / BALANCED / PERFORMANCE presets, removed
            // 2026-12-18: a saved preset loads as ON, at the saved Resolution.
            g_state.metalfx = (v >= 1 && v <= 4) ? 1 : 0;
        else if (!strcmp(key, "shadow_tier") && v >= 0 && v <= 2)
            g_state.shadowTier = int(v);
        else if (!strcmp(key, "msaa"))
        {
            // 0/1 both mean single-sample (the renderer's own spelling of the
            // control arm accepts either); anything else is refused loudly to the
            // 2x default, never silently to 1x — the same rule CZ_VK_MSAA has.
            if (v == 0 || v == 1)
                g_state.msaa = 0;
            else if (v == 2 || v == 4)
                g_state.msaa = int(v);
            else
                fprintf(stderr, "[settings] msaa=%ld is not 0/2/4 — using 2x\n", v);
        }
        else if (!strcmp(key, "rt_shadows") && v >= 0 && v <= 1)
            g_state.rtShadows = int(v);
        // mouse_cam: retired key (the mouse camera is always on now); an old
        // file carrying it parses as an ignored unknown, which is the contract
        // every other retired key gets.
        else if (!strcmp(key, "mouse_sens") && v >= 1 && v <= 10)
            g_state.mouseSens = int(v);
        else if (!strcmp(key, "skip_intro_logos"))
            g_state.skipIntroLogos = v != 0;
        else if (!strcmp(key, "controller_layout") && v >= 0 && v <= 3)
            g_state.padLayout = CzPadLayout(v);
        else if (!strcmp(key, "perf_panel"))
            g_state.perfPanel = v != 0;
        else if (!strcmp(key, "perf_panel_corner") && v >= 0 && v <= 3)
            g_state.perfPanelCorner = CzPanelCorner(v);
        else if (!strcmp(key, "perf_panel_wide"))
            g_state.perfPanelWide = v != 0;
        else if (!strcmp(key, "perf_panel_opacity"))
        {
            // Another value could be shown but not stepped to, so it is refused.
            if (std::find(std::begin(kPerfPanelOpacity), std::end(kPerfPanelOpacity), v) !=
                std::end(kPerfPanelOpacity))
                g_state.perfPanelOpacity = int(v);
            else
                fprintf(stderr, "[settings] perf_panel_opacity=%ld is not 50, 70 or 100 — "
                                "keeping %d\n", v, g_state.perfPanelOpacity);
        }
        else if (!strcmp(key, "language"))
        {
            // Only the six IDs whose banks the disc carries. 3 (de) and 8 (zh)
            // exist as Xbox IDs but have no str_*.bcs here — clamp loudly rather
            // than hand the guest a language it will fall back from silently.
            if (v == 1 || v == 2 || (v >= 4 && v <= 7))
                g_state.language = int(v);
            else
                fprintf(stderr, "[settings] language=%ld is not one the disc ships "
                                "(1/2/4/5/6/7) — using ENGLISH\n", v);
        }
        else if (!strcmp(key, "aspect") && v >= 0 && v <= 1)
            legacyAspect = int(v);
        else if (!strcmp(key, "fps_cap"))
        {
            if (ValidFpsCap(v))
                g_state.fpsCap = int(v);
            else
                fprintf(stderr, "[settings] fps_cap=%ld is not 0 or 20..500 — using "
                                "OFF\n", v);
        }
        else if (!strcmp(key, "exposure_x10"))
        {
            // Clamped AND snapped to the 0.5 step, loudly: a hand-edited 3.3 is a
            // value the panel could never show and could never step away from, which
            // is the dead-row problem one level down.
            if (v >= 10 && v <= 50)
                g_state.exposureX10 = int(v - (v % 5));
            else
                fprintf(stderr, "[settings] exposure_x10=%ld is outside 10..50 — "
                                "keeping %d\n", v, g_state.exposureX10);
        }
        else if (!strcmp(key, "crowd_lod_x10"))
        {
            // Clamped and snapped like exposure_x10, loudly, for the same reason.
            if (v >= 5 && v <= 50)
                g_state.crowdLodX10 = int(v - (v % 5));
            else
                fprintf(stderr, "[settings] crowd_lod_x10=%ld is outside 5..50 — "
                                "keeping %d\n", v, g_state.crowdLodX10);
        }
        else if (!strcmp(key, "world_lod_x10"))
        {
            if (v >= 10 && v <= 40)
                g_state.worldLodX10 = int(v - (v % 5));
            else
                fprintf(stderr, "[settings] world_lod_x10=%ld is outside 10..40 — "
                                "keeping %d\n", v, g_state.worldLodX10);
        }
        else if (!strcmp(key, "shadow_bias_x100"))
        {
            if (v >= 25 && v <= 100)
                g_state.shadowBiasX100 = int(v - (v % 25));
            else
                fprintf(stderr, "[settings] shadow_bias_x100=%ld is outside 25..100 — "
                                "keeping %d\n", v, g_state.shadowBiasX100);
        }
        else if (!strcmp(key, "fov"))
        {
            if (v >= -10 && v <= 30)
                g_state.fov = int(v);
            else
                fprintf(stderr, "[settings] fov=%ld is outside -10..+30 — "
                                "using OG (0)\n", v);
        }
        // Unknown keys: ignored on purpose — see the header comment.
    }
    fclose(f);
    // A file from before revision 3 has no res_w/res_h: convert its scale+aspect
    // pair. The wide width uses the exact-21:9 42/32 factor the old build meant —
    // the display-derived width takes over the next time the menu writes.
    if (!sawResWH && legacyScale)
    {
        g_state.resH = 720 * legacyScale;
        g_state.resW = legacyAspect == 1 ? (1280 * legacyScale * 42) / 32
                                         : 1280 * legacyScale;
        fprintf(stderr, "[settings] legacy render_scale=%u aspect=%d converted to "
                        "%ux%u\n", legacyScale, legacyAspect < 0 ? 0 : legacyAspect,
                g_state.resW, g_state.resH);
    }
    if (!Settings_ValidInternalRes(g_state.resW, g_state.resH))
    {
        fprintf(stderr, "[settings] res %ux%u is not one this renderer can produce — "
                        "using 1280x720\n", g_state.resW, g_state.resH);
        g_state.resW = 1280;
        g_state.resH = 720;
    }
    // Keep the legacy mirrors coherent for old readers of the struct.
    g_state.renderScale = (g_state.resH + 360) / 720;
    if (g_state.renderScale < 1) g_state.renderScale = 1;
    if (g_state.renderScale > 4) g_state.renderScale = 4;
    g_state.aspect = uint64_t(g_state.resW) * 9 > uint64_t(g_state.resH) * 16 ? 1 : 0;
    fprintf(stderr, "[settings] %s: display_mode=%d res=%ux%u vsync=%d "
                    "shadow_tier=%d msaa=%d fps_cap=%d fov=%d\n", g_path.c_str(),
            int(g_state.displayMode), g_state.resW, g_state.resH,
            g_state.vsync ? 1 : 0, g_state.shadowTier, g_state.msaa, g_state.fpsCap,
            g_state.fov);
}

void Settings_Save()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    SaveLocked();
}

CzDisplayMode Settings_DisplayMode()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.displayMode;
}

uint32_t Settings_RenderScale()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.renderScale;
}

bool Settings_VSync()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.vsync;
}

int Settings_ShadowTier()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.shadowTier;
}

int Settings_FpsCap()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.fpsCap;
}

int Settings_Aspect()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.aspect;
}

int Settings_Fov()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.fov;
}

// The panel's single SHADOW row. 0..2 are the raster tiers (RT off); 3..5 select
// RT LOW/MEDIUM/HIGH, which REPLACE the raster cascade rather than adding to it.
// The raster tier is REMEMBERED while an RT value is selected, so stepping back
// down the row returns the quality the player had rather than resetting it.
int Settings_ShadowRow()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.rtShadows ? 2 + g_state.rtShadows : g_state.shadowTier;
}

void Settings_SetShadowRow(int row)
{
    if (row < 0 || row > 5)
        return;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (row < 3)
        {
            g_state.rtShadows = 0;
            g_state.shadowTier = row;
        }
        else
            g_state.rtShadows = row - 2;
        SaveLocked();
    }
}

int Settings_RtShadows()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.rtShadows;
}

void Settings_SetRtShadows(int tier)
{
    if (tier < 0 || tier > 3)
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.rtShadows = tier;
    SaveLocked();
    // Applied LIVE: rtshadow::TierThisFrame re-reads it per frame, vk_renderer.cpp.
}

void Settings_SetFov(int deg)
{
    if (deg < -10 || deg > 30)
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.fov = deg;
    SaveLocked();
    // Applied LIVE: the renderer re-reads the value once per frame (the shadow-tier
    // pattern) in FovHalfRadThisFrame, vk_renderer.cpp.
}

int Settings_MouseSens()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.mouseSens;
}

void Settings_SetMouseSens(int s)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.mouseSens = s < 1 ? 1 : (s > 10 ? 10 : s);
    SaveLocked();
}

bool Settings_SkipIntroLogos()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.skipIntroLogos;
}

void Settings_SetSkipIntroLogos(bool on)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.skipIntroLogos = on;
    SaveLocked();
}

bool Settings_PerfPanel()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.perfPanel;
}

void Settings_SetPerfPanel(bool on)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.perfPanel = on;
    SaveLocked();
}

CzPanelCorner Settings_PerfPanelCorner()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.perfPanelCorner;
}

void Settings_SetPerfPanelCorner(CzPanelCorner corner)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.perfPanelCorner = corner;
    SaveLocked();
}

bool Settings_PerfPanelWide()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.perfPanelWide;
}

void Settings_SetPerfPanelWide(bool wide)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.perfPanelWide = wide;
    SaveLocked();
}

int Settings_PerfPanelOpacity()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.perfPanelOpacity;
}

void Settings_SetPerfPanelOpacity(int percent)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.perfPanelOpacity = percent;
    SaveLocked();
}

CzPadLayout Settings_PadLayout()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.padLayout;
}

void Settings_SetPadLayout(CzPadLayout layout)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.padLayout = layout;
    SaveLocked();
}

const char* Settings_PadLayoutName(CzPadLayout layout)
{
    switch (layout)
    {
        case CzPadLayout::Xbox:        return "XBOX";
        case CzPadLayout::PlayStation: return "PLAYSTATION";
        case CzPadLayout::Nintendo:    return "NINTENDO";
        default:                       return "AUTO";
    }
}

int Settings_Language()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.language;
}

void Settings_SetLanguage(int id)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.language = (id == 1 || id == 2 || (id >= 4 && id <= 7)) ? id : 1;
    SaveLocked();
}

// See settings.h for the rule. The caps: 2880 tall / 6880 wide is 4x the title's
// frame in each direction, the same ceiling the integer path had. The floor on the
// aspect is 16:10 since part 108 (the Steam Deck's 1280x800; narrow mode in
// gpu/vk_renderer.cpp) — 4:3 and 5:4 would put the UI in a 75-80% band and stay refused.
const uint32_t kStandardRes[][2] = {
    { 1280, 720 },  { 1280, 800 },  { 1600, 900 },  { 1440, 900 },
    { 1680, 1050 }, { 1920, 1080 }, { 2560, 1080 }, { 1920, 1200 },
    { 2560, 1440 }, { 3440, 1440 }, { 2560, 1600 }, { 3840, 1600 },
    { 3200, 1800 }, { 3840, 2160 },
};
const int kStandardResCount = int(sizeof(kStandardRes) / sizeof(kStandardRes[0]));

bool Settings_ValidInternalRes(uint32_t w, uint32_t h)
{
    return h >= 720 && h <= 2880 && (w & 1) == 0 && w >= 1280 && w <= 6880 &&
           uint64_t(w) * 10 >= uint64_t(h) * 16;
}

void Settings_FitInternalRes(uint32_t& w, uint32_t& h, uint32_t screenW, uint32_t screenH)
{
    if (!screenW || !screenH || (w <= screenW && h <= screenH))
        return;
    w = 1280;
    h = 720;
    if (Settings_ValidInternalRes(screenW, screenH))
    {
        w = screenW;
        h = screenH;
        return;
    }
    for (int i = 0; i < kStandardResCount; ++i)
    {
        const uint32_t sw = kStandardRes[i][0], sh = kStandardRes[i][1];
        if (sw <= screenW && sh <= screenH && uint64_t(sw) * sh > uint64_t(w) * h)
        {
            w = sw;
            h = sh;
        }
    }
}

void Settings_InternalRes(uint32_t& w, uint32_t& h)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    w = g_state.resW;
    h = g_state.resH;
}

void Settings_SetInternalRes(uint32_t w, uint32_t h)
{
    if (!Settings_ValidInternalRes(w, h))
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.resW = w;
    g_state.resH = h;
    g_state.renderScale = std::min(4u, std::max(1u, (h + 360) / 720));
    g_state.aspect = uint64_t(w) * 9 > uint64_t(h) * 16 ? 1 : 0;
    SaveLocked();
}


int Settings_DisplayModeCount()
{
#if defined(__APPLE__)
    return 2;
#else
    return 3;
#endif
}

const char* Settings_DisplayModeName(CzDisplayMode m)
{
    switch (m)
    {
        case CzDisplayMode::Windowed: return UiText(UiStr::Window);
#if defined(__APPLE__)
        case CzDisplayMode::Borderless: return UiText(UiStr::Fullscreen);
#else
        case CzDisplayMode::Borderless: return UiText(UiStr::Borderless);
#endif
        case CzDisplayMode::Fullscreen: return UiText(UiStr::Fullscreen);
    }
    return UiText(UiStr::Window);
}

void Settings_SetDisplayMode(CzDisplayMode m)
{
    if (int(m) >= Settings_DisplayModeCount())
        m = CzDisplayMode::Borderless;   // macOS: see Settings_DisplayModeCount
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_state.displayMode = m;
        SaveLocked();
    }
    g_pendingDisplayMode.store(int(m), std::memory_order_release);
}

void Settings_SetRenderScale(uint32_t s)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (s < 1 || s > 4)
        return;
    g_state.renderScale = s;
    // Legacy path (the parked guest-screen arm): keep the primary in step.
    g_state.resH = 720 * s;
    g_state.resW = g_state.aspect ? (1280 * s * 42) / 32 : 1280 * s;
    SaveLocked();
    // Live apply happens through VkRenderer_RequestRenderScale, called by whoever
    // changed the setting — the renderer swaps its scale-dependent resources at
    // the next frame boundary (part 60).
}

void Settings_SetVSync(bool on)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.vsync = on;
    SaveLocked();
}

bool Settings_MetalFx()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.metalfx != 0;
}

int Settings_MetalFxMode()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.metalfx;
}

const char* Settings_MetalFxModeName(int mode)
{
    return mode > 0 ? "ON" : "OFF";
}

CzSettingsDefaults Settings_Defaults()
{
    const State d;
    return { d.displayMode, d.resW, d.resH, d.vsync, d.shadowTier, d.msaa, d.fpsCap, d.fov,
             d.exposureX10, d.crowdLodX10, d.worldLodX10, d.shadowBiasX100, d.metalfx,
             d.mouseSens, d.language, d.skipIntroLogos, d.padLayout, d.perfPanel,
             d.perfPanelCorner, d.perfPanelWide, d.perfPanelOpacity };
}

int Settings_BootLanguage()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_bootLanguage;
}

bool Settings_BootSkipIntroLogos()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_bootSkipIntroLogos;
}

void Settings_SetMetalFxMode(int mode)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.metalfx = mode <= 0 ? 0 : 1;
    SaveLocked();
}

int Settings_Msaa()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.msaa;
}

void Settings_SetMsaa(int n)
{
    if (n != 0 && n != 2 && n != 4)
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.msaa = n;
    SaveLocked();
}

void Settings_SetShadowTier(int tier)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (tier < 0 || tier > 2)
        return;
    g_state.shadowTier = tier;
    SaveLocked();
}

void Settings_SetAspect(int aspect)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (aspect < 0 || aspect > 1)
        return;
    g_state.aspect = aspect;
    SaveLocked();
    // Applies at the NEXT LAUNCH: the wide mode reshapes every render-pipeline
    // surface, and the renderer latches it once at boot (WideMode in
    // vk_renderer.cpp) the way the render scale is latched.
}

void Settings_SetFpsCap(int fps)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!ValidFpsCap(fps))
        return;
    g_state.fpsCap = fps;
    SaveLocked();
    // Live apply goes through Vd_SetFpsCapLive, called by the panel handler that
    // changed the setting — the store stays appliance-free like every other row.
}

int Settings_ConsumePendingDisplayMode()
{
    return g_pendingDisplayMode.exchange(-1, std::memory_order_acq_rel);
}

namespace
{
std::atomic<bool> g_overlayVisible{ false };
}

bool Settings_OverlayVisible()
{
    return g_overlayVisible.load(std::memory_order_acquire);
}

void Settings_SetOverlayVisible(bool on)
{
    // Opening OR closing the panel discards an unapplied resolution — the row must
    // never come up showing a stale pending from a previous visit, and leaving
    // without applying means "keep what I have" (part 91, the operator's spec).
    SettingsMenu::ResetPanel();
    g_overlayVisible.store(on, std::memory_order_release);
}

int Settings_CrowdLodX10()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.crowdLodX10;
}

void Settings_SetCrowdLodX10(int tenths)
{
    if (tenths < 5)
        tenths = 5;
    if (tenths > 50)
        tenths = 50;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.crowdLodX10 = tenths - (tenths % 5);
    SaveLocked();
    // Applied LIVE: the crowd renderer looks the scale up every frame (crowd_lod.cpp).
}

int Settings_WorldLodX10()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.worldLodX10;
}

void Settings_SetWorldLodX10(int tenths)
{
    if (tenths < 10)
        tenths = 10;
    if (tenths > 40)
        tenths = 40;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.worldLodX10 = tenths - (tenths % 5);
    SaveLocked();
    // Applied LIVE: the zone streamer's per-volume vote reads it (world_lod.cpp).
}

int Settings_ShadowBiasX100()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.shadowBiasX100;
}

void Settings_SetShadowBiasX100(int hundredths)
{
    if (hundredths < 25)
        hundredths = 25;
    if (hundredths > 100)
        hundredths = 100;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.shadowBiasX100 = hundredths - (hundredths % 25);
    SaveLocked();
    // Applied LIVE: the renderer re-reads it once a frame (vk_renderer.cpp).
}

int Settings_ExposureX10()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state.exposureX10;
}

void Settings_SetExposureX10(int tenths)
{
    if (tenths < 10)
        tenths = 10;
    if (tenths > 50)
        tenths = 50;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.exposureX10 = tenths - (tenths % 5);
    SaveLocked();
    // Applied LIVE: the write-back reads it once per written-back surface
    // (LumScaleNow, vk_renderer.cpp), the same shape as the shadow tier and FOV.
}
