// THE EXACT REFRESH PERIOD OF THE MONITOR A WINDOW IS ON, from the OS, where SDL2 only
// gives whole Hz (a 59.94 Hz panel reads 59 or 60, 143.86 reads 143 or 144). The
// refresh-aware frame caps (host/refresh_caps.h) divide this period, and a cap computed
// from 60 on a 59.94 Hz panel would be 0.1% fast: one extra frame queued every ~17 s.
//
// Windows: QueryDisplayConfig, whose path target carries the refresh as a rational
// (59940/1000). The window's monitor is matched by its GDI device name (\\.\DISPLAY1).
// Other platforms: 0 here. The renderer's own presentation engine (VK_EXT_present_timing
// or VK_GOOGLE_display_timing, which MoltenVK answers exactly) is asked first anyway
// (window.cpp, PublishDisplaySize), so macOS has an exact source; Linux without either
// extension falls back to SDL's whole Hz and says so.

#include "display_refresh.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <vector>

uint64_t DisplayRefresh_OsPeriodNs(void* nativeWindow)
{
    HWND hwnd = static_cast<HWND>(nativeWindow);
    if (!hwnd)
        return 0;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
        return 0;
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS)
        return 0;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(),
                           nullptr) != ERROR_SUCCESS)
        return 0;
    for (UINT32 i = 0; i < np; ++i)
    {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof src;
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS ||
            wcscmp(src.viewGdiDeviceName, mi.szDevice) != 0)
            continue;
        const DISPLAYCONFIG_RATIONAL r = paths[i].targetInfo.refreshRate;
        if (!r.Numerator || !r.Denominator)
            return 0;
        // period = 1 / (num / den) s = den * 1e9 / num ns
        return uint64_t(r.Denominator) * 1'000'000'000ull / uint64_t(r.Numerator);
    }
    return 0;
}
#else
uint64_t DisplayRefresh_OsPeriodNs(void*)
{
    return 0;
}
#endif
