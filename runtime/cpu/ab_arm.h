#pragma once
// ===================================================================================
// A/B ARMS THAT ALTERNATE INSIDE ONE RUN
// ===================================================================================
//
// WHY THIS EXISTS. On a laptop whose clock follows its power limit, two runs a few minutes
// apart differ by more than most changes are worth (2026-12-21: ~10% drift in an evening).
// Neighbouring blocks of frames in ONE run do not. Three options had already grown their own
// "=N alternates every N swaps" spelling; this is that idea once, for any switch.
//
//   CZ_FOO=<value>            sets the switch, as always (0 = off, the control)
//   CZ_AB=CZ_FOO:120          alternates CZ_FOO every 120 frames: on in even blocks, 0 in odd
//   CZ_AB=CZ_FOO,CZ_BAR,NULL:60   takes turns: FOO, none, BAR, none, NULL, none, FOO...
//                             (a name nothing reads, such as NULL, measures the noise)
//
// Only a switch that may change between two frames can use it. Read a run with
// tools/ab_blocks.py, which pairs each "on" block with its two "off" neighbours.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ab
{
// The renderer's frame index, the one the CZ_VK_FRAME_TRACE rows carry.
inline std::atomic<uint64_t> g_frame{ 0 };

struct Arm
{
    int on;               // the value when on (0 = the switch is off)
    uint32_t period = 0;  // 0 = constant
    uint32_t turn = 0, turns = 1;

    Arm(const char* name, int dflt)
    {
        const char* e = getenv(name);
        on = e && *e ? atoi(e) : dflt;
        const char* s = getenv("CZ_AB");
        const char* colon = s ? strchr(s, ':') : nullptr;
        if (colon)
        {
            uint32_t n = 0;
            bool mine = false;
            for (const char* p = s; p < colon; ++n)
            {
                const char* q = p;
                while (q < colon && *q != ',')
                    ++q;
                if (size_t(q - p) == strlen(name) && strncmp(p, name, size_t(q - p)) == 0)
                {
                    mine = true;
                    turn = n;
                }
                p = q + 1;
            }
            if (mine && atoi(colon + 1) > 0)
            {
                period = uint32_t(atoi(colon + 1));
                turns = n;
                if (!on)
                    on = 1;
                fprintf(stderr, "[ab] %s=%d alternates: turn %u of %u, blocks of %u frames\n",
                        name, on, turn + 1, turns, period);
                return;
            }
        }
        if (e && *e)
            fprintf(stderr, "[ab] %s=%d\n", name, on);
    }
    int Get() const
    {
        if (!period)
            return on;
        const uint64_t block = g_frame.load(std::memory_order_relaxed) / period;
        return (block & 1) == 0 && (block >> 1) % turns == turn ? on : 0;
    }
};
} // namespace ab
