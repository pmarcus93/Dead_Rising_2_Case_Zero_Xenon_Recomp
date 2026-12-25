// The settings menu's rows. See settings_menu.h for why there is one list.
#include "settings_menu.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <mutex>

#include "refresh_caps.h"
#include "settings.h"
#include "ui_font.h"
#include "ui_strings.h"

namespace SettingsMenu
{
namespace
{
std::string Format(const char* fmt, const std::string& a)
{
    char buf[160];
    snprintf(buf, sizeof buf, fmt, a.c_str());
    return buf;
}

std::string SizeText(uint32_t w, uint32_t h)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%u X %u", w, h);
    return buf;
}

// ---- ENVIRONMENT VARIABLES WIN OVER THE FILE, and a row says so ----------------------
//
// A measurement arm must not be moved by a menu, so every consumer already ignores the
// setting while its variable is set. The menu used to step anyway and nothing happened.
// Each entry repeats its consumer's own test for "is this value accepted", because a
// value the runtime ignored does not pin anything.
struct Pin
{
    Row row;
    const char* name;
    bool (*accepted)(const char*);
};
bool Any(const char*) { return true; }
bool NonEmpty(const char* v) { return *v != 0; }
template <long Lo, long Hi>
bool Between(const char* v)
{
    const long n = strtol(v, nullptr, 10);
    return n >= Lo && n <= Hi;
}
bool Samples(const char* v) { return Between<0, 4>(v) && strtol(v, nullptr, 10) != 3; }
bool Size(const char* v)
{
    uint32_t w = 0, h = 0;
    return sscanf(v, "%ux%u", &w, &h) == 2 && Settings_ValidInternalRes(w, h);
}
constexpr Pin kPins[] = {
    { Row::Resolution, "CZ_VK_RES", Size },
    { Row::Resolution, "CZ_VK_RES_SCALE", Between<1, 4> },
    { Row::VSync, "CZ_VK_SWAPCHAIN_FIFO", Any },
    { Row::FrameCap, "CZ_VBLANK_MS", Any },
    { Row::FrameCap, "CZ_FPS_CAP", Any },
    { Row::FieldOfView, "CZ_NO_GAME_FOV", Any },
    { Row::MetalFx, "CZ_VK_METALFX", Any },
    { Row::Shadows, "CZ_VK_SHADOW_TIER", Between<0, 2> },
    { Row::ShadowBias, "CZ_SHADOW_BIAS", NonEmpty },
    { Row::Msaa, "CZ_VK_MSAA", Samples },
    { Row::Brightness, "CZ_VK_LUM_SCALE_FILE", Any },
    { Row::Brightness, "CZ_VK_LUM_SCALE", Any },
    { Row::ZombieDetail, "CZ_CROWD_LOD", NonEmpty },
    { Row::WorldDetail, "CZ_WORLD_LOD", NonEmpty },
    { Row::Subtitles, "CZ_LANGUAGE", Between<1, 8> },
    { Row::SkipIntroLogos, "CZ_SKIP_INTRO", Any },
    { Row::PerfPanel, "CZ_PACING_GRAPH", Any },
};
const Pin* PinOf(Row r, const char** value = nullptr)
{
    for (const Pin& p : kPins)
        if (p.row == r)
            if (const char* v = getenv(p.name); v && p.accepted(v))
            {
                if (value)
                    *value = v;
                return &p;
            }
    return nullptr;
}

// ---- every row but Resolution and Frame cap is a whole number in a range --------------

// The six Xbox language IDs whose banks the disc carries, in the order part 99 measured
// (CZ_LANGUAGE=N opens exactly its own str_XX.bcs; 3 and 8 fall back to English, so they
// are not offered). Each language is named in itself, in the letters the font has.
constexpr int kLanguageIds[] = { 1, 4, 6, 5, 2, 7 };
constexpr const char* kLanguageNames[] = { "ENGLISH", "FRANCAIS", "ITALIANO",
                                           "ESPANOL", "JAPANESE", "KOREAN" };
int LanguageIndex(int id)
{
    for (int i = 0; i < 6; ++i)
        if (kLanguageIds[i] == id)
            return i;
    return 0;
}

// BRIGHTNESS is the saved exposure_x10 turned the right way up. That number scales the
// light REPORTED to the title's own auto-exposure, so a larger one makes the picture
// darker, and a row called EXPOSURE where right means darker was the most misread row in
// the panel. 1..9, higher is brighter: 50 -> 1, 25 (the default) -> 6, 10 -> 9. The file
// keeps its key and its meaning.
constexpr int BrightnessOf(int exposureX10) { return (50 - exposureX10) / 5 + 1; }
constexpr int ExposureOf(int brightness) { return 50 - (brightness - 1) * 5; }
static_assert(BrightnessOf(25) == 6 && ExposureOf(6) == 25 && ExposureOf(9) == 10);

int OpacityIndex(int percent)
{
    const auto* at = std::find(std::begin(kPerfPanelOpacity), std::end(kPerfPanelOpacity), percent);
    return at == std::end(kPerfPanelOpacity) ? 2 : int(at - kPerfPanelOpacity);
}

struct Range
{
    int lo, hi, step;
    bool wraps;     // a list with no order: both ways always lead somewhere
};
Range RangeOf(Row r, const Machine& m)
{
    switch (r)
    {
        case Row::DisplayMode:      return { 0, Settings_DisplayModeCount() - 1, 1, true };
        case Row::VSync:            return { 0, 1, 1, true };
        case Row::MetalFx:          return { 0, 1, 1, true };
        case Row::PadLayout:        return { 0, 3, 1, true };
        case Row::Subtitles:        return { 0, 5, 1, true };
        case Row::SkipIntroLogos:   return { 0, 1, 1, true };
        case Row::PerfPanel:        return { 0, 1, 1, true };
        case Row::PerfPanelCorner:  return { 0, 3, 1, true };
        case Row::PerfPanelLayout:  return { 0, 1, 1, true };
        case Row::PerfPanelOpacity: return { 0, 2, 1, false };
        // Degrees from the game's own camera (part 61).
        case Row::FieldOfView:      return { -10, 30, 1, false };
        // The RT values REPLACE the raster shadow (part 64) and are parked: without a
        // device that offers them the row stops at HIGH.
        case Row::Shadows:          return { 0, m.rayTracing ? 5 : 2, 1, false };
        case Row::ShadowBias:       return { 25, 100, 25, false };
        case Row::Msaa:             return { 0, 2, 1, false };   // off, 2x, 4x
        case Row::Brightness:       return { 1, 9, 1, false };
        case Row::ZombieDetail:     return { 5, 50, 5, false };
        case Row::WorldDetail:      return { 10, 40, 5, false };
        case Row::MouseSensitivity: return { 1, 10, 1, false };
        default:                    return { 0, 0, 1, false };
    }
}

int Get(Row r, const Machine& m)
{
    switch (r)
    {
        case Row::DisplayMode:      return int(Settings_DisplayMode());
        case Row::VSync:            return Settings_VSync() ? 1 : 0;
        case Row::MetalFx:          return Settings_MetalFx() ? 1 : 0;
        case Row::PadLayout:        return int(Settings_PadLayout());
        case Row::Subtitles:        return LanguageIndex(Settings_Language());
        case Row::SkipIntroLogos:   return Settings_SkipIntroLogos() ? 1 : 0;
        case Row::PerfPanel:        return Settings_PerfPanel() ? 1 : 0;
        case Row::PerfPanelCorner:  return int(Settings_PerfPanelCorner());
        case Row::PerfPanelLayout:  return Settings_PerfPanelWide() ? 1 : 0;
        case Row::PerfPanelOpacity: return OpacityIndex(Settings_PerfPanelOpacity());
        case Row::FieldOfView:      return Settings_Fov();
        // A file that still carries an RT choice shows its raster tier while the RT
        // values are not offered; the stored choice is left alone.
        case Row::Shadows:          return m.rayTracing ? Settings_ShadowRow()
                                                        : Settings_ShadowTier();
        case Row::ShadowBias:       return Settings_ShadowBiasX100();
        case Row::Msaa:             return Settings_Msaa() / 2;
        case Row::Brightness:       return BrightnessOf(Settings_ExposureX10());
        case Row::ZombieDetail:     return Settings_CrowdLodX10();
        case Row::WorldDetail:      return Settings_WorldLodX10();
        case Row::MouseSensitivity: return Settings_MouseSens();
        default:                    return 0;
    }
}

void Set(Row r, int v)
{
    switch (r)
    {
        case Row::DisplayMode:      Settings_SetDisplayMode(CzDisplayMode(v)); break;
        case Row::VSync:            Settings_SetVSync(v != 0); break;
        case Row::MetalFx:          Settings_SetMetalFxMode(v); break;
        case Row::PadLayout:        Settings_SetPadLayout(CzPadLayout(v)); break;
        case Row::Subtitles:        Settings_SetLanguage(kLanguageIds[v]); break;
        case Row::SkipIntroLogos:   Settings_SetSkipIntroLogos(v != 0); break;
        case Row::PerfPanel:        Settings_SetPerfPanel(v != 0); break;
        case Row::PerfPanelCorner:  Settings_SetPerfPanelCorner(CzPanelCorner(v)); break;
        case Row::PerfPanelLayout:  Settings_SetPerfPanelWide(v != 0); break;
        case Row::PerfPanelOpacity: Settings_SetPerfPanelOpacity(kPerfPanelOpacity[v]); break;
        case Row::FieldOfView:      Settings_SetFov(v); break;
        case Row::Shadows:          Settings_SetShadowRow(v); break;
        case Row::ShadowBias:       Settings_SetShadowBiasX100(v); break;
        case Row::Msaa:             Settings_SetMsaa(v * 2); break;
        case Row::Brightness:       Settings_SetExposureX10(ExposureOf(v)); break;
        case Row::ZombieDetail:     Settings_SetCrowdLodX10(v); break;
        case Row::WorldDetail:      Settings_SetWorldLodX10(v); break;
        case Row::MouseSensitivity: Settings_SetMouseSens(v); break;
        default: break;
    }
}

int Default(Row r)
{
    const CzSettingsDefaults d = Settings_Defaults();
    switch (r)
    {
        case Row::DisplayMode:      return int(d.displayMode);
        case Row::VSync:            return d.vsync ? 1 : 0;
        case Row::MetalFx:          return d.metalfx;
        case Row::PadLayout:        return int(d.padLayout);
        case Row::Subtitles:        return LanguageIndex(d.language);
        case Row::SkipIntroLogos:   return d.skipIntroLogos ? 1 : 0;
        case Row::PerfPanel:        return d.perfPanel ? 1 : 0;
        case Row::PerfPanelCorner:  return int(d.perfPanelCorner);
        case Row::PerfPanelLayout:  return d.perfPanelWide ? 1 : 0;
        case Row::PerfPanelOpacity: return OpacityIndex(d.perfPanelOpacity);
        case Row::FieldOfView:      return d.fov;
        case Row::Shadows:          return d.shadowTier;
        case Row::ShadowBias:       return d.shadowBiasX100;
        case Row::Msaa:             return d.msaa / 2;
        case Row::Brightness:       return BrightnessOf(d.exposureX10);
        case Row::ZombieDetail:     return d.crowdLodX10;
        case Row::WorldDetail:      return d.worldLodX10;
        case Row::MouseSensitivity: return d.mouseSens;
        default:                    return 0;
    }
}

std::string Text(Row r, int v)
{
    static constexpr UiStr kShadow[] = { UiStr::Low, UiStr::Medium, UiStr::High,
                                         UiStr::RtLow, UiStr::RtMedium, UiStr::RtHigh };
    static constexpr UiStr kCorner[] = { UiStr::TopLeft, UiStr::TopRight, UiStr::BottomLeft,
                                         UiStr::BottomRight };
    char buf[24];
    switch (r)
    {
        case Row::DisplayMode: return Settings_DisplayModeName(CzDisplayMode(v));
        case Row::VSync:
        case Row::MetalFx:
        case Row::PerfPanel:
        case Row::SkipIntroLogos: return UiText(v ? UiStr::On : UiStr::Off);
        case Row::PerfPanelCorner: return UiText(kCorner[std::clamp(v, 0, 3)]);
        case Row::PerfPanelLayout: return UiText(v ? UiStr::Horizontal : UiStr::Vertical);
        case Row::PerfPanelOpacity:
            snprintf(buf, sizeof buf, "%d%%", kPerfPanelOpacity[std::clamp(v, 0, 2)]);
            return buf;
        case Row::PadLayout: return Settings_PadLayoutName(CzPadLayout(v));
        case Row::Subtitles: return kLanguageNames[std::clamp(v, 0, 5)];
        case Row::Shadows: return UiText(kShadow[std::clamp(v, 0, 5)]);
        case Row::Msaa: return v == 0 ? UiText(UiStr::Off) : v == 1 ? "2X" : "4X";
        case Row::FieldOfView: snprintf(buf, sizeof buf, v ? "%+d" : "%d", v); return buf;
        case Row::ShadowBias: snprintf(buf, sizeof buf, "%.2f", v * 0.01); return buf;
        case Row::ZombieDetail:
        case Row::WorldDetail: snprintf(buf, sizeof buf, "%.1f", v * 0.1); return buf;
        default: snprintf(buf, sizeof buf, "%d", v); return buf;
    }
}

std::string CapText(int cap, const Machine& m)
{
    return cap ? RefreshCaps::MenuLabel(cap, m.refreshNs) : UiText(UiStr::Off);
}

// ---- Resolution ------------------------------------------------------------------------

// The saved size as this screen can show it, which is what the renderer runs.
void SavedSize(const Machine& m, uint32_t& w, uint32_t& h)
{
    Settings_InternalRes(w, h);
    Settings_FitInternalRes(w, h, m.screenW, m.screenH);
}

void ShownSize(const Machine& m, const Cursor& c, uint32_t& w, uint32_t& h)
{
    SavedSize(m, w, h);
    if (c.pendingW)
    {
        w = c.pendingW;
        h = c.pendingH;
    }
}

// The next size up or down the list. The current one need not be in it (a hand-edited
// file, another monitor), so this looks for the nearest neighbour in the list's own order,
// height then width, rather than restarting from the first entry.
bool NextSize(const Machine& m, const Cursor& c, int dir, uint32_t& w, uint32_t& h)
{
    ShownSize(m, c, w, h);
    const std::pair<uint32_t, uint32_t> now{ h, w };
    const std::pair<uint32_t, uint32_t>* best = nullptr;
    for (const auto& s : m.sizes)
    {
        const std::pair<uint32_t, uint32_t> key{ s.second, s.first };
        if (dir > 0 ? key <= now : key >= now)
            continue;
        if (best)
        {
            const std::pair<uint32_t, uint32_t> have{ best->second, best->first };
            if (dir > 0 ? key >= have : key <= have)
                continue;
        }
        best = &s;
    }
    if (!best)
        return false;
    w = best->first;
    h = best->second;
    return true;
}

// In game a new size is only shown until it is applied, because applying it rebuilds
// every render target (part 91). In the launcher nothing is running, so it just saves.
bool PutSize(const Machine& m, Cursor& c, uint32_t w, uint32_t h)
{
    uint32_t sw = 0, sh = 0;
    SavedSize(m, sw, sh);
    if (m.inGame)
    {
        const bool same = w == sw && h == sh;
        c.pendingW = same ? 0 : w;
        c.pendingH = same ? 0 : h;
        return false;            // nothing saved yet
    }
    if (w == sw && h == sh)
        return false;
    Settings_SetInternalRes(w, h);
    return true;
}

// The rows that say how the performance panel looks, and whether there is a panel to look at.
// They stay in the list while it is off, so switching it does not resize the menu.
bool PanelOption(Row r)
{
    return r == Row::PerfPanelCorner || r == Row::PerfPanelLayout || r == Row::PerfPanelOpacity;
}
bool Idle(Row r) { return PanelOption(r) && !Settings_PerfPanel() && !PinOf(Row::PerfPanel); }

// ---- the three things a player can do to a row -------------------------------------------

bool CanStep(Row r, int dir, const Machine& m, const Cursor& c)
{
    if (PinOf(r) || Idle(r))
        return false;
    if (r == Row::Resolution)
    {
        uint32_t w, h;
        return NextSize(m, c, dir, w, h);
    }
    if (r == Row::FrameCap)
    {
        const int cap = Settings_FpsCap();
        return CapText(RefreshCaps::Step(cap, m.refreshNs, dir, false), m) != CapText(cap, m);
    }
    const Range g = RangeOf(r, m);
    const int v = Get(r, m);
    return g.wraps || (dir > 0 ? v < g.hi : v > g.lo);
}

// True when the saved value changed. An ordered row stops at its ends, for Enter too: one
// press at +30 must not make the field of view -10 (gotcha 377).
bool Step(Row r, int dir, const Machine& m, Cursor& c)
{
    if (!CanStep(r, dir, m, c))
        return false;
    if (r == Row::Resolution)
    {
        uint32_t w = 0, h = 0;
        return NextSize(m, c, dir, w, h) && PutSize(m, c, w, h);
    }
    if (r == Row::FrameCap)
    {
        Settings_SetFpsCap(RefreshCaps::Step(Settings_FpsCap(), m.refreshNs, dir, false));
        return true;
    }
    const Range g = RangeOf(r, m);
    int v = Get(r, m) + dir * g.step;
    if (v > g.hi)
        v = g.wraps ? g.lo : g.hi;
    if (v < g.lo)
        v = g.wraps ? g.hi : g.lo;
    Set(r, v);
    return true;
}

bool Reset(Row r, const Machine& m, Cursor& c)
{
    if (PinOf(r) || Idle(r))
        return false;
    if (r == Row::Resolution)
    {
        const CzSettingsDefaults d = Settings_Defaults();
        uint32_t w = d.resW, h = d.resH;
        Settings_FitInternalRes(w, h, m.screenW, m.screenH);
        return PutSize(m, c, w, h);
    }
    if (r == Row::FrameCap)
    {
        if (Settings_FpsCap() == Settings_Defaults().fpsCap)
            return false;
        Settings_SetFpsCap(Settings_Defaults().fpsCap);
        return true;
    }
    if (Get(r, m) == Default(r))
        return false;
    Set(r, Default(r));
    return true;
}

UiStr LabelOf(Row r)
{
    switch (r)
    {
        case Row::Resolution:       return UiStr::Resolution;
        case Row::DisplayMode:      return UiStr::DisplayMode;
        case Row::VSync:            return UiStr::VSync;
        case Row::FrameCap:         return UiStr::FrameCap;
        case Row::FieldOfView:      return UiStr::FieldOfView;
        case Row::MetalFx:          return UiStr::MetalFx;
        case Row::Shadows:          return UiStr::Shadows;
        case Row::ShadowBias:       return UiStr::ShadowBias;
        case Row::Msaa:             return UiStr::Msaa;
        case Row::Brightness:       return UiStr::Brightness;
        case Row::ZombieDetail:     return UiStr::ZombieDetail;
        case Row::WorldDetail:      return UiStr::WorldDetail;
        case Row::MouseSensitivity: return UiStr::MouseSensitivity;
        case Row::PadLayout:        return UiStr::PadLayout;
        case Row::Subtitles:        return UiStr::Subtitles;
        case Row::PerfPanel:        return UiStr::PerfPanel;
        case Row::PerfPanelCorner:  return UiStr::PerfPanelCorner;
        case Row::PerfPanelLayout:  return UiStr::PerfPanelLayout;
        case Row::PerfPanelOpacity: return UiStr::PerfPanelOpacity;
        default:                    return UiStr::SkipIntroLogos;
    }
}

UiStr HelpOf(Row r)
{
    switch (r)
    {
        case Row::Resolution:       return UiStr::HelpResolution;
        case Row::DisplayMode:      return UiStr::HelpDisplayMode;
        case Row::VSync:            return UiStr::HelpVSync;
        case Row::FrameCap:         return UiStr::HelpFrameCap;
        case Row::FieldOfView:      return UiStr::HelpFieldOfView;
        case Row::MetalFx:          return UiStr::HelpMetalFx;
        case Row::Shadows:          return UiStr::HelpShadows;
        case Row::ShadowBias:       return UiStr::HelpShadowBias;
        case Row::Msaa:             return UiStr::HelpMsaa;
        case Row::Brightness:       return UiStr::HelpBrightness;
        case Row::ZombieDetail:     return UiStr::HelpZombieDetail;
        case Row::WorldDetail:      return UiStr::HelpWorldDetail;
        case Row::MouseSensitivity: return UiStr::HelpMouseSensitivity;
        case Row::PadLayout:        return UiStr::HelpPadLayout;
        case Row::Subtitles:        return UiStr::HelpSubtitles;
        case Row::PerfPanel:        return UiStr::HelpPerfPanel;
        case Row::PerfPanelCorner:  return UiStr::HelpPerfPanelCorner;
        case Row::PerfPanelLayout:  return UiStr::HelpPerfPanelLayout;
        case Row::PerfPanelOpacity: return UiStr::HelpPerfPanelOpacity;
        default:                    return UiStr::HelpSkipIntroLogos;
    }
}
} // namespace

