// A minimal fork-join pool. The caller works too, and nothing allocates per call.
#pragma once
#if defined(__wasm__)
namespace fp {
struct Jobs {
    explicit Jobs(int = 1) {}
    int width() const { return 1; }
    template <class Fn>
    void parallelFor(int n, Fn&& fn) { for (int i = 0; i < n; ++i) fn(i); }
};
}
#else
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
namespace fp {
class Jobs {
public:
    explicit Jobs(int threads = (int)std::thread::hardware_concurrency()) {
        for (int i = 1; i < threads; ++i) pool_.emplace_back([this] { loop(); });
    }
    ~Jobs() {
        { std::lock_guard l(m_); quit_ = true; ++gen_; }
        wake_.notify_all();
        for (auto& t : pool_) t.join();
    }
    Jobs(const Jobs&) = delete;
    Jobs& operator=(const Jobs&) = delete;
    int width() const { return (int)pool_.size() + 1; }

    template <class Fn>
    void parallelFor(int n, Fn&& fn) {
        using T = std::remove_reference_t<Fn>;
        {
            std::lock_guard l(m_);
            call_ = [](void* c, int i) { (*static_cast<T*>(c))(i); };
            ctx_ = (void*)&fn;
            count_ = n;
            next_.store(0, std::memory_order_relaxed);
            busy_ = (int)pool_.size();
            ++gen_;
        }
        wake_.notify_all();
        drain();
        // Every worker checks in before we return, so none can see a stale job.
        std::unique_lock l(m_);
        idle_.wait(l, [&] { return busy_ == 0; });
    }

private:
    void drain() {
        for (int i; (i = next_.fetch_add(1, std::memory_order_relaxed)) < count_;) call_(ctx_, i);
    }
    void loop() {
        unsigned seen = 0;
        for (;;) {
            {
                std::unique_lock l(m_);
                wake_.wait(l, [&] { return gen_ != seen; });
                seen = gen_;
                if (quit_) return;
            }
            drain();
            std::lock_guard l(m_);
            if (--busy_ == 0) idle_.notify_one();
        }
    }
    std::vector<std::thread> pool_;
    std::mutex m_;
    std::condition_variable wake_, idle_;
    void (*call_)(void*, int) = nullptr;
    void* ctx_ = nullptr;
    int count_ = 0, busy_ = 0;
    unsigned gen_ = 0;
    bool quit_ = false;
    std::atomic<int> next_{0};
};
}  // namespace fp
#endif
