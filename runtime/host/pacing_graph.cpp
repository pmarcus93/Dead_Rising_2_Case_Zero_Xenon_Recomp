#include "pacing_graph.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "perf_stats.h"
#include "settings.h"
#include "window.h"   // Host_Glyph5x7, the shared 5x7 font

namespace PacingGraph
{
namespace
{

// One sample per graph column: the graph area is kPartW - 8 wide.
constexpr int kHistory = kPartW - 8;

struct Ring
{
    double ms[kHistory] = {};
    int next = 0;
    int count = 0;
    std::chrono::steady_clock::time_point last{};
    void Add(double v)
    {
        ms[next] = v;
        next = (next + 1) % kHistory;
        count = std::min(count + 1, kHistory);
        last = std::chrono::steady_clock::now();
    }
    // Oldest first.
    void Copy(std::vector<double>& out) const
    {
        out.clear();
        for (int i = 0; i < count; ++i)
            out.push_back(ms[(next - count + i + kHistory) % kHistory]);
    }
};

std::mutex g_mutex;
Ring g_cpu, g_display;
// CZ_PACING_GRAPH decides for its run and leaves the saved setting alone: 1 shown, 0 hidden
// (F6 flips it), -1 = the variable is unset and the setting decides.
std::atomic<int> g_forced{ getenv("CZ_PACING_GRAPH") ? 1 : -1 };

struct Rgb
{
    uint8_t r, g, b, a = 255;
};

// The quieter text. Over the game itself, grey on a thin background cannot be read.
Rgb Dim(uint8_t back)
{
    return back == 255 ? Rgb{ 140, 140, 150 } : Rgb{ 195, 195, 205 };
}

struct Canvas
{
    uint8_t* px;
    int w, h, scale;
    bool bgra;
    int ox = 0, oy = 0;   // where the part being drawn starts
    // A logical-unit rectangle, scaled.
    void Fill(int x, int y, int rw, int rh, Rgb c)
    {
        x += ox;
        y += oy;
        const int x0 = std::max(0, x * scale), y0 = std::max(0, y * scale);
        const int x1 = std::min(w, (x + rw) * scale), y1 = std::min(h, (y + rh) * scale);
        for (int yy = y0; yy < y1; ++yy)
        {
            uint8_t* row = px + size_t(yy) * w * 4;
            for (int xx = x0; xx < x1; ++xx)
            {
                uint8_t* p = row + xx * 4;
                p[0] = bgra ? c.b : c.r;
                p[1] = c.g;
                p[2] = bgra ? c.r : c.b;
                p[3] = c.a;
            }
        }
    }
    void Text(int x, int y, const char* s, Rgb c)
    {
        for (; *s; ++s, x += 6)
            if (const char* bits = Host_Glyph5x7(*s))
                for (int gy = 0; gy < 7; ++gy)
                    for (int gx = 0; gx < 5; ++gx)
                        if (bits[gy * 5 + gx] == '1')
                            Fill(x + gx, y + gy, 1, 1, c);
    }
};

}   // namespace

void AddSample(double ms, Source src)
{
    if (!(ms > 0.0) || ms > 1000.0)
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    (src == Source::Display ? g_display : g_cpu).Add(ms);
}

namespace
{

// The CZ_PACING_LOG file, opened at the first call and announced either way: a log armed
// and silently not written costs a whole benchmark run before anyone notices.
struct Log
{
    FILE* f = nullptr;
    std::mutex m;
    std::chrono::steady_clock::time_point epoch = std::chrono::steady_clock::now();
    unsigned sinceFlush = 0;

    Log()
    {
        const char* path = getenv("CZ_PACING_LOG");
        if (!path || !*path)
            return;
        f = fopen(path, "w");
        fprintf(stderr, "[pacing] CZ_PACING_LOG: %s -> %s\n", path,
                f ? "open, one line per present and per display sample"
                  : "FAILED TO OPEN");
    }
    double Ms() const
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                         epoch)
            .count();
    }
    // Flushed every 64 lines rather than every line: a reader that kills the process
    // loses at most the last ~64 lines, and the present path pays a write syscall about
    // once a second at 60 fps instead of once a frame.
    void Wrote()
    {
        if (++sinceFlush >= 64)
        {
            fflush(f);
            sinceFlush = 0;
        }
    }
};

Log& TheLog()
{
    static Log log;
    return log;
}

}   // namespace

void LogPresent(uint64_t frame, uint64_t presentId, uint32_t draws, double cpuMs,
                int refreshHz, double capFps, const char* state)
{
    Log& L = TheLog();
    if (!L.f)
        return;
    std::lock_guard<std::mutex> lock(L.m);
    // The cap with two decimals: refresh-aware caps are not whole numbers (28.8 fps is
    // 144 Hz / 5), and a reader rounding it to 29 scores the wrong cadence.
    fprintf(L.f, "P %.3f %llu %llu %u %.3f %d %.2f %s\n", L.Ms(), (unsigned long long)frame,
            (unsigned long long)presentId, draws, cpuMs, refreshHz, capFps,
            state && *state ? state : "?");
    L.Wrote();
}