uint32_t ButtonForKey(uint16_t vk)
{
    switch (vk)
    {
        case 0x26: return kUp;
        case 0x28: return kDown;
        case 0x25: return kLeft;
        case 0x27: return kRight;
        case 0x0D:                  // Enter
        case 0x20: return kA;       // Space
        case 0x1B: return kB;       // Esc
        case 0x58: return kX;
        case 0x52: return kY;       // R
        case 0x51: return kLB;      // Q
        case 0x45: return kRB;      // E
        default: return 0;
    }
}

const char* PadButtonName(uint32_t button, CzPadLayout layout)
{
    struct Names { uint32_t button; const char *xbox, *playStation, *nintendo; };
    static constexpr Names kNames[] = {
        { kA, "A", kUiCross, "B" },
        { kB, "B", kUiCircle, "A" },
        { kY, "Y", kUiTriangle, "X" },
        { kLB, "LB", "L1", "L" },
        { kRB, "RB", "R1", "R" },
    };
    for (const Names& n : kNames)
        if (n.button == button)
            return layout == CzPadLayout::PlayStation ? n.playStation
                   : layout == CzPadLayout::Nintendo  ? n.nintendo
                                                      : n.xbox;
    return "";
}

const char* RowName(Row r)
{
    static constexpr const char* kNames[] = {
        "resolution", "display mode", "vsync", "frame cap", "field of view", "metalfx",
        "shadows", "shadow bias", "msaa", "brightness", "zombie detail", "world detail",
        "controller layout", "mouse sensitivity", "subtitles", "skip intro logos",
        "performance panel", "panel position", "panel layout", "panel opacity", "the tabs"
    };
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == size_t(Row::Count) + 1);
    return kNames[size_t(r)];
}

