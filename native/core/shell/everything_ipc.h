// Everything SDK IPC for Spotlight. Everything 1.5 answers the SDK 3 named-pipe protocol
// (Everything3_*); Everything 1.4 uses the SDK 2 window-message protocol (Everything_*),
// which Everything 1.5 answers as well. The wire layouts below follow voidtools' official
// Everything SDK 2 and SDK 3 headers and source (MIT, David Carpenter / voidtools).
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace atrium::everything::ipc {

// Endpoints the client talks to. The defaults are the names the Everything SDK uses.
struct Target {
    std::wstring sdk2WindowClass = L"EVERYTHING_TASKBAR_NOTIFICATION";
    std::vector<std::wstring> sdk3Pipes; // empty: SDK 3's default candidates for this session
};

struct Item {
    std::wstring path;
    bool folder = false;
    // Mirrors filesearch::Result for transport parity. SDK 3 and SDK 2 Query2 provide these from
    // Everything's index; the legacy SDK 2 QueryW reply only carries path/name and leaves them zero.
    std::uint64_t size = 0;
    FILETIME modified{};
};

struct Exchange {
    bool ok = false;
    bool namedPipe = false; // true: SDK 3 named pipe (Everything 1.5); false: SDK 2 window messages
    std::vector<Item> items;
    std::uint64_t totalMatches = 0; // all matches, including those beyond the returned viewport
};

// One search: Everything 1.5's SDK 3 named pipe first, then the SDK 2 window-message IPC that
// both Everything 1.4 and 1.5 answer. Bounded by timeoutMs. Search text is passed through
// verbatim, with the SDK defaults (name ascending, no match-path override). If `cancel` is set
// and becomes true, outstanding pipe waits and response parsing are aborted promptly.
Exchange Query(const std::wstring& text, size_t maxResults, DWORD timeoutMs, const Target& target = {}, const std::atomic<bool>* cancel = nullptr);

// Whether the SDK 2 IPC window exists (Everything 1.4 and 1.5 both create it while running).
bool EndpointPresent(const std::wstring& sdk2WindowClass = L"EVERYTHING_TASKBAR_NOTIFICATION");

// SDK 3's default pipe candidates for this process session: the unnamed instance (session pipe,
// then the legacy unnamed pipe) and the same pair for the 1.5a alpha instance.
std::vector<std::wstring> DefaultNamedPipes();

namespace sdk2 {

inline constexpr DWORD kCopyDataQueryW = 2;                   // EVERYTHING_IPC_COPYDATAQUERYW
inline constexpr DWORD kCopyDataQuery2W = 18;                 // EVERYTHING_IPC_COPYDATA_QUERY2W
inline constexpr DWORD kRequestFullPathAndName = 0x00000004;  // EVERYTHING_IPC_QUERY2_REQUEST_FULL_PATH_AND_NAME
inline constexpr DWORD kRequestExtension = 0x00000008;        // EVERYTHING_IPC_QUERY2_REQUEST_EXTENSION
inline constexpr DWORD kRequestSize = 0x00000010;             // EVERYTHING_IPC_QUERY2_REQUEST_SIZE
inline constexpr DWORD kRequestDateCreated = 0x00000020;      // EVERYTHING_IPC_QUERY2_REQUEST_DATE_CREATED
inline constexpr DWORD kRequestDateModified = 0x00000040;     // EVERYTHING_IPC_QUERY2_REQUEST_DATE_MODIFIED
inline constexpr DWORD kRequestDateAccessed = 0x00000080;     // EVERYTHING_IPC_QUERY2_REQUEST_DATE_ACCESSED
inline constexpr DWORD kRequestAttributes = 0x00000100;       // EVERYTHING_IPC_QUERY2_REQUEST_ATTRIBUTES
inline constexpr DWORD kSortNameAscending = 1;                // EVERYTHING_SORT_NAME_ASCENDING
inline constexpr DWORD kReplyMessage = 0;                     // EVERYTHING_IPC_COPYDATA_QUERYREPLY

std::vector<std::uint8_t> BuildQuery2W(const std::wstring& text, size_t maxResults, DWORD replyWindow, DWORD replyMessage = kReplyMessage);
std::vector<std::uint8_t> BuildLegacyQueryW(const std::wstring& text, size_t maxResults, DWORD replyWindow, DWORD replyMessage = kReplyMessage);
bool ParseList2W(const std::uint8_t* data, size_t size, size_t maxResults, std::vector<Item>& items, std::uint64_t* totalMatchesOut = nullptr);
bool ParseLegacyListW(const std::uint8_t* data, size_t size, size_t maxResults, std::vector<Item>& items, std::uint64_t* totalMatchesOut = nullptr);

} // namespace sdk2

namespace sdk3 {

inline constexpr DWORD kCommandSearch = 7;
inline constexpr DWORD kResponseOkMoreData = 100;
inline constexpr DWORD kResponseOk = 200;
inline constexpr DWORD kSearchFlagTotalSize = 0x00000800;
inline constexpr DWORD kSearchFlag64Bit = 0x00004000;
// Wire IDs and value types pinned from voidtools/everything_sdk3 commit
// 4b4393519f79249e781cf40d1306d20519330c58 (SDK 3.0.1.12, 2026-10-16).
// Everything3.h: EVERYTHING3_PROPERTY_ID_FULL_PATH = 240 (PSTRING_FILE_OR_FOLDER_REFERENCE = 15),
// SIZE = 2 and DATE_MODIFIED = 5 (UINT64 = 5), ATTRIBUTES = 8 (DWORD = 3).
// Each result item begins with one item-flags byte (Everything3.c: FOLDER = 0x01, ROOT = 0x02).
inline constexpr DWORD kPropertyIdName = 0;
inline constexpr DWORD kPropertyIdPath = 1;
inline constexpr DWORD kPropertyIdSize = 2;
inline constexpr DWORD kPropertyIdDateModified = 5;
inline constexpr DWORD kPropertyIdAttributes = 8;
inline constexpr DWORD kPropertyIdFullPath = 240;

// The SDK 3 search request payload (everything after the 8-byte IPC message header):
// flags, VLQ-length UTF-8 search text, size_t viewport offset/count, and requests for
// FULL_PATH, SIZE, DATE_MODIFIED and ATTRIBUTES with the SDK's default name-ascending sort.
// Metadata comes from Everything's index, so callers never stat result paths on disk.
// Returns empty on encoding failure.
std::vector<std::uint8_t> BuildSearchRequest(const std::wstring& text, size_t maxResults);
bool ParseSearchResponse(const std::uint8_t* data, size_t size, std::vector<Item>& items, std::uint64_t* totalMatchesOut = nullptr, ULONGLONG deadline = 0,
                         const std::atomic<bool>* cancel = nullptr);

} // namespace sdk3

} // namespace atrium::everything::ipc
