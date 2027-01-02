// Background reaper for retired search objects. The UI thread hands work off without waiting for
// joins; the single worker drains the queue in retirement order and joins on shutdown.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace atrium {

class AsyncCleanup {
public:
    AsyncCleanup();
    ~AsyncCleanup();

    AsyncCleanup(const AsyncCleanup&) = delete;
    AsyncCleanup& operator=(const AsyncCleanup&) = delete;

    void Enqueue(std::function<void()> work);

private:
    void Run();

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> work_;
    bool closing_ = false;
    std::thread worker_;
};

} // namespace atrium
