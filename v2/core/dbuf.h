// core/dbuf.h: a double buffer the tick publishes and any thread reads (detours on engine job threads).
// Audit 2026-12-08: the plain pattern (fill 1 - idx, flip idx) lets the writer refill a buffer a reader that stalled for a
// tick is still scanning, so a reader could pair one entry's key with another entry's value. Here a reader registers on
// the buffer it reads and re-checks the index (seq_cst, so the writer's check and the reader's registration cannot both
// miss each other); the writer waits for the registrations on the buffer it is about to refill. Readers hold it for one
// short scan; the writer is the single tick thread.
#pragma once
#include <atomic>
#include <windows.h>

namespace v2 {

template <class T>
class DoubleBuf {
public:
    // Writer (one thread): fill the returned buffer completely, then Publish().
    T& BeginWrite() {
        const int n = 1 - m_idx.load(std::memory_order_seq_cst);
        while (m_readers[n].load(std::memory_order_seq_cst) != 0) YieldProcessor();
        return m_buf[n];
    }
    void Publish() { m_idx.store(1 - m_idx.load(std::memory_order_relaxed), std::memory_order_seq_cst); }

    // Reader (any thread): the current buffer, stable while the Reader lives.
    class Reader {
    public:
        explicit Reader(DoubleBuf& d) : m_d(d) {
            for (;;) {
                m_i = d.m_idx.load(std::memory_order_seq_cst);
                d.m_readers[m_i].fetch_add(1, std::memory_order_seq_cst);
                if (d.m_idx.load(std::memory_order_seq_cst) == m_i) break;
                d.m_readers[m_i].fetch_sub(1, std::memory_order_seq_cst);
            }
        }
        ~Reader() { m_d.m_readers[m_i].fetch_sub(1, std::memory_order_release); }
        Reader(const Reader&) = delete;
        Reader& operator=(const Reader&) = delete;
        const T& operator*() const { return m_d.m_buf[m_i]; }
        const T* operator->() const { return &m_d.m_buf[m_i]; }
    private:
        DoubleBuf& m_d;
        int m_i = 0;
    };

private:
    T m_buf[2] = {};
    std::atomic<int> m_idx{0};
    std::atomic<int> m_readers[2] = {};
};

}  // namespace v2
