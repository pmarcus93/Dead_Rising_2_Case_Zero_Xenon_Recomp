// Test for the AES content-guard hash (runtime/gpu/guard_fold.h).
//
// Why this exists: a guard that misses a change serves last frame's vertices or texture, which
// shows as a stale picture and logs nothing. So the property to test is "a change always
// changes the hash", for a change anywhere in the buffer, not the hash's value.
//
// It checks: every one-bit change at every position; for every two 16-byte blocks, their top
// bits flipped together (which a multiply-only fold can cancel), the same random change in both,
// and the two swapped; that the hash never reads past the end and says how much it folded; and
// that 200,000 near-identical buffers give no collision. The bytes after the last whole 128 are
// folded by GuardFold's older loop in vk_renderer.cpp, which this does not test.
//
// Build and run (Apple silicon; elsewhere it says there is nothing to test):
//     clang++ -std=c++20 -O2 -fsanitize=address -o /tmp/gft tools/guard_fold_test.cpp && /tmp/gft
//
// Shown capable of failing: with -DBREAK=1 (one lane is dropped from the result) it must fail.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <unordered_set>
#include <vector>

#include "../runtime/gpu/guard_fold.h"

#ifndef CZ_GUARD_FOLD_AES
int main() { puts("no AES instructions here: the portable fold is used, nothing to test"); }
#else
static uint64_t Hash(const uint8_t* p, size_t n)
{
    size_t done = 0;
#ifdef BREAK
    std::vector<uint8_t> c(p, p + n);
    for (size_t i = 0; i + 128 <= n; i += 128)
        memset(&c[i + 48], 0, 16);
    return GuardFoldAes(7, c.data(), n, done);
#else
    const uint64_t h = GuardFoldAes(7, p, n, done);
    if (done != n / 128 * 128)
    {
        printf("FAIL: folded %zu of %zu bytes\n", done, n);
        exit(1);
    }
    return h;
#endif
}

int main()
{
    std::mt19937_64 rng(1);
    size_t checks = 0, missed = 0;
    auto expect = [&](bool differs) { ++checks; missed += !differs; };
    for (size_t n : { size_t(128), size_t(250), size_t(2048) })
    {
        for (int fill = 0; fill < 2; ++fill)   // random data, and all zero
        {
            // Exactly n bytes on the heap, so AddressSanitizer sees any read past the end.
            std::unique_ptr<uint8_t[]> b(new uint8_t[n]);
            for (size_t i = 0; i < n; ++i)
                b[i] = fill ? 0 : uint8_t(rng());
            const uint64_t h = Hash(b.get(), n);
            for (size_t bit = 0; bit < n / 128 * 128 * 8; ++bit)
            {
                b[bit / 8] ^= 1 << (bit % 8);
                expect(Hash(b.get(), n) != h);
                b[bit / 8] ^= 1 << (bit % 8);
            }
            for (size_t i = 0, whole = n / 128 * 128; i < whole; i += 16)
                for (size_t j = i + 16; j < whole; j += 16)
                {
                    b[i + 7] ^= 0x80, b[j + 7] ^= 0x80;
                    expect(Hash(b.get(), n) != h);
                    b[i + 7] ^= 0x80, b[j + 7] ^= 0x80;
                    const uint8_t at = rng() % 16, change = uint8_t(1 + rng() % 255);
                    b[i + at] ^= change, b[j + at] ^= change;
                    expect(Hash(b.get(), n) != h);
                    b[i + at] ^= change, b[j + at] ^= change;
                    if (memcmp(&b[i], &b[j], 16))
                    {
                        std::swap_ranges(&b[i], &b[i] + 16, &b[j]);
                        expect(Hash(b.get(), n) != h);
                        std::swap_ranges(&b[i], &b[i] + 16, &b[j]);
                    }
                }
        }
    }
    std::vector<uint8_t> b(256);
    std::unordered_set<uint64_t> seen;
    for (uint32_t i = 0; i < 200000; ++i)
    {
        memcpy(&b[(i % 16) * 16], &i, 4);
        expect(seen.insert(Hash(b.data(), b.size())).second);
    }
    printf("%s: %zu checks, %zu missed changes\n", missed ? "FAIL" : "ok", checks, missed);
    return missed != 0;
}
#endif
