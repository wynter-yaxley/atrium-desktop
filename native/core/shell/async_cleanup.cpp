#include "shell/async_cleanup.h"

#include <utility>

namespace atrium {

AsyncCleanup::AsyncCleanup() : worker_([this] { Run(); }) {}

AsyncCleanup::~AsyncCleanup()
{
    {
        std::lock_guard lock(mutex_);
        closing_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void AsyncCleanup::Enqueue(std::function<void()> work)
{
    if (!work)
        return;
    {
        std::lock_guard lock(mutex_);
        if (closing_)
            return;
        work_.push_back(std::move(work));
    }
    wake_.notify_one();
}

void AsyncCleanup::Run()
{
    for (;;) {
        std::function<void()> work;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return closing_ || !work_.empty(); });
            if (work_.empty())
                return; // closing and drained
            work = std::move(work_.front());
            work_.pop_front();
        }
        work();
    }
}

} // namespace atrium
