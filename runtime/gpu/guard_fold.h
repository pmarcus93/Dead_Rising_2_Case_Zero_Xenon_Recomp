// The content guard's hash with ARM's AES instructions (GuardFold in vk_renderer.cpp).
//
// WHY. The guard hashes every vertex stream and texture the frame reads, to see whether the
// title rewrote it. At the crowd on an iPad Air M1 that is about 40 M instructions a frame, as
// many as the title's Main Thread, and there the energy of a frame decides how long the clock
// lasts (docs/ipad.md). The portable fold multiplies 8 bytes at a time, because NEON has no
// 64-bit multiply. One AESE + AESMC pair mixes 16 bytes, so the same bytes need about half the
// instructions.
//
// WHAT IT DETECTS. Every byte is still read. A round is a bijection of (state XOR data), so a
// change inside one 16-byte block always reaches the 128-bit result, and only the last step,
// to 64 bits, can lose it. Changes in several blocks can cancel, as they can in the portable
// fold, but only when the later one happens to match what the rounds made of the earlier one.
// The VALUE differs from the portable fold's, which is safe
// because a guard is only ever compared with one from the same process (never mix the two).
//
// Checked by tools/guard_fold_test.cpp. Not cryptographic, and not meant to be.
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(__aarch64__) && defined(__ARM_FEATURE_AES)
#define CZ_GUARD_FOLD_AES 1
#include <arm_neon.h>

// Buffers shorter than this are left to the portable fold: the set-up would cost more.
constexpr size_t kGuardAesMin = 128;

// Folds the whole 128-byte blocks of [p, p + n) into `h` and says in `done` how many bytes that
// was. The caller folds the rest. n must be at least kGuardAesMin.
inline uint64_t GuardFoldAes(uint64_t h, const uint8_t* p, size_t n, size_t& done)
{
    // Eight lanes, because a round has a latency of about 3 cycles and several run at once.
    uint8x16_t s[8];
    for (int k = 0; k < 8; ++k)   // different seeds, so that two lanes swapping data shows
        s[k] = vreinterpretq_u8_u64(vcombine_u64(
            vcreate_u64(h ^ (uint64_t(k) * 0x9E3779B97F4A7C15ull)),
            vcreate_u64(h + uint64_t(k + 1) * 0xC2B2AE3D27D4EB4Full)));
    size_t i = 0;
    for (; i + 128 <= n; i += 128)
    {
        const uint8x16x4_t a = vld1q_u8_x4(p + i), b = vld1q_u8_x4(p + i + 64);
        for (int k = 0; k < 4; ++k)
        {
            s[k] = vaesmcq_u8(vaeseq_u8(s[k], a.val[k]));
            s[k + 4] = vaesmcq_u8(vaeseq_u8(s[k + 4], b.val[k]));
        }
    }
    uint8x16_t t = s[0];
    for (int k = 1; k < 8; ++k)
        t = vaesmcq_u8(vaeseq_u8(t, s[k]));
    // Two more rounds: one spreads a byte to 4 bytes, two to all 16.
    t = vaesmcq_u8(vaeseq_u8(t, vdupq_n_u8(0x5A)));
    t = vaesmcq_u8(vaeseq_u8(t, vdupq_n_u8(0xA5)));
    const uint64x2_t q = vreinterpretq_u64_u8(t);
    done = i;
    return vgetq_lane_u64(q, 0) ^ vgetq_lane_u64(q, 1);
}
#endif