std::vector<Row> Rows(Tab tab, const Machine& m)
{
    std::vector<Row> rows;
    switch (tab)
    {
        case Tab::Display:
            rows = { Row::Resolution, Row::DisplayMode, Row::VSync, Row::FrameCap,
                     Row::FieldOfView };
            if (m.metalFx)
                rows.push_back(Row::MetalFx);
            break;
        case Tab::Graphics:
            rows = { Row::Shadows, Row::ShadowBias, Row::Msaa, Row::Brightness,
                     Row::ZombieDetail, Row::WorldDetail };
            break;
        default:
            rows = { Row::PadLayout, Row::MouseSensitivity, Row::Subtitles,
                     Row::SkipIntroLogos, Row::PerfPanel, Row::PerfPanelCorner,
                     Row::PerfPanelLayout, Row::PerfPanelOpacity };
            break;
    }
    return rows;
}

Row Selected(const Machine& m, const Cursor& c)
{
    const auto rows = Rows(c.tab, m);
    return c.row >= 0 && c.row < int(rows.size()) ? rows[size_t(c.row)] : Row::Count;
}

View Look(Row r, const Machine& m, const Cursor& c)
{
    View v;
    if (r == Row::Count)         // on the tabs: what this one holds
    {
        v.help = UiText(c.tab == Tab::Display ? UiStr::HelpTabDisplay
                        : c.tab == Tab::Graphics ? UiStr::HelpTabGraphics
                                                 : UiStr::HelpTabGame);
        return v;
    }
    v.label = UiText(LabelOf(r));
    v.help = UiText(HelpOf(r));
    v.sub = PanelOption(r);
    v.idle = Idle(r);

    const char* pinned = nullptr;
    if (const Pin* pin = PinOf(r, &pinned))
    {
        // No value: the saved one is not what is running, and the variable's is often in
        // another unit (CZ_VK_LUM_SCALE=5.0 is BRIGHTNESS 1), so it goes with its name.
        v.tag = UiText(UiStr::TagLocked);
        v.detail = Format(UiText(UiStr::LockedBy),
                          (std::string(pin->name) + "=" + std::string(pinned).substr(0, 14)).c_str());
        return v;
    }

    v.canLeft = CanStep(r, -1, m, c);
    v.canRight = CanStep(r, 1, m, c);

    std::string state;           // what goes before "DEFAULT ..." on the second line
    std::string standard;
    if (r == Row::Resolution)
    {
        uint32_t w = 0, h = 0;
        ShownSize(m, c, w, h);
        v.value = SizeText(w, h);
        const CzSettingsDefaults d = Settings_Defaults();
        standard = SizeText(d.resW, d.resH);
        const bool differs = m.runningW && (m.runningW != w || m.runningH != h);
        if (c.pendingW)
        {
            v.tag = UiText(UiStr::TagNotApplied);
            v.help = Format(UiText(UiStr::PressToApply),
                            m.padPrompts ? PadButtonName(kA, m.padLayout) : UiText(UiStr::KeyEnter));
        }
        else if (differs)
            v.tag = UiText(UiStr::TagNextLaunch);
        if (differs)
            state = Format(UiText(UiStr::NowRunning), SizeText(m.runningW, m.runningH));
        else if (m.screenW)
            state = Format(UiText(UiStr::ScreenIs), SizeText(m.screenW, m.screenH));
    }
    else if (r == Row::FrameCap)
    {
        v.value = CapText(Settings_FpsCap(), m);
        standard = CapText(Settings_Defaults().fpsCap, m);
    }
    else
    {
        const int now = Get(r, m);
        v.value = Text(r, now);
        // AUTO alone would not say whether the pad was recognised.
        if (r == Row::PadLayout && CzPadLayout(now) == CzPadLayout::Auto &&
            m.padDetected != CzPadLayout::Auto)
            v.value += std::string(" (") + Settings_PadLayoutName(m.padDetected) + ")";
        standard = Text(r, Default(r));
        if (r == Row::Msaa && m.inGame)
        {
            // Every pipeline states its sample count, so this one needs a restart.
            const int running = m.runningMsaa > 1 ? m.runningMsaa / 2 : 0;
            if (m.runningMsaa && running != now)
            {
                v.tag = UiText(UiStr::TagNextLaunch);
                state = Format(UiText(UiStr::NowRunning), Text(r, running));
            }
            else
                state = UiText(UiStr::AppliesNextLaunch);
        }
        else if ((r == Row::Subtitles || r == Row::SkipIntroLogos) && m.inGame)
        {
            // The title reads both once, while it boots.
            const int booted = r == Row::Subtitles ? LanguageIndex(Settings_BootLanguage())
                                                   : Settings_BootSkipIntroLogos();
            if (booted != now)
                v.tag = UiText(UiStr::TagNextLaunch);
            state = UiText(UiStr::AppliesNextLaunch);
        }
        else if (r == Row::Shadows)
        {
            // MEDIUM and LOW are a half and a quarter of the picture's height, never
            // below the title's own 720 lines (ShadowRes, gpu/vk_renderer.cpp), so at
            // 720 lines all three are the same shadow.
            uint32_t w = 0, h = 0;
            SavedSize(m, w, h);
            if ((m.runningH ? m.runningH : h) <= 720)
                state = UiText(UiStr::NoEffectHere);
        }
    }
    if (v.idle)
    {
        v.detail = UiText(UiStr::NeedsPerfPanel);
        return v;
    }
    v.detail = (state.empty() ? "" : state + ". ") + Format(UiText(UiStr::DefaultIs), standard);
    return v;
}

