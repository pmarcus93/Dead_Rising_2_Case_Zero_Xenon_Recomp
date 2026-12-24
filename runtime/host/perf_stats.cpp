#include "perf_stats.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <thread>

#include "../cpu/guest_thread.h"
#include "../gpu/pump_split.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#include "win_compat.h"   // clock_gettime
#else
#include <sys/resource.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach/mach.h>
#include "device_heat.h"
#endif

namespace PerfStats
{
namespace
{

using Clock = std::chrono::steady_clock;

std::mutex g_mutex;
Snapshot g_shown;
double g_panelMsSum = 0.0;   // renderer thread only, like everything in Frame()

double ThisThreadCpuSeconds()
{
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0)
        return -1.0;
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}

double ProcessCpuSeconds()
{
#if defined(_WIN32)
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        return -1.0;
    auto s = [](const FILETIME& f) {
        return double((uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime) * 1e-7;
    };
    return s(k) + s(u);
#else
    rusage r{};
    if (getrusage(RUSAGE_SELF, &r) != 0)
        return -1.0;
    return double(r.ru_utime.tv_sec + r.ru_stime.tv_sec) +
           1e-6 * double(r.ru_utime.tv_usec + r.ru_stime.tv_usec);
#endif
}

double MemoryMb()
{
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS m{};
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m))
        return -1.0;
    return double(m.WorkingSetSize) / 1048576.0;
#elif defined(__APPLE__)
    // The footprint, which is the figure iPadOS ends an app by.
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&info), &count) != KERN_SUCCESS)
        return -1.0;
    return double(info.phys_footprint) / 1048576.0;
#else
    double mb = -1.0;
    if (FILE* f = fopen("/proc/self/statm", "r"))
    {
        long total = 0, resident = 0;
        if (fscanf(f, "%ld %ld", &total, &resident) == 2)
            mb = double(resident) * double(sysconf(_SC_PAGESIZE)) / 1048576.0;
        fclose(f);
    }
    return mb;
#endif
}

struct Totals
{
    double part[Gpu];
    double process;
    Clock::time_point at;
};

Totals Now()
{
    Totals t;
    t.part[GameMain] = GuestThread::CpuSecondsOf("Main Thread");
    t.part[GameDraw] = GuestThread::CpuSecondsOf("Draw Thread");
    t.part[Commands] = split::WalkCpuSeconds();
    t.part[Renderer] = ThisThreadCpuSeconds();
    t.process = ProcessCpuSeconds();
    t.at = Clock::now();
    return t;
}

}   // namespace

void Frame(uint64_t gpuNs)
{
    static Totals start{};
    static Clock::time_point lastFrame{};
    static uint64_t frames = 0;
    static double gpuMs = 0.0;

    const auto now = Clock::now();
    // The panel was hidden, or the game stood still: a window across the gap would average it.
    if (!start.at.time_since_epoch().count() || now - lastFrame > std::chrono::seconds(1))
    {
        start = Now();
        frames = 0;
        gpuMs = g_panelMsSum = 0.0;
        lastFrame = now;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_shown.ready = false;
        return;
    }
    lastFrame = now;
    ++frames;
    gpuMs += double(gpuNs) * 1e-6;
    if (now - start.at < std::chrono::seconds(1))
        return;

    const Totals t = Now();
    const double seconds = std::chrono::duration<double>(t.at - start.at).count();
    Snapshot s;
    s.ready = true;
    s.frameMs = seconds * 1e3 / double(frames);
    for (int i = 0; i < Gpu; ++i)
        s.ms[i] = t.part[i] < 0.0 || start.part[i] < 0.0
                      ? -1.0
                      : (t.part[i] - start.part[i]) * 1e3 / double(frames);
    s.ms[Gpu] = gpuMs > 0.0 ? gpuMs / double(frames) : -1.0;
    s.cores = int(std::max(1u, std::thread::hardware_concurrency()));
    if (t.process >= 0.0 && start.process >= 0.0)
        s.cpuPercent = (t.process - start.process) * 100.0 / (seconds * s.cores);
    s.memoryMb = MemoryMb();
    s.panelMs = g_panelMsSum / double(frames);
#if defined(__APPLE__)
    s.heat = DeviceHeat_Name();
    s.lowPower = DeviceHeat_LowPowerMode();
#endif
    start = t;
    frames = 0;
    gpuMs = g_panelMsSum = 0.0;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_shown = s;
}

void PanelCost(double ms)
{
    g_panelMsSum += ms;
}

Snapshot Read()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_shown;
}

}   // namespace PerfStats
