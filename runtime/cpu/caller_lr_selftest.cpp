// Behavioural self-test for XenonRecomp patch 0018's caller-LR tracking
// (CZ_CALLER_LR_SELFTEST=1).
//
// WHY THIS EXISTS
// ---------------
// skip_lr removed the per-call LR store; the behavioural hooks that use caller LR as
// their call-site discriminator are now gated on a value the recompiler writes only
// for the addresses in config/caller_lr.toml (plus tail-branch closure and bctrl).
// The generated-code check (tools/verify_caller_lr.py) proves the stores are emitted;
// this test drives the real hook functions with controlled contexts so a wrong gate,
// a stale value or a host-trampoline leak fails loudly. Run with
//   CZ_CALLER_LR_SELFTEST=1 CZ_XLIVE_COOP=1 CZ_COOP_ITEM_SYNC=0
// (CZ_XLIVE_COOP enables the XamGetSystemVersion positive check; CZ_COOP_ITEM_SYNC=0
// keeps the coop_items publisher from doing guest work outside the level).
//
// Covers: XamGetSystemVersion's wrapper range, online_log's joiner-ready trigger,
// coop_items' bring-item substitution at 0x823E7450 and the host GuestCall stale-LR
// clear. Zombie heap, FOV substitution and the camera capture are exercised by the
// live boot/route logs (docs/register-locals.md); coop_outfit_default's level-start
// gate is checked at the generated call site by tools/verify_caller_lr.py (no local
// two-instance co-op harness exists).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ppc_recomp_shared.h"
#include "caller_lr.h"
#include "../kernel/heap.h"
#include "../kernel/memory.h"
#include "../kernel/xlive_session.h"

// sub_8255B910 and __imp__XamGetSystemVersion are already declared by
// ppc_recomp_shared.h with the generated linkage.
bool CoopItems_CallerLrSelfTest();

// globals owned by kernel/coop_outfit_default.cpp (used to prove the trigger fires)
extern bool g_hostDressPending;
extern bool g_hostDressArmedByReady;

void CallerLr_SelfTest()
{
    const char* on = std::getenv("CZ_CALLER_LR_SELFTEST");
    if (!on || !*on || *on == '0')
        return;

    bool ok = true;
    auto check = [&](bool cond, const char* what) {
        if (!cond)
        {
            ok = false;
            fprintf(stderr, "[caller-lr-test] FAIL: %s\n", what);
        }
    };

    // 1. XamGetSystemVersion: only the two co-op wrapper ranges hear the version.
    {
        if (!XliveSession_Enabled())
        {
            const char* coop = std::getenv("CZ_XLIVE_COOP");
            if (coop && coop[0] == '1')
                XliveSession_Start();
        }
        PPCContext ctx{};
        ctx.lr = 0x825F20A0u;   // in sub_825F2078..sub_825F21A8
        __imp__XamGetSystemVersion(ctx, g_memory.base);
        const uint32_t insideDetails = ctx.r3.u32;

        ctx = PPCContext{};
        ctx.lr = 0x825F221Cu;   // in sub_825F21F0..sub_825F22E8
        __imp__XamGetSystemVersion(ctx, g_memory.base);
        const uint32_t insideMigrate = ctx.r3.u32;

        ctx = PPCContext{};
        ctx.lr = 0x825DFB38u;   // the other (non-session) wrapper
        __imp__XamGetSystemVersion(ctx, g_memory.base);
        const uint32_t outside = ctx.r3.u32;

        if (XliveSession_Enabled())
        {
            check(insideDetails == 0x200CE900u,
                  "XamGetSystemVersion returns the session version in sub_825F2078");
            check(insideMigrate == 0x200CE900u,
                  "XamGetSystemVersion returns the session version in sub_825F21F0");
        }
        else
        {
            fprintf(stderr, "[caller-lr-test] note: CZ_XLIVE_COOP is not set; "
                            "XamGetSystemVersion positive check skipped\n");
            check(insideDetails == 0 && insideMigrate == 0,
                  "XamGetSystemVersion returns 0 when co-op is disabled");
        }
        check(outside == 0, "XamGetSystemVersion returns 0 outside the session wrappers");
    }

    // 2. online_log sub_8255B910's joiner-ready trigger at 0x8257CE78, plus the host
    //    default-outfit pending flag it arms.
    {
        uint8_t* host = static_cast<uint8_t*>(g_heap.Alloc(0x4000));
        if (!host)
        {
            check(false, "scratch heap for sub_8255B910");
        }
        else
        {
            std::memset(host, 0, 0x4000);
            const uint32_t va = g_memory.MapVirtual(host);
            const bool wasPending = g_hostDressPending;
            const bool wasArmed = g_hostDressArmedByReady;
            g_hostDressPending = true;
            g_hostDressArmedByReady = false;

            PPCContext ctx{};
            ctx.r1.u64 = va + 0x3000;
            ctx.r4.u64 = 0xFFFFFFFFu;   // makes the original function return at once
            ctx.r5.u64 = 0;             // OnlineLogLine skips a null format
            ctx.r6.u64 = 0x8207B308u;   // FLOW_COMMAND_READY_FOR_PLAY
            ctx.lr = 0;
            sub_8255B910(ctx, g_memory.base);
            check(!g_hostDressArmedByReady,
                  "sub_8255B910 ignores the ready command from a different caller LR");

            ctx = PPCContext{};
            ctx.r1.u64 = va + 0x3000;
            ctx.r4.u64 = 0xFFFFFFFFu;
            ctx.r5.u64 = 0;
            ctx.r6.u64 = 0x8207B308u;
            ctx.lr = 0x8257CE78u;
            sub_8255B910(ctx, g_memory.base);
            check(g_hostDressArmedByReady,
                  "sub_8255B910 arms the joiner dress from caller LR 0x8257CE78");

            g_hostDressPending = wasPending;
            g_hostDressArmedByReady = wasArmed;
            g_heap.Free(host);
        }
    }

    // 3. coop_items bring-item substitution + host-trampoline stale-LR clear.
    ok = CoopItems_CallerLrSelfTest() && ok;

    if (ok)
        fprintf(stderr, "[caller-lr-test] OK: tracked caller identity holds "
                        "(XamGetSystemVersion wrappers, online ready trigger, "
                        "GetUserPlayer 0x823E7450, GuestCall clear)\n");
    else
    {
        fprintf(stderr, "[caller-lr-test] FAILED\n");
        std::exit(1);
    }
}
