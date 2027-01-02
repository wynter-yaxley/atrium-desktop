#include "shell/everything_search.h"

#include "shell/everything_ipc.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace atrium::everything {

struct Search::Impl {
    struct Request {
        uint32_t id = 0;
        std::wstring text;
        size_t maxResults = 0;
    };
    struct Outcome {
        std::vector<filesearch::Result> results;
        uint64_t totalMatches = 0;
        bool ok = false;
    };

    HWND notify = nullptr;
    UINT message = 0;
    Options options;

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Request> pending;
    std::map<uint32_t, Outcome> ready;
    bool stop = false;
    uint32_t latestId = 0;
    std::shared_ptr<std::atomic<bool>> activeCancel; // guarded by mutex; signals the in-flight query
    std::thread worker;

    explicit Impl(HWND wnd, UINT msg, Options opts) : notify(wnd), message(msg), options(std::move(opts))
    {
        worker = std::thread([this] { Run(); });
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl()
    {
        RequestStop();
        if (worker.joinable())
            worker.join();
    }

    void RequestStop()
    {
        {
            std::lock_guard lock(mutex);
            stop = true;
            if (activeCancel)
                activeCancel->store(true, std::memory_order_relaxed);
            pending.clear();
            ready.clear();
        }
        wake.notify_all();
    }

    Outcome QueryEverything(const std::wstring& text, size_t maxResults, const std::atomic<bool>& cancelled) const
    {
        Outcome outcome;
        if (text.empty() || maxResults == 0)
            return outcome;
        const ipc::Exchange exchange = ipc::Query(text, maxResults, options.timeoutMs, options.target, &cancelled);
        if (cancelled.load(std::memory_order_relaxed))
            return outcome;
        outcome.ok = exchange.ok;
        if (!exchange.ok)
            return outcome;
        outcome.totalMatches = exchange.totalMatches;
        outcome.results.reserve(std::min(exchange.items.size(), maxResults));
        for (const ipc::Item& item : exchange.items) {
            if (outcome.results.size() >= maxResults)
                break;
            if (cancelled.load(std::memory_order_relaxed))
                return Outcome{};
            if (item.path.empty())
                continue;
            outcome.results.push_back({item.path, item.folder, item.size, item.modified});
        }
        outcome.totalMatches = std::max(outcome.totalMatches, static_cast<uint64_t>(outcome.results.size()));
        return outcome;
    }

    void Run()
    {
        for (;;) {
            Request request;
            std::shared_ptr<std::atomic<bool>> cancel;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return stop || !pending.empty(); });
                if (stop)
                    return;
                request = std::move(pending.front());
                pending.pop_front();
                cancel = std::make_shared<std::atomic<bool>>(false);
                activeCancel = cancel;
            }
            Outcome outcome = QueryEverything(request.text, request.maxResults, *cancel);
            bool publish = false;
            {
                std::lock_guard lock(mutex);
                if (activeCancel == cancel)
                    activeCancel.reset();
                if (stop)
                    return;
                if (!cancel->load(std::memory_order_relaxed) && request.id == latestId) {
                    ready.clear();
                    ready.emplace(request.id, std::move(outcome));
                    publish = true;
                }
            }
            if (publish && notify)
                PostMessageW(notify, message, WPARAM(request.id), 0);
        }
    }
};

Search::Search(HWND notify, UINT message, Options options) : impl_(std::make_unique<Impl>(notify, message, std::move(options))) {}

Search::~Search() = default;

void Search::Stop() { impl_->RequestStop(); }

uint32_t Search::Query(const std::wstring& text, size_t maxResults)
{
    std::lock_guard lock(impl_->mutex);
    const uint32_t id = filesearch::NextSearchRequestId();
    impl_->latestId = id;
    if (impl_->activeCancel)
        impl_->activeCancel->store(true, std::memory_order_relaxed); // abandon the stale in-flight query
    impl_->pending.clear();
    impl_->pending.push_back({id, text, maxResults});
    impl_->ready.clear(); // an unconsumed answer for an older query is dead now
    impl_->wake.notify_one();
    return id;
}

bool Search::Take(uint32_t requestId, std::vector<filesearch::Result>& out, uint64_t* totalMatchesOut, bool* okOut)
{
    std::lock_guard lock(impl_->mutex);
    const auto it = impl_->ready.find(requestId);
    if (it == impl_->ready.end())
        return false;
    out = std::move(it->second.results);
    if (totalMatchesOut)
        *totalMatchesOut = it->second.totalMatches;
    if (okOut)
        *okOut = it->second.ok;
    impl_->ready.erase(it);
    return true;
}

} // namespace atrium::everything
