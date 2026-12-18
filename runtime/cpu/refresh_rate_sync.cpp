#include "refresh_rate_sync.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ppc_recomp_shared.h"

// THE GUEST'S CACHED REFRESH RATE, KEPT IN STEP WITH A LIVE FRAME CAP CHANGE (2026-12-18).
//
// The Frame Cap row changes the vblank period live (gpu/vd.cpp, Vd_SetFpsCapLive), but
// the title reads the refresh rate ONCE, at display bring-up, and keeps it. In
// sub_8284CA80 (the device's display setup, r3 = the D3D device) it calls
// VdQueryVideoMode and stores int(RefreshRate + 0.5) at dev+21764 (stfiwx, the 0.5 is the
// image constant at 0x82009E74). Its swap scheduler sub_82841878 then divides by that
// integer to judge how much of the current refresh has elapsed and whether to nudge the
// due tick forward by one. Launched at 30 fps (60 Hz reported) and switched to 60 fps
// (120 Hz delivered), the stale 60 makes that judgement read high and the scheduler adds
// a tick only SOMETIMES: measured on a 120 Hz MacBook screen with present pacing on, a
// launch at 60 fps showed 97-99% of frames held for exactly 2 refreshes, and the same
// session after 60 -> 30 -> 60 in the menu showed 67-76%, the rest split between 1 and 3.
//
// The fix: remember the device when the title sets it up, and on a live cap change write
// the new rate there in the title's own rounding. The scheduler's is the only direct load
// of that offset in the recompiled image. CZ_NO_REFRESH_SYNC=1 is the control arm.

extern "C" PPC_FUNC(__imp__sub_8284CA80);

namespace
{
constexpr uint32_t kRefreshOffset = 21764;   // dev+0x5504, int Hz
std::atomic<uint32_t> g_device{ 0 };
std::atomic<uint8_t*> g_base{ nullptr };
}   // namespace

PPC_FUNC(sub_8284CA80)
{
    const uint32_t dev = ctx.r3.u32;
    __imp__sub_8284CA80(ctx, base);
    g_base.store(base, std::memory_order_relaxed);
    g_device.store(dev, std::memory_order_release);
}

void RefreshRate_SyncGuest(float hz)
{
    if (getenv("CZ_NO_REFRESH_SYNC"))
    {
        fprintf(stderr, "[refresh] guest refresh rate left as cached at launch "
                        "(CZ_NO_REFRESH_SYNC)\n");
        return;
    }
    const uint32_t dev = g_device.load(std::memory_order_acquire);
    uint8_t* base = g_base.load(std::memory_order_relaxed);
    if (!dev || !base)
    {
        // Before display bring-up the title has not cached anything yet, and it will
        // read the new period itself (Vd_FillVideoMode reads it live).
        fprintf(stderr, "[refresh] display not set up yet — the title reads the new rate "
                        "at bring-up\n");
        return;
    }
    uint32_t be = 0;
    memcpy(&be, base + dev + kRefreshOffset, 4);
    const uint32_t old = __builtin_bswap32(be);
    const uint32_t now = uint32_t(hz + 0.5f);   // the title's own rounding
    // A sanity bound on what we are about to overwrite: a value outside any refresh rate
    // the runtime can report means the offset is not what this file says it is.
    if (old < 1 || old > 2000)
    {
        fprintf(stderr, "[refresh] dev %08X +%u reads %u, not a refresh rate — "
                        "left alone\n", dev, kRefreshOffset, old);
        return;
    }
    be = __builtin_bswap32(now);
    memcpy(base + dev + kRefreshOffset, &be, 4);
    fprintf(stderr, "[refresh] guest refresh rate %u -> %u Hz (the swap scheduler's "
                    "cached value)\n", old, now);
}