void LogDisplay(uint64_t presentId, double ms)
{
    Log& L = TheLog();
    if (!L.f)
        return;
    std::lock_guard<std::mutex> lock(L.m);
    fprintf(L.f, "D %.3f %llu %.3f\n", L.Ms(), (unsigned long long)presentId, ms);
    L.Wrote();
}

void LogDisplayReset(uint64_t presentId)
{
    Log& L = TheLog();
    if (!L.f)
        return;
    std::lock_guard<std::mutex> lock(L.m);
    fprintf(L.f, "X %.3f %llu\n", L.Ms(), (unsigned long long)presentId);
    L.Wrote();
}

bool Visible()
{
    const int forced = g_forced.load(std::memory_order_relaxed);
    return forced >= 0 ? forced != 0 : Settings_PerfPanel();
}

void Toggle()
{
    const bool now = !Visible();
    if (g_forced.load(std::memory_order_relaxed) >= 0)
        g_forced.store(now ? 1 : 0, std::memory_order_relaxed);
    else
        Settings_SetPerfPanel(now);
    fprintf(stderr, "[pacing] performance panel %s (F6)\n", now ? "shown" : "hidden");
}

namespace
{

// The readings under the graph. The bars are shares of the frame; the longest is coloured,
// red when that part is busy for nearly the whole frame and so is what holds it back.
void RenderStats(Canvas& cv, uint8_t back, bool wide)
{
    const int pitch = wide ? 12 : 10;   // side by side there is height to share out
    const Rgb text{ 220, 220, 220 }, dim = Dim(back), track{ 40, 40, 48, back },
        plain{ 110, 130, 160 }, most{ 240, 190, 70 }, full{ 240, 80, 70 };
    const PerfStats::Snapshot s = PerfStats::Read();
    int y = 4;
    if (!s.ready)
    {
        cv.Text(4, y, "MEASURING...", dim);
        return;
    }
    char line[64];
    const double gpu = s.ms[PerfStats::Gpu];
    std::string head;
    if (s.cpuPercent >= 0.0)
    {
        snprintf(line, sizeof line, "CPU %.0f%% OF %d CORES  ", s.cpuPercent, s.cores);
        head += line;
    }
    if (gpu >= 0.0)
    {
        snprintf(line, sizeof line, "GPU %.0f%%  ", std::min(100.0, 100.0 * gpu / s.frameMs));
        head += line;
    }
    if (s.memoryMb >= 0.0)
    {
        snprintf(line, sizeof line, "MEM %.1f GB", s.memoryMb / 1024.0);
        head += line;
    }
    cv.Text(4, y, head.c_str(), text);
    y += pitch + 1;

    static constexpr const char* kNames[PerfStats::kParts] = { "GAME LOGIC", "GAME DRAWING",
                                                               "COMMANDS", "RENDERER", "GPU" };
    const int top = int(std::max_element(s.ms, s.ms + PerfStats::kParts) - s.ms);
    constexpr int barX = 148, barW = kPartW - barX - 4;
    for (int i = 0; i < PerfStats::kParts; ++i, y += pitch)
    {
        cv.Text(4, y, kNames[i], i == top ? text : dim);
        cv.Fill(barX, y, barW, 7, track);
        if (s.ms[i] < 0.0)
        {
            cv.Text(88, y, "NO DATA", dim);
            continue;
        }
        snprintf(line, sizeof line, "%5.1f MS", s.ms[i]);
        cv.Text(88, y, line, i == top ? text : dim);
        const double share = std::min(1.0, s.ms[i] / s.frameMs);
        cv.Fill(barX, y, int(std::lround(share * barW)), 7,
                i != top ? plain : share >= 0.9 ? full : most);
    }

    std::string foot;
    if (s.heat)
    {
        foot = "HEAT ";
        for (const char* c = s.heat; *c; ++c)
            foot += char(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        foot += s.lowPower ? "  LOW POWER ON  " : "  ";
    }
    // The panel is drawn by the renderer's own thread, so its cost is inside RENDERER.
    snprintf(line, sizeof line, "THIS PANEL %.1f MS", s.panelMs);
    foot += line;
    const bool hot = s.heat && (!strcmp(s.heat, "serious") || !strcmp(s.heat, "critical"));
    cv.Text(4, y + 1, foot.c_str(), hot || s.lowPower ? full : dim);
}

}   // namespace

void Render(uint8_t* px, int w, int h, int scale, bool bgra, const Info& info)
{
    Canvas cv{ px, w, h, scale, bgra };
    const uint8_t back = uint8_t(info.opacity * 255 / 100);
    const Rgb bg{ 16, 16, 20, back }, grid{ 60, 60, 70 }, text{ 220, 220, 220 },
        dim = Dim(back), good{ 80, 220, 110 }, bad{ 240, 80, 70 };
    cv.Fill(0, 0, LogicalW(info.wide), LogicalH(info.wide), bg);
    const int graphH = info.wide ? kWideH : kGraphH;
    (info.wide ? cv.ox : cv.oy) = info.wide ? kPartW : kGraphH;
    if (info.wide)
        cv.Fill(0, 4, 1, kWideH - 8, grid);
    RenderStats(cv, back, info.wide);
    cv.ox = cv.oy = 0;

    // Display samples win whenever they are flowing (seen in the last second).
    std::vector<double> s;
    bool display = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto now = std::chrono::steady_clock::now();
        display = g_display.count > 0 && now - g_display.last < std::chrono::seconds(1);
        (display ? g_display : g_cpu).Copy(s);
    }