Outcome Press(uint32_t button, const Machine& m, Cursor& c)
{
    Outcome out;
    const Row r = Selected(m, c);
    const int rows = int(Rows(c.tab, m).size());
    const int tabs = int(Tab::Count);
    const bool onTabs = r == Row::Count;
    auto turn = [&](int by) {    // the next tab: its first row, unless on the tabs already
        c.tab = Tab((int(c.tab) + by + tabs) % tabs);
        c.row = onTabs ? Cursor::kOnTabs : 0;
    };
    auto changed = [&](bool did) { if (did) out.changed = r; };
    auto apply = [&] {
        if (!c.pendingW || !Settings_ValidInternalRes(c.pendingW, c.pendingH))
            return false;
        Settings_SetInternalRes(c.pendingW, c.pendingH);
        out.changed = Row::Resolution;
        out.applyW = c.pendingW;
        out.applyH = c.pendingH;
        c.pendingW = c.pendingH = 0;
        return true;
    };
    const bool asked = c.quitAsked;
    c.quitAsked = false;
    switch (button)
    {
        // A ring of the tabs (-1) and the rows (0 on), so one more than there are rows.
        case kUp:    c.row = (c.row + 1 + rows) % (rows + 1) - 1; break;
        case kDown:  c.row = (c.row + 2) % (rows + 1) - 1; break;
        case kLeft:
        case kRight:
        {
            const int by = button == kRight ? 1 : -1;
            if (onTabs)
                turn(by);
            else
                changed(Step(r, by, m, c));
            break;
        }
        case kLB: turn(-1); break;
        case kRB: turn(1); break;
        case kY:
            if (!onTabs)
                changed(Reset(r, m, c));
            break;
        case kX: apply(); break;
        case kB:
            // A pad's buttons are told apart by position. On one with Nintendo's lettering
            // the button marked A is this one, so pressing A to play closed the launcher,
            // which looks like the game crashing. Ask first; Esc has no such twin.
            if (m.inGame || !m.padPrompts || asked)
                out.close = true;
            else
                c.quitAsked = true;
            break;
        case kStart: out.primary = !m.inGame; break;
        case kA:
            // The launcher's main button is PLAY from any row, as START always was. In
            // game Enter confirms the resolution if one is waiting, which is what every
            // player tried first, and otherwise steps the row forward as it did.
            if (!m.inGame)
                out.primary = true;
            else if (onTabs)
                c.row = 0;
            else if (!(r == Row::Resolution && apply()))
                changed(Step(r, 1, m, c));
            break;
        default: break;
    }
    return out;
}

