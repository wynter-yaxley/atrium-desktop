// Fixed GNU find output: these checks also run on hosts without WSL.
#include "shell/file_search.h"
#include "shell/wsl_snapshot.h"

#include <gtest/gtest.h>

namespace {

using namespace atrium::filesearch;
using std::literals::operator""sv;

constexpr auto kHome = "/home/alice\0"
                       "1 d4096 1700000000.0 Projects\0"
                       "2 d4096 1700000000.0 财务 报表\0"
                       "3 f20480 1720000000.0 预算表.pdf\0"
                       "2 f90 1710000000.0 Main.cpp\0"
                       "2 f89 1710000000.0 main.cpp\0"
                       "1 f5 1700000000.0 notes.md\0"sv;

TEST(WslSearchTest, IdentifiesOnlyWslRequestsAndUserDistributions)
{
    EXPECT_FALSE(IsWslQuery(L"wsl"));
    EXPECT_FALSE(IsWslQuery(L"project-wsl:notes"));
    EXPECT_TRUE(IsWslQuery(L"WSL: report"));
    EXPECT_TRUE(IsWslQuery(LR"(\\wsl$\Debian\home\bob)"));
    EXPECT_FALSE(IsWslQuery(LR"(\\server\wsl\home)"));
    EXPECT_EQ(wsl::RunningNames("Ubuntu-24.04\r\ndocker-desktop\r\nDebian\r\n"), (std::vector<std::wstring>{L"Ubuntu-24.04", L"Debian"}));
    constexpr auto kNames = L"Ubuntu-22.04\r\nrancher-desktop\r\n"sv;
    EXPECT_EQ(wsl::RunningNames({reinterpret_cast<const char*>(kNames.data()), kNames.size() * sizeof(wchar_t)}), (std::vector<std::wstring>{L"Ubuntu-22.04"}));
}

TEST(WslSearchTest, RetainsHierarchyCaseAndExistingQueryFilters)
{
    wsl::Snapshot homes;
    ASSERT_TRUE(wsl::AppendHome(homes, L"Ubuntu", kHome));
    ASSERT_TRUE(wsl::AppendHome(homes, L"Debian",
                                "/home/bob\0"
                                "1 f60 1730000000.0 notes.md\0"sv));
    auto find = [&](std::wstring_view text) {
        std::vector<Result> rows;
        uint64_t total = 0;
        wsl::AddResults(homes, text, 20, false, rows, total);
        EXPECT_EQ(rows.size(), total);
        return rows;
    };
    const auto roots = find(L"wsl:");
    ASSERT_EQ(roots.size(), 2u);
    EXPECT_TRUE(roots.front().folder);
    EXPECT_EQ(roots.back().path, LR"(\\wsl.localhost\Debian\home\bob)");
    const auto pdf = find(L"wsl: /home/alice/Projects/ ysb ext:pdf size:>10kb");
    ASSERT_EQ(pdf.size(), 1u);
    EXPECT_EQ(pdf.front().path, LR"(\\wsl.localhost\Ubuntu\home\alice\Projects\财务 报表\预算表.pdf)");
    EXPECT_EQ(pdf.front().size, 20480u);
    EXPECT_EQ(find(LR"(\\wsl$\Ubuntu\home\alice\notes.md)").size(), 1u);
    const auto cpp = find(L"wsl:main.cpp");
    ASSERT_EQ(cpp.size(), 2u);
    EXPECT_NE(cpp[0].path, cpp[1].path);
    EXPECT_EQ(find(L"wsl: folder:Projects").size(), 1u);
}

TEST(WslSearchTest, MergesRankedResultsWithinLimitAndCountsAllMatches)
{
    wsl::Snapshot homes;
    ASSERT_TRUE(wsl::AppendHome(homes, L"Ubuntu", kHome));
    std::vector<Result> rows{{LR"(C:\project-notes.md)"}};
    uint64_t total = 1;
    wsl::AddResults(homes, L"notes.md", 1, false, rows, total);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_TRUE(IsWslPath(rows[0].path));
    EXPECT_EQ(total, 2u);
    rows = {{LR"(C:\notes.md)", false, 0, {1, 1}}};
    total = 1;
    wsl::AddResults(homes, L"notes.md", 2, true, rows, total);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_TRUE(IsWslPath(rows[0].path));
    EXPECT_EQ(rows[1].path, LR"(C:\notes.md)");
}

TEST(WslSearchTest, SkipsUnrepresentableSubtreesWithoutReparentingChildren)
{
    wsl::Snapshot homes;
    EXPECT_FALSE(wsl::AppendHome(homes, L"Debian",
                                 "/home/bob\0"
                                 "1 f1 1730000000.0 partial"sv));
    ASSERT_TRUE(wsl::AppendHome(homes, L"Debian",
                                "/home/bob\0"
                                "1 d1 1730000000.0 bad\\name\0"
                                "2 f1 1730000000.0 other.txt\0"
                                "1 f9 1730000000.0 safe.txt\0"sv));
    ASSERT_EQ(homes.size(), 1u);
    EXPECT_EQ(homes[0].Size(), 1u);
    EXPECT_EQ(homes[0].BuildPath(2), LR"(\\wsl.localhost\Debian\home\bob\safe.txt)");
}

TEST(WslSearchTest, DisabledServiceAndUserFoldersStillCompleteWslRequests)
{
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kFilesMessage = WM_APP + 0x126;
    {
        Options options;
        options.disableService = true;
        options.fallbackUserFolders = false;
        FileSearch search(notify, kFilesMessage, options);
        search.Start();
        const uint32_t id = search.Query(L"wsl:notes.md", 5, false, true);
        bool got = false;
        const ULONGLONG deadline = GetTickCount64() + 8000;
        while (!got && GetTickCount64() < deadline) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == kFilesMessage && static_cast<uint32_t>(msg.wParam) == id)
                    got = true;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!got)
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 25, QS_ALLINPUT);
        }
        EXPECT_TRUE(got) << "the monitor must refresh WSL snapshots even when no Windows file backend is used";
        std::vector<Result> results;
        std::uint64_t total = 99;
        if (got) {
            EXPECT_TRUE(search.Take(id, results, &total));
            EXPECT_GE(total, static_cast<std::uint64_t>(results.size()));
        }
        EXPECT_EQ(search.GetStatus().source, Source::None);
    }
    DestroyWindow(notify);
}

TEST(WslSearchTest, MergesWslMatchesIntoEverythingResultsWithoutDuplicates)
{
    const std::wstring wslReport = LR"(\\wsl.localhost\Ubuntu\home\bob\report.txt)";
    std::vector<Result> local{{LR"(C:\Notes\report.txt)"}, {wslReport}, {LR"(C:\Notes\other.txt)"}};
    std::vector<Result> linuxItems{{wslReport}, {LR"(\\wsl.localhost\Ubuntu\home\bob\report-final.txt)"}};
    wsl::MergeResults(local, std::move(linuxItems), L"report", 10, false);
    ASSERT_EQ(local.size(), 4u);
    EXPECT_EQ(std::ranges::count_if(local, [&](const Result& r) { return r.path == wslReport; }), 1);
    EXPECT_TRUE(std::ranges::any_of(local, [](const Result& r) { return r.path.ends_with(L"report-final.txt"); }));

    std::vector<Result> limited{{LR"(C:\Notes\report.txt)"}};
    wsl::MergeResults(limited, std::vector<Result>{{wslReport}}, L"report", 1, false);
    ASSERT_EQ(limited.size(), 1u);
    EXPECT_EQ(limited[0].path, LR"(C:\Notes\report.txt)");
}

} // namespace
