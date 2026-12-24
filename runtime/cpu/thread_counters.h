#pragma once
#include <atomic>
#include <cstdint>

// CZ_THREAD_COUNTERS=<frames> (Apple only): why does a thread need more CPU time than before?
//
// CPU milliseconds cannot say. The same work takes longer on a slow core, at a lower clock,
// or when it waits for memory another thread is using, and more work takes longer too. The
// CPU's own counters separate the four, per thread:
//
//   instructions a frame    the amount of work
//   cycles / instruction    waiting, mostly for memory
//   cycles / CPU second     the clock the thread really got
//   share on the E cores    where the scheduler put it
//
// The kernel only lets a thread read its OWN counters, so each thread calls Tick() somewhere
// it passes several times a frame and prints its own line. Guest threads do it where they
// wait (GuestThread::WaitScope).
namespace ThreadCounters
{
extern const bool g_on;
extern std::atomic<uint64_t> g_frames;

void Report(const char* name);   // `name` null: a guest thread, named by the title

inline void Frame() { g_frames.fetch_add(1, std::memory_order_relaxed); }
inline void Tick(const char* name = nullptr)
{
    if (g_on)
        Report(name);
}
}   // namespace ThreadCounters
