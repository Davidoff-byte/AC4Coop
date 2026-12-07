// core/spin.h: a tiny spin lock for short sections shared between the tick and engine/job-thread detours (copying a few
// words into or out of a ring). Never hold it across an engine call, a log write or a wait.
#pragma once
#include <windows.h>

namespace v2 {

class SpinLock {
public:
    void Lock() { while (InterlockedExchange(&m_v, 1)) YieldProcessor(); }
    void Unlock() { InterlockedExchange(&m_v, 0); }
private:
    volatile LONG m_v = 0;
};

class SpinGuard {
public:
    explicit SpinGuard(SpinLock& l) : m_l(l) { m_l.Lock(); }
    ~SpinGuard() { m_l.Unlock(); }
    SpinGuard(const SpinGuard&) = delete;
    SpinGuard& operator=(const SpinGuard&) = delete;
private:
    SpinLock& m_l;
};

}  // namespace v2