bool Repeats(Row r, const Machine& m)
{
    return r == Row::Resolution || r == Row::FrameCap ||
           (r != Row::Count && !RangeOf(r, m).wraps);
}

// Moving to another row and changing a value never happen in one press: a diagonal on a
// D-pad would otherwise change every row the player is only passing.
static uint32_t OneThing(uint32_t buttons)
{
    return buttons & (kUp | kDown) ? buttons & ~uint32_t(kLeft | kRight) : buttons;
}

uint32_t Repeater::Update(uint32_t held, uint64_t nowMs, bool leftRightRepeats)
{
    const uint32_t edges = held & ~prev_;
    prev_ = held;
    if (edges)
    {
        if (debounceMs_ && lastEdge_ && nowMs - lastEdge_ < debounceMs_)
            return 0;
        lastEdge_ = nowMs;
        next_ = nowMs + kDelayMs;
        return OneThing(edges);
    }
    uint32_t dirs = held & (kUp | kDown | kLeft | kRight);
    if (!leftRightRepeats)
        dirs &= ~uint32_t(kLeft | kRight);
    if (!dirs || nowMs < next_)
        return 0;
    // From now rather than from the last one due, so a stall never pays out a burst.
    next_ = nowMs + kPeriodMs;
    return OneThing(dirs);
}

