// Everything linkage for Spotlight: query the user's existing Everything database through the
// Everything 1.4/1.5 SDK IPC (Everything 1.5's named pipe, else the window-message protocol
// both 1.4 and 1.5 answer). No indexer service is started and no client process is launched.
#pragma once

#include "shell/everything_ipc.h"
#include "shell/file_search.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace atrium::everything {

struct Options {
    std::wstring executablePath; // kept for source compatibility; the SDK IPC needs no executable
    DWORD timeoutMs = 5000;      // per query
    size_t maxResults = 200;
    ipc::Target target; // default Everything endpoints; tests can isolate a server
};

class Search {
public:
    Search(HWND notify, UINT message, Options options = {});
    ~Search();
    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;

    // Signals the worker to abandon the current query and exit without waiting. The destructor
    // joins the worker; UI code retires the object on a background cleanup queue.
    void Stop();
    uint32_t Query(const std::wstring& text, size_t maxResults);
    bool Take(uint32_t requestId, std::vector<filesearch::Result>& out, uint64_t* totalMatchesOut = nullptr, bool* okOut = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace atrium::everything
