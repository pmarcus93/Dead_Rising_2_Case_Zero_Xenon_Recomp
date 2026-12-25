// Where the settings menu is drawn and what lies under the pointer. See settings_menu.h.
//
// ONE LAYOUT, SEVERAL BACKENDS. A menu comes out as a list of rectangles, glyphs included,
// and a list of places to click. The launcher fills the rectangles through SDL, the
// in-game panel rasterises them into a buffer the renderer blits onto the swapchain, and
// the test walks them. Because the clickable places are computed beside the rectangles,
// what looks like an arrow is where the arrow is.
#include <algorithm>
#include <cstdio>

#include "project_version.h"
#include "settings_menu.h"
#include "ui_font.h"
#include "ui_strings.h"

namespace SettingsMenu
{
namespace
{
struct Color { uint8_t r, g, b; };
constexpr Color kBack{ 20, 22, 26 }, kGold{ 200, 170, 60 }, kCream{ 245, 235, 200 },
    kLabel{ 200, 200, 205 }, kDim{ 160, 160, 170 }, kRule{ 70, 70, 80 },
    kSelected{ 70, 55, 20 }, kSelectedLabel{ 255, 240, 180 }, kSelectedValue{ 255, 240, 120 },
    kNotice{ 230, 140, 60 }, kBox{ 32, 34, 40 }, kIdle{ 95, 95, 105 };

constexpr int kChar = 12;   // one character of body text: five 2 px columns and a gap

struct Painter
{
    Picture& p;

    void Box(int x, int y, int w, int h, Color c, uint8_t a = 255)
    {
        if (w > 0 && h > 0)
            p.fills.push_back({ x, y, w, h, c.r, c.g, c.b, a });
    }
    void Outline(int x, int y, int w, int h, int t, Color c)
    {
        Box(x, y, w, t, c);
        Box(x, y + h - t, w, t, c);
        Box(x, y, t, h, c);
        Box(x + w - t, y, t, h, c);
    }
    // Text from x, which must end by `right`. A run of lit pixels in a glyph's row is one
    // rectangle: fewer of them, and no seams when the launcher is scaled to 125 or 150%.
    void Text(int x, int y, const std::string& s, int scale, Color c, int right)
    {
        if (x + Width(s, scale) > right)
            p.overflow.push_back(s);
        for (const char ch : s)
        {
            if (const char* bits = UiGlyph(ch))
                for (int row = 0; row < 7; ++row)
                    for (int col = 0; col < 5;)
                    {
                        int run = 0;
                        while (col + run < 5 && bits[row * 5 + col + run] == '1')
                            ++run;
                        Box(x + col * scale, y + row * scale, run * scale, scale, c);
                        col += run + 1;
                    }
            else if (ch != ' ')
                p.overflow.push_back("no glyph in the font for: " + s);
            x += 6 * scale;
        }
    }
    void Centered(int x, int w, int y, const std::string& s, int scale, Color c)
    {
        Text(std::max(x, x + (w - Width(s, scale)) / 2), y, s, scale, c, x + w);
    }
    void Click(int x, int y, int w, int h, Action a) { p.targets.push_back({ a, x, y, w, h }); }