    const double refreshMs = info.refreshHz > 0 ? 1000.0 / info.refreshHz : 0.0;
    char line[64];
    if (info.capFps > 0)
        snprintf(line, sizeof line, "%s %.2fHZ CAP %d", display ? "DISPLAY" : "CPU",
                 info.refreshHz, info.capFps);
    else
        snprintf(line, sizeof line, "%s %.2fHZ CAP OFF", display ? "DISPLAY" : "CPU",
                 info.refreshHz);
    cv.Text(4, 3, line, display ? text : bad);

    if (s.empty())
    {
        cv.Text(4, 13, "NO FRAMES YET", dim);
        return;
    }

    // Statistics over the window: mean (as fps), median, standard deviation, and how
    // many refreshes each frame was held for.
    std::vector<double> sorted = s;
    std::sort(sorted.begin(), sorted.end());
    const double med = sorted[sorted.size() / 2];
    double mean = 0;
    for (double v : s)
        mean += v;
    mean /= double(s.size());
    double var = 0;
    for (double v : s)
        var += (v - mean) * (v - mean);
    const double sd = std::sqrt(var / double(s.size()));
    snprintf(line, sizeof line, "FPS %.1f MED %.2f SD %.2f MS", 1000.0 / mean, med, sd);
    cv.Text(4, 13, line, text);

    int held[8] = {};   // held[k]: frames held k refreshes (k = 1..6, 7 = more)
    int modeK = 0;
    if (refreshMs > 0)
    {
        for (double v : s)
        {
            const int k = std::clamp(int(std::lround(v / refreshMs)), 1, 7);
            ++held[k];
        }
        for (int k = 1; k < 8; ++k)
            if (held[k] > held[modeK])
                modeK = k;
        std::string row = "HELD";
        for (int k = 1; k < 8; ++k)
            if (held[k] * 100 >= int(s.size()))   // at least 1% of frames
            {
                snprintf(line, sizeof line, " %s%d:%d%%", k == 7 ? ">" : "", k == 7 ? 6 : k,
                         int(std::lround(held[k] * 100.0 / double(s.size()))));
                row += line;
            }
        cv.Text(4, 23, row.c_str(), text);
    }

    // The plot: y from 0 (bottom) to a ceiling that is a whole number of refreshes, at
    // least four and at least ~2.2x the median, so a hitch stays on the chart.
    constexpr int gx = 4, gy = 33, gw = kPartW - 8;
    const int gh = graphH - 37;
    double topMs = std::max(40.0, med * 2.2);
    int lines = 0;
    if (refreshMs > 0)
    {
        lines = std::max(4, int(std::ceil(med * 2.2 / refreshMs)));
        lines = std::min(lines, 24);
        topMs = lines * refreshMs;
    }
    auto yOf = [&](double ms) {
        const double t = std::clamp(ms / topMs, 0.0, 1.0);
        return gy + gh - int(std::lround(t * gh));
    };
    // The frame and the refresh guide lines, drawn under the line so it stays on top.
    cv.Fill(gx, gy, gw, 1, grid);
    cv.Fill(gx, gy + gh, gw, 1, grid);
    if (refreshMs > 0)
    {
        // A guide line per refresh, labelled with its count when they are far enough
        // apart for a 7-pixel digit.
        const int spacing = gh / std::max(1, lines);
        for (int k = 1; k < lines; ++k)
        {
            const int y = yOf(k * refreshMs);
            cv.Fill(gx, y, gw, 1, grid);
            if (spacing >= 9 && k < 10)
            {
                const char d[2] = { char('0' + k), 0 };
                cv.Text(gx + gw - 6, y - 8, d, dim);
            }
        }
    }
    // THE LINE (the user's preference over dots and bars): one connected line through the
    // frames' intervals, oldest on the left. Each column joins the previous frame's height
    // to this one's with a vertical run, so a steady pace is a flat line and judder is a
    // square wave between two guide lines. Two units thick so it reads at a glance.
    const int first = kHistory - int(s.size());
    int prevY = -1;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const int x = gx + first + int(i);
        const int y = yOf(s[i]);
        bool ok;
        if (refreshMs > 0)
            ok = std::clamp(int(std::lround(s[i] / refreshMs)), 1, 7) == modeK;
        else
            ok = std::fabs(s[i] - med) < 1.0;
        const int top = prevY < 0 ? y : std::min(prevY, y);
        const int bottom = prevY < 0 ? y : std::max(prevY, y);
        cv.Fill(x, top - 1, 1, bottom - top + 2, ok ? good : bad);
        prevY = y;
    }
}

}   // namespace PacingGraph
