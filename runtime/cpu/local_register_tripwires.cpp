// Tripwires on the guest entries that config/local_register_accepted.txt accepts as
// unreachable.
//
// WHY THIS EXISTS
// ---------------
// With XenonRecomp's `*_as_local` options a guest register is a C++ local that starts
// at zero in every function. tools/find_local_register_hazards.py lists the functions
// that read such a register before writing it, which only ABI-breaking code does:
// fragments of a larger function, entered with the parent's registers live. Each
// function on the accepted list was judged unreachable by census (no caller, no data
// word, no lis/addi pair, and for most of them the same code also runs as a label
// inside its real function).
//
// A census can miss an indirect call that builds the address some other way, and if
// one of these entries ever ran it would compute with zeros and say nothing. So each
// gets a strong override that reports the first entry loudly, with the caller's lr,
// and then calls through exactly as before. Never entered, it costs nothing.
//
// Keep this list and config/local_register_accepted.txt in step: the hazard tool fails
// if an accepted function has no tripwire here.
#include <atomic>
#include <cstdio>

#include "ppc_recomp_shared.h"
#include "caller_lr.h"

namespace
{
void Tripwire(const char* name, std::atomic<int>& hits, PPCContext& ctx)
{
    if (hits.fetch_add(1, std::memory_order_relaxed) < 4)
        fprintf(stderr,
                "[local-reg TRIPWIRE] %s ENTERED (lr=%s): accepted as unreachable in "
                "config/local_register_accepted.txt, and with register locals it reads "
                "registers its caller set. Report this line.\n",
                name, CZ_CALLER_LR_TEXT(ctx));
}
} // namespace

#define CZ_TRIPWIRE(addr)                                                              \
    extern "C" PPC_FUNC(__imp__sub_##addr);                                            \
    PPC_FUNC(sub_##addr)                                                               \
    {                                                                                  \
        static std::atomic<int> hits{ 0 };                                             \
        Tripwire("sub_" #addr, hits, ctx);                                             \
        __imp__sub_##addr(ctx, base);                                                  \
    }

CZ_TRIPWIRE(821C75C8)
CZ_TRIPWIRE(827D5BF4)
CZ_TRIPWIRE(8280FDE8)
CZ_TRIPWIRE(8280FDFC)
CZ_TRIPWIRE(82810280)
CZ_TRIPWIRE(8281028C)
CZ_TRIPWIRE(82991EA0)
