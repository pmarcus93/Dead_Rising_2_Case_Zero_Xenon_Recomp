#pragma once
#include <cstdint>

// The exact refresh period (ns) of the monitor the native window (an HWND on Windows) is
// on, from the OS; 0 where the OS gives no rational refresh or the query fails.
uint64_t DisplayRefresh_OsPeriodNs(void* nativeWindow);