uint32_t StickDirections(uint32_t held, int value, uint32_t less, uint32_t more)
{
    if (value > 24000 || value < -24000)
        return (held & ~(less | more)) | (value > 0 ? more : less);
    if (value > -8000 && value < 8000)
        return held & ~(less | more);
    return held;
}

uint32_t HeldOver::Update(uint32_t held, bool panelUp)
{
    if (panelUp)
    {
        hidden_.store(held, std::memory_order_relaxed);
        return held;
    }
    return hidden_.fetch_and(held, std::memory_order_relaxed) & held;   // until let go
}

void Repeater::Swallow()
{
    prev_ = ~0u;
    next_ = UINT64_MAX;
}

Outcome Point(const Action& a, bool click, const Machine& m, Cursor& c)
{
    if (click && a.tab >= 0)
    {
        c.tab = Tab(a.tab);
        c.row = Cursor::kOnTabs;
        return {};
    }
    if (a.row >= 0 && a.row < int(Rows(c.tab, m).size()))
        c.row = a.row;
    if (click && a.button == kB)
        c.quitAsked = true;      // the pointer is on the word QUIT: no need to ask
    return click && a.button ? Press(a.button, m, c) : Outcome{};
}

Outcome Wheel(const Action& a, int notches, const Machine& m, Cursor& c)
{
    if (a.row < 0 || !notches || a.row >= int(Rows(c.tab, m).size()))
        return {};
    c.row = a.row;
    return Press(notches > 0 ? kRight : kLeft, m, c);
}

// ---- the in-game panel's shared state ------------------------------------------------
namespace
{
std::mutex g_panelMutex;
Cursor g_panel;
std::vector<PanelInput> g_panelInput;
}

Cursor PanelCursor()
{
    std::lock_guard<std::mutex> lock(g_panelMutex);
    return g_panel;
}

void SetPanelCursor(const Cursor& c)
{
    std::lock_guard<std::mutex> lock(g_panelMutex);
    g_panel = c;
}

void QueuePanelInput(const PanelInput& in)
{
    std::lock_guard<std::mutex> lock(g_panelMutex);
    // Bounded, because a title that is loading does not poll its pad.
    if (g_panelInput.size() < 32)
        g_panelInput.push_back(in);
}

std::vector<PanelInput> TakePanelInput()
{
    std::lock_guard<std::mutex> lock(g_panelMutex);
    return std::exchange(g_panelInput, {});
}

void ResetPanel()
{
    std::lock_guard<std::mutex> lock(g_panelMutex);
    g_panel = {};
    g_panelInput.clear();
}
} // namespace SettingsMenu