    static int Width(const std::string& s, int scale)
    {
        return s.empty() ? 0 : int(s.size()) * 6 * scale - scale;
    }
};

std::string With(UiStr fmt, const char* a)
{
    char buf[128];
    snprintf(buf, sizeof buf, UiText(fmt), a);
    return buf;
}
const char* KeyName(uint32_t button, const Machine& m)
{
    switch (button)
    {
        case kA:  return m.padPrompts ? PadButtonName(kA, m.padLayout) : UiText(UiStr::KeyEnter);
        case kB:  return m.padPrompts ? PadButtonName(kB, m.padLayout) : UiText(UiStr::KeyEsc);
        case kY:  return m.padPrompts ? PadButtonName(kY, m.padLayout) : "R";
        case kRB: return "Q/E";   // in the hints for keys only: a pad's LB and RB stand by the tabs
        default:  return UiText(m.padPrompts ? UiStr::KeyDpad : UiStr::KeyArrows);
    }
}

// < [DISPLAY] GRAPHICS GAME >. The arrows are there while the player is on the tabs, as
// they are on a row; their place is kept, so the tabs stand still. A pad's LB and RB are
// always named here, where a console menu has them.
void DrawTabs(Painter& d, int x, int y, int right, const Machine& m, const Cursor& c)
{
    static constexpr UiStr kNames[] = { UiStr::TabDisplay, UiStr::TabGraphics,
                                        UiStr::TabGame };
    const bool here = c.row == Cursor::kOnTabs;
    auto key = [&](const char* s, int at, Color color, uint32_t button) {
        const int w = Painter::Width(s, 2);
        d.Text(at, y, s, 2, color, right);
        d.Click(at - 6, y - 7, w + 12, 28, { .button = button });
        return at + w;
    };
    if (m.padPrompts)
        x = key(PadButtonName(kLB, m.padLayout), x, kDim, kLB) + 14;
    if (here)
        key("<", x, kSelectedValue, kLB);
    x += kChar + 14;
    for (int i = 0; i < int(Tab::Count); ++i)
    {
        const std::string name = UiText(kNames[i]);
        const int w = int(name.size()) * kChar;
        const bool on = i == int(c.tab);
        if (on)
            d.Box(x - 8, y - 7, w + 14, 28, kGold);
        d.Text(x, y, name, 2, on ? kBack : kLabel, right);
        d.Click(x - 8, y - 7, w + 14, 28, { .tab = i });
        x += w + 28;
    }
    x -= 6;
    if (here)
        key(">", x, kSelectedValue, kRB);
    if (m.padPrompts)
        key(PadButtonName(kRB, m.padLayout), x + kChar + 12, kDim, kRB);
}

void DrawRows(Painter& d, int x, int y, int w, int pitch, const Machine& m, const Cursor& c)
{
    const auto rows = Rows(c.tab, m);
    for (int i = 0; i < int(rows.size()); ++i)
    {
        const View v = Look(rows[size_t(i)], m, c);
        const int yy = y + i * pitch;
        const bool on = i == c.row;
        d.Click(x - 8, yy - 7, w + 16, 28, { .row = i });
        if (on)
        {
            d.Box(x - 8, yy - 7, w + 16, 28, kSelected);
            d.Box(x - 8, yy - 7, 4, 28, kGold);
        }
        // The value keeps its place whether or not its arrows are showing.
        const int valueRight = x + w - 2 * kChar;
        const int valueX = valueRight - int(v.value.size()) * kChar;
        if (on && v.canRight)
        {
            d.Text(valueRight + kChar, yy, ">", 2, kSelectedValue, x + w);
            d.Click(valueRight, yy - 7, x + w + 8 - valueRight, 28,
                    { .row = i, .button = kRight });
        }
        if (on && v.canLeft)
        {
            d.Text(valueX - 2 * kChar, yy, "<", 2, kSelectedValue, valueX);
            d.Click(valueX - 3 * kChar, yy - 7, 3 * kChar, 28, { .row = i, .button = kLeft });
        }
        d.Text(valueX, yy, v.value, 2, v.idle ? kIdle : on ? kSelectedValue : kGold, x + w);
        int labelRight = valueX - 2 * kChar;
        if (v.tag)
        {
            const std::string tag = v.tag;
            const int tagX = labelRight - (int(tag.size()) + 1) * kChar;
            d.Text(tagX, yy, tag, 2, kNotice, labelRight);
            if (c.pendingW && rows[size_t(i)] == Row::Resolution)
                d.Click(tagX - 4, yy - 7, int(tag.size()) * kChar + 4, 28,
                        { .row = i, .button = kX });
            labelRight = tagX;
        }
        d.Text(x + 4 + (v.sub ? 2 * kChar : 0), yy, v.label, 2,
               v.idle ? kIdle : on ? kSelectedLabel : kLabel, labelRight - 4);
    }
}

// The selected row's two help lines and the keys that work right now.
void DrawFooter(Painter& d, int x, int y, int w, int hintGap, const Machine& m,
                const Cursor& c)
{
    const int right = x + w + 16;
    const Row r = Selected(m, c);
    const View v = Look(r, m, c);
    d.Box(x - 8, y, w + 16, 1, kRule);
    const bool waiting = r == Row::Resolution && c.pendingW;
    if (c.quitAsked)
        d.Text(x, y + 14, With(UiStr::PressAgainToQuit, KeyName(kB, m)), 2, kNotice, right);
    else
        d.Text(x, y + 14, v.help, 2, waiting ? kNotice : kCream, right);
    d.Text(x, y + 34, v.detail, 2, kDim, right);

    struct Prompt { uint32_t button; const char* what; };
    std::vector<Prompt> prompts;
    if (!m.inGame)
        prompts.push_back({ kA, nullptr });   // named by the big box
    else if (waiting)
        prompts.push_back({ kA, UiText(UiStr::DoApply) });
    if (r == Row::Count)
        prompts.push_back({ 0, UiText(UiStr::DoSection) });
    if (!waiting && (v.canLeft || v.canRight))
        prompts.push_back({ 0, UiText(UiStr::DoChange) });
    if (v.canLeft || v.canRight)
        prompts.push_back({ kY, UiText(UiStr::DoReset) });
    if (r != Row::Count && !m.padPrompts)
        prompts.push_back({ kRB, UiText(UiStr::DoSection) });
    prompts.push_back({ kB, UiText(m.inGame ? UiStr::DoClose : UiStr::DoQuit) });
    int px = x;
    const int py = y + 34 + 20 + hintGap;
    for (const Prompt& p : prompts)
    {
        if (!p.what)
            continue;
        const std::string s = std::string(KeyName(p.button, m)) + " " + p.what;
        const int sw = int(s.size()) * kChar;
        d.Text(px, py, s, 2, kDim, right);
        if (p.button)
            d.Click(px - 8, py - 7, sw + 12, 28, { .button = p.button });
        px += sw + 28;
    }
}
} // namespace

Picture DrawPanel(const Machine& m, const Cursor& c, int canvasW, int canvasH)
{
    // Tall enough for the longest tab on every tab, so switching one never moves the tab
    // the pointer is on.
    size_t rows = 0;
    for (int t = 0; t < int(Tab::Count); ++t)
        rows = std::max(rows, Rows(Tab(t), m).size());
    Picture p;
    p.w = 720;               // the hints in Spanish need it, and the launcher is as wide
    p.h = 96 + int(rows) * 40 + 98;
    p.x = (canvasW - p.w) / 2;
    p.y = std::max(8, (canvasH - p.h) / 2 - 30);
    Painter d{ p };
    // The first rectangle is the panel itself, translucent; the overlay's renderer takes
    // the panel's position from it.
    d.Box(p.x, p.y, p.w, p.h, kBack, 235);
    d.Outline(p.x, p.y, p.w, p.h, 2, kGold);
    const int right = p.x + p.w - 20;
    d.Text(p.x + 20, p.y + 16, UiText(UiStr::PcSettings), 3, kCream, right);
    DrawTabs(d, p.x + 20, p.y + 56, right, m, c);
    DrawRows(d, p.x + 28, p.y + 96, p.w - 56, 40, m, c);
    DrawFooter(d, p.x + 28, p.y + 96 + int(rows) * 40, p.w - 56, 12, m, c);
    return p;
}

Picture DrawLauncher(const Machine& m, const Cursor& c, const LauncherBox& box)
{
    Picture p;
    p.w = kLauncherW;
    p.h = kLauncherH;
    Painter d{ p };
    d.Box(0, 0, p.w, p.h, kBack);
    // The game's name is the heading; which build of the port this is sits opposite it.
    const std::string build = std::string("FORWARD ") + ProjectVersion();
    const int buildX = p.w - 24 - Painter::Width(build, 2);
    d.Text(24, 20, "DEAD RISING 2 - CASE ZERO", 3, kCream, buildX - 12);
    d.Text(buildX, 24, build, 2, kDim, p.w - 24);

    const int bx = 24, by = 58, bw = p.w - 48, bh = 92;
    const int ix = bx + 12, iw = bw - 24;
    if (box.kind != LauncherBox::Busy)
        d.Click(bx, by, bw, bh, { .button = kA });
    switch (box.kind)
    {
        case LauncherBox::Play:
            d.Box(bx, by, bw, bh, kGold);
            d.Centered(ix, iw, by + 20, UiText(UiStr::Play), 4, kBack);
            d.Centered(ix, iw, by + 62, With(UiStr::InstalledPressKey, KeyName(kA, m)), 2,
                       kBack);
            break;
        case LauncherBox::Install:
            d.Box(bx, by, bw, bh, kBox);
            d.Outline(bx, by, bw, bh, 2, kGold);
            d.Centered(ix, iw, by + 14, UiText(UiStr::InstallTheGame), 2, kCream);
            d.Centered(ix, iw, by + 40, With(UiStr::InstallHow, KeyName(kA, m)), 2, kGold);
            d.Centered(ix, iw, by + 66, UiText(UiStr::InstallSize), 2, kDim);
            break;
        case LauncherBox::Problem:
            d.Box(bx, by, bw, bh, kBox);
            d.Outline(bx, by, bw, bh, 2, kNotice);
            d.Centered(ix, iw, by + 14, box.title, 2, kCream);
            d.Centered(ix, iw, by + 40, box.line, 2, kGold);
            d.Centered(ix, iw, by + 66, box.line2, 2, kDim);
            break;
        case LauncherBox::Busy:
        {
            d.Box(bx, by, bw, bh, kBox);
            d.Centered(ix, iw, by + 14, box.title, 2, kCream);
            d.Centered(ix, iw, by + 36, box.line, 2, kDim);
            d.Box(ix, by + 60, iw, 18, kRule);
            const float f = std::clamp(box.progress, 0.0f, 1.0f);
            d.Box(ix + 2, by + 62, int(float(iw - 4) * f), 14, kGold);
            break;
        }
    }
    DrawTabs(d, 24, 176, p.w - 24, m, c);
    DrawRows(d, 32, 218, 656, 34, m, c);
    DrawFooter(d, 32, 218 + kLauncherRows * 34 + 4, 656, 10, m, c);
    return p;
}

bool Hit(const Picture& p, int x, int y, Action& out)
{
    for (auto t = p.targets.rbegin(); t != p.targets.rend(); ++t)
        if (x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h)
        {
            out = t->action;
            return true;
        }
    return false;
}
} // namespace SettingsMenu
