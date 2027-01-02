// Everything SDK IPC tests: wire codecs, the SDK 3 named pipe transport, the SDK 2
// window-message transport (including the 1.4.0 legacy fallback), and a live smoke test
// when Everything is running on this machine.
#include "shell/everything_ipc.h"
#include "shell/everything_search.h"
#include "shell/async_cleanup.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace atrium::everything::ipc;

using Bytes = std::vector<std::uint8_t>;

constexpr UINT kFakeSendReplyMessage = WM_APP + 0x121;

void AppendU8(Bytes& out, std::uint8_t value) { out.push_back(value); }

void AppendU16(Bytes& out, std::uint16_t value)
{
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
}

void AppendU32(Bytes& out, std::uint32_t value)
{
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
}

void AppendU64(Bytes& out, std::uint64_t value)
{
    for (unsigned shift = 0; shift < 64; shift += 8)
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
}

void AppendSizeT(Bytes& out, size_t value)
{
    for (unsigned shift = 0; shift < sizeof(size_t) * 8; shift += 8)
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
}

void AppendVlq(Bytes& out, size_t value)
{
    if (value < 0xffu) {
        AppendU8(out, static_cast<std::uint8_t>(value));
        return;
    }
    value -= 0xffu;
    AppendU8(out, 0xff);
    if (value < 0xffffu) {
        AppendU16(out, static_cast<std::uint16_t>(value));
        return;
    }
    value -= 0xffffu;
    AppendU8(out, 0xff);
    AppendU8(out, 0xff);
    if (value < 0xffffffffu) {
        AppendU32(out, static_cast<std::uint32_t>(value));
        return;
    }
    value -= 0xffffffffu;
    for (int i = 0; i < 4; ++i)
        AppendU8(out, 0xff);
    AppendU64(out, static_cast<std::uint64_t>(value));
}

void WriteU32(Bytes& out, size_t offset, std::uint32_t value)
{
    for (size_t i = 0; i < 4; ++i)
        out[offset + i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xffu);
}

std::uint16_t GetU16(const std::uint8_t* data)
{
    std::uint16_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

std::uint32_t GetU32(const std::uint8_t* data)
{
    std::uint32_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

std::uint64_t GetU64(const std::uint8_t* data)
{
    std::uint64_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

std::uint32_t GetU32(const Bytes& data, size_t offset) { return GetU32(data.data() + offset); }

bool ReadVlq(const Bytes& data, size_t& pos, size_t& value)
{
    if (pos >= data.size())
        return false;
    const std::uint8_t byte = data[pos++];
    if (byte < 0xffu) {
        value = byte;
        return true;
    }
    if (pos + 2 > data.size())
        return false;
    const std::uint16_t word = GetU16(data.data() + pos);
    pos += 2;
    if (word < 0xffffu) {
        value = 0xffu + static_cast<size_t>(word);
        return true;
    }
    if (pos + 4 > data.size())
        return false;
    const std::uint32_t dword = GetU32(data.data() + pos);
    pos += 4;
    value = 0xffu + 0xffffu + static_cast<size_t>(dword);
    return true;
}

size_t ReadSizeT(const Bytes& data, size_t& pos)
{
    if constexpr (sizeof(size_t) == 8) {
        const std::uint64_t value = GetU64(data.data() + pos);
        pos += 8;
        return static_cast<size_t>(value);
    } else {
        const std::uint32_t value = GetU32(data.data() + pos);
        pos += 4;
        return value;
    }
}

std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(count, 0)), '\0');
    if (count > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), count, nullptr, nullptr);
    return out;
}

void AppendWideField(Bytes& out, const std::wstring& text)
{
    AppendU32(out, static_cast<std::uint32_t>(text.size()));
    for (const wchar_t ch : text)
        AppendU16(out, static_cast<std::uint16_t>(ch));
    AppendU16(out, 0);
}

void AppendWideZ(Bytes& out, const std::wstring& text)
{
    for (const wchar_t ch : text)
        AppendU16(out, static_cast<std::uint16_t>(ch));
    AppendU16(out, 0);
}

void AppendPString(Bytes& out, const std::string& text)
{
    AppendVlq(out, text.size());
    out.insert(out.end(), text.begin(), text.end());
}

Bytes MakeList2FullPath(const std::vector<std::wstring>& paths, std::uint32_t itemFlags = 0, std::uint64_t size = 4096,
                        std::uint64_t modified = 0x0102030405060708ull, std::uint32_t attributes = FILE_ATTRIBUTE_NORMAL)
{
    const size_t count = paths.size();
    Bytes out;
    AppendU32(out, static_cast<std::uint32_t>(count)); // totitems
    AppendU32(out, static_cast<std::uint32_t>(count)); // numitems
    AppendU32(out, 0);                                 // offset
    AppendU32(out, sdk2::kRequestFullPathAndName | sdk2::kRequestSize | sdk2::kRequestDateModified | sdk2::kRequestAttributes);
    AppendU32(out, sdk2::kSortNameAscending);
    const size_t itemsStart = out.size();
    out.resize(out.size() + count * 8, 0);
    for (size_t i = 0; i < count; ++i) {
        const size_t dataOffset = out.size();
        WriteU32(out, itemsStart + i * 8, itemFlags);
        WriteU32(out, itemsStart + i * 8 + 4, static_cast<std::uint32_t>(dataOffset));
        AppendWideField(out, paths[i]);
        AppendU64(out, size);
        AppendU64(out, modified);
        AppendU32(out, attributes);
    }
    return out;
}

Bytes MakeList2NamePath(const std::vector<std::pair<std::wstring, std::wstring>>& items)
{
    const size_t count = items.size();
    Bytes out;
    AppendU32(out, static_cast<std::uint32_t>(count));
    AppendU32(out, static_cast<std::uint32_t>(count));
    AppendU32(out, 0);
    AppendU32(out, 0x00000001u | 0x00000002u); // FILE_NAME | PATH
    AppendU32(out, sdk2::kSortNameAscending);
    const size_t itemsStart = out.size();
    out.resize(out.size() + count * 8, 0);
    for (size_t i = 0; i < count; ++i) {
        const size_t dataOffset = out.size();
        WriteU32(out, itemsStart + i * 8, 0);
        WriteU32(out, itemsStart + i * 8 + 4, static_cast<std::uint32_t>(dataOffset));
        AppendWideField(out, items[i].first);  // name first
        AppendWideField(out, items[i].second); // then path
    }
    return out;
}

Bytes MakeList2NoPathFlag()
{
    Bytes out;
    AppendU32(out, 1);
    AppendU32(out, 1);
    AppendU32(out, 0);
    AppendU32(out, 0);
    AppendU32(out, sdk2::kSortNameAscending);
    AppendU32(out, 0);
    AppendU32(out, 0);
    return out;
}

Bytes MakeLegacyList(const std::vector<std::pair<std::wstring, std::wstring>>& items, std::uint32_t itemFlags = 0)
{
    // Each item is {path, name}.
    const size_t count = items.size();
    Bytes out;
    AppendU32(out, static_cast<std::uint32_t>(count)); // totfolders
    AppendU32(out, static_cast<std::uint32_t>(count)); // totfiles
    AppendU32(out, static_cast<std::uint32_t>(count)); // totitems
    AppendU32(out, static_cast<std::uint32_t>(count)); // numfolders
    AppendU32(out, 0);                                 // numfiles
    AppendU32(out, static_cast<std::uint32_t>(count)); // numitems
    AppendU32(out, 0);                                 // offset
    const size_t itemsStart = out.size();
    out.resize(out.size() + count * 12, 0);
    for (size_t i = 0; i < count; ++i) {
        const size_t filenameOffset = out.size();
        AppendWideZ(out, items[i].second);
        const size_t pathOffset = out.size();
        AppendWideZ(out, items[i].first);
        WriteU32(out, itemsStart + i * 12, itemFlags);
        WriteU32(out, itemsStart + i * 12 + 4, static_cast<std::uint32_t>(filenameOffset));
        WriteU32(out, itemsStart + i * 12 + 8, static_cast<std::uint32_t>(pathOffset));
    }
    return out;
}

Bytes MakeSdk3SearchResponse(const std::vector<std::wstring>& paths, size_t totalFolders = 0, size_t totalFiles = std::numeric_limits<size_t>::max())
{
    if (totalFiles == std::numeric_limits<size_t>::max())
        totalFiles = paths.size();
    Bytes out;
    const DWORD flags = sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0;
    AppendU32(out, flags);
    AppendSizeT(out, totalFolders);             // folder count
    AppendSizeT(out, totalFiles);               // file count
    AppendSizeT(out, 0);                       // viewport offset
    AppendSizeT(out, paths.size());            // viewport count
    AppendVlq(out, 0);                         // sort count
    AppendVlq(out, 1);                         // property request count
    AppendU32(out, sdk3::kPropertyIdFullPath);
    AppendU32(out, 0);
    AppendU8(out, 15); // PSTRING_FILE_OR_FOLDER_REFERENCE
    for (const std::wstring& path : paths) {
        AppendU8(out, 0); // item flags
        AppendPString(out, Utf8(path));
    }
    return out;
}

Bytes MakeSdk3NamePathResponse(const std::vector<std::pair<std::wstring, std::wstring>>& items)
{
    // Each item is {name, path}.
    Bytes out;
    const DWORD flags = sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0;
    AppendU32(out, flags);
    AppendSizeT(out, 0);
    AppendSizeT(out, items.size());
    AppendSizeT(out, 0);
    AppendSizeT(out, items.size());
    AppendVlq(out, 0);
    AppendVlq(out, 3);
    AppendU32(out, sdk3::kPropertyIdName);
    AppendU32(out, 0);
    AppendU8(out, 10); // PSTRING_STRING_REFERENCE
    AppendU32(out, sdk3::kPropertyIdPath);
    AppendU32(out, 0);
    AppendU8(out, 14); // PSTRING_FOLDER_REFERENCE
    AppendU32(out, 998); // an unrelated numeric property that must be skipped
    AppendU32(out, 0);
    AppendU8(out, 3); // DWORD
    for (const auto& item : items) {
        AppendU8(out, 0);
        AppendPString(out, Utf8(item.first));
        AppendPString(out, Utf8(item.second));
        AppendU32(out, 42);
    }
    return out;
}

Bytes MakeSdk3MetadataResponse(const std::wstring& path, std::uint64_t size, FILETIME modified, std::uint32_t attributes, std::uint8_t itemFlags = 0)
{
    Bytes out;
    const DWORD flags = sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0;
    AppendU32(out, flags);
    AppendSizeT(out, 0);
    AppendSizeT(out, 1);
    AppendSizeT(out, 0);
    AppendSizeT(out, 1);
    AppendVlq(out, 0); // sort count
    AppendVlq(out, 4); // property count
    AppendU32(out, 240u); // EVERYTHING3_PROPERTY_ID_FULL_PATH
    AppendU32(out, 0);
    AppendU8(out, 15); // PSTRING_FILE_OR_FOLDER_REFERENCE
    AppendU32(out, 2u); // EVERYTHING3_PROPERTY_ID_SIZE
    AppendU32(out, 0);
    AppendU8(out, 5); // UINT64
    AppendU32(out, 5u); // EVERYTHING3_PROPERTY_ID_DATE_MODIFIED
    AppendU32(out, 0);
    AppendU8(out, 5); // UINT64
    AppendU32(out, 8u); // EVERYTHING3_PROPERTY_ID_ATTRIBUTES
    AppendU32(out, 0);
    AppendU8(out, 3); // DWORD
    AppendU8(out, itemFlags);
    AppendPString(out, Utf8(path));
    AppendU64(out, size);
    AppendU64(out, (static_cast<std::uint64_t>(modified.dwHighDateTime) << 32) | modified.dwLowDateTime);
    AppendU32(out, attributes);
    return out;
}

TEST(EverythingIpcSdk2Test, BuildsQuery2WAndLegacyQueryW)
{
    const std::wstring text = L"notepad \u9884\u7b97";
    const Bytes query2 = sdk2::BuildQuery2W(text, 25, 0x1234, 0x77);
    ASSERT_EQ(query2.size(), 28 + (text.size() + 1) * sizeof(wchar_t));
    EXPECT_EQ(GetU32(query2, 0), 0x1234u);
    EXPECT_EQ(GetU32(query2, 4), 0x77u);
    EXPECT_EQ(GetU32(query2, 8), 0u);
    EXPECT_EQ(GetU32(query2, 12), 0u);
    EXPECT_EQ(GetU32(query2, 16), 25u);
    EXPECT_EQ(GetU32(query2, 20), 0x154u); // FULL_PATH_AND_NAME | SIZE | DATE_MODIFIED | ATTRIBUTES
    EXPECT_EQ(GetU32(query2, 24), sdk2::kSortNameAscending);
    for (size_t i = 0; i < text.size(); ++i)
        EXPECT_EQ(GetU16(query2.data() + 28 + i * 2), static_cast<std::uint16_t>(text[i]));
    EXPECT_EQ(GetU16(query2.data() + 28 + text.size() * 2), 0u);

    const Bytes legacy = sdk2::BuildLegacyQueryW(text, 7, 0x2222, 0x33);
    ASSERT_EQ(legacy.size(), 20 + (text.size() + 1) * sizeof(wchar_t));
    EXPECT_EQ(GetU32(legacy, 0), 0x2222u);
    EXPECT_EQ(GetU32(legacy, 4), 0x33u);
    EXPECT_EQ(GetU32(legacy, 8), 0u);
    EXPECT_EQ(GetU32(legacy, 12), 0u);
    EXPECT_EQ(GetU32(legacy, 16), 7u);
    EXPECT_EQ(GetU16(legacy.data() + 20), static_cast<std::uint16_t>(text[0]));
}

TEST(EverythingIpcSdk2Test, ParsesQuery2FullPathsNamePathAndTruncation)
{
    const std::wstring first = L"C:\\Users\\\u7528\u6237\\\u9884\u7b97.xlsx";
    const std::wstring second = L"D:\\docs";
    const Bytes full = MakeList2FullPath({first, second});
    std::vector<atrium::everything::ipc::Item> items;
    std::uint64_t total = 0;
    ASSERT_TRUE(sdk2::ParseList2W(full.data(), full.size(), 10, items, &total));
    EXPECT_EQ(total, 2u);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].path, first);
    EXPECT_EQ(items[1].path, second);
    EXPECT_FALSE(items[0].folder);
    EXPECT_EQ(items[0].size, 4096u);
    EXPECT_EQ(items[0].modified.dwLowDateTime, 0x05060708u);
    EXPECT_EQ(items[0].modified.dwHighDateTime, 0x01020304u);

    ASSERT_TRUE(sdk2::ParseList2W(full.data(), full.size(), 1, items, &total));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].path, first);
    EXPECT_EQ(total, 2u); // the page is smaller, the total still counts every match

    EXPECT_FALSE(sdk2::ParseList2W(full.data(), full.size() - 2, 10, items));
    EXPECT_TRUE(items.empty());

    const Bytes namePath = MakeList2NamePath({{L"report.txt", L"C:\\Work"}});
    ASSERT_TRUE(sdk2::ParseList2W(namePath.data(), namePath.size(), 10, items));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].path, L"C:\\Work\\report.txt");

    const Bytes folder = MakeList2FullPath({L"D:\\docs"}, 1);
    ASSERT_TRUE(sdk2::ParseList2W(folder.data(), folder.size(), 10, items));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_TRUE(items[0].folder);
    const Bytes folderByAttributes = MakeList2FullPath({L"E:\\attr-dir"}, 0, 0, 0, FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE);
    ASSERT_TRUE(sdk2::ParseList2W(folderByAttributes.data(), folderByAttributes.size(), 10, items));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_TRUE(items[0].folder) << "Query2 attributes must identify a directory even when the item header flags do not";

    const Bytes noPath = MakeList2NoPathFlag();
    EXPECT_FALSE(sdk2::ParseList2W(noPath.data(), noPath.size(), 10, items));

    Bytes shortHeader(10, 0);
    EXPECT_FALSE(sdk2::ParseList2W(shortHeader.data(), shortHeader.size(), 10, items));
}

TEST(EverythingIpcSdk2Test, ParsesLegacyListWithPathAndName)
{
    const Bytes data = MakeLegacyList({{L"C:\\Users", L"docs"}, {L"ftp://host", L"file.txt"}});
    std::vector<atrium::everything::ipc::Item> items;
    std::uint64_t total = 0;
    ASSERT_TRUE(sdk2::ParseLegacyListW(data.data(), data.size(), 10, items, &total));
    EXPECT_EQ(total, 2u);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].path, L"C:\\Users\\docs");
    EXPECT_EQ(items[1].path, L"ftp://host/file.txt");
    EXPECT_FALSE(items[0].folder);

    ASSERT_TRUE(sdk2::ParseLegacyListW(data.data(), data.size(), 1, items, &total));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].path, L"C:\\Users\\docs");
    EXPECT_EQ(total, 2u);
    const Bytes folder = MakeLegacyList({{L"C:\\Users", L"docs"}}, 1);
    ASSERT_TRUE(sdk2::ParseLegacyListW(folder.data(), folder.size(), 10, items, &total));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_TRUE(items[0].folder);
    EXPECT_FALSE(sdk2::ParseLegacyListW(data.data(), data.size() - 1, 10, items, &total));
    EXPECT_EQ(total, 0u);
}

TEST(EverythingIpcSdk3Test, BuildsSearchRequestPayload)
{
    const std::wstring text = L"notepad \u9884\u7b97";
    const Bytes payload = sdk3::BuildSearchRequest(text, 7);
    ASSERT_FALSE(payload.empty());
    size_t pos = 0;
    const DWORD expectedFlags = sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0;
    ASSERT_GE(payload.size(), 4u + 1u + 6u);
    EXPECT_EQ(GetU32(payload, 0), expectedFlags);
    pos = 4;
    size_t textLength = 0;
    ASSERT_TRUE(ReadVlq(payload, pos, textLength));
    const std::string expectedText = Utf8(text);
    ASSERT_EQ(textLength, expectedText.size());
    ASSERT_LE(pos + textLength, payload.size());
    EXPECT_EQ(std::string(payload.begin() + static_cast<std::ptrdiff_t>(pos), payload.begin() + static_cast<std::ptrdiff_t>(pos + textLength)), expectedText);
    pos += textLength;
    EXPECT_EQ(ReadSizeT(payload, pos), 0u); // viewport offset
    EXPECT_EQ(ReadSizeT(payload, pos), 7u); // viewport count
    size_t sortCount = 0;
    ASSERT_TRUE(ReadVlq(payload, pos, sortCount));
    EXPECT_EQ(sortCount, 1u);
    EXPECT_EQ(GetU32(payload, pos), sdk3::kPropertyIdName);
    EXPECT_EQ(GetU32(payload, pos + 4), 0u);
    pos += 8;
    size_t propertyCount = 0;
    ASSERT_TRUE(ReadVlq(payload, pos, propertyCount));
    ASSERT_EQ(propertyCount, 4u);
    EXPECT_EQ(GetU32(payload, pos), 240u); // EVERYTHING3_PROPERTY_ID_FULL_PATH
    EXPECT_EQ(GetU32(payload, pos + 4), 0u);
    pos += 8;
    EXPECT_EQ(GetU32(payload, pos), 2u); // EVERYTHING3_PROPERTY_ID_SIZE
    EXPECT_EQ(GetU32(payload, pos + 4), 0u);
    pos += 8;
    EXPECT_EQ(GetU32(payload, pos), 5u); // EVERYTHING3_PROPERTY_ID_DATE_MODIFIED
    EXPECT_EQ(GetU32(payload, pos + 4), 0u);
    pos += 8;
    EXPECT_EQ(GetU32(payload, pos), 8u); // EVERYTHING3_PROPERTY_ID_ATTRIBUTES
    EXPECT_EQ(GetU32(payload, pos + 4), 0u);
    pos += 8;
    EXPECT_EQ(pos, payload.size());
}

TEST(EverythingIpcSdk3Test, BuildSearchRequestEncodesLongVlqAndEmptyText)
{
    const std::wstring longText(300, L'a');
    const Bytes payload = sdk3::BuildSearchRequest(longText, 3);
    ASSERT_GT(payload.size(), 4u);
    // 300 = 255 + 45: 0xFF then a little-endian WORD (45).
    EXPECT_EQ(payload[4], 0xffu);
    EXPECT_EQ(GetU16(payload.data() + 5), 45u);
    size_t pos = 4;
    size_t textLength = 0;
    ASSERT_TRUE(ReadVlq(payload, pos, textLength));
    EXPECT_EQ(textLength, 300u);

    const Bytes empty = sdk3::BuildSearchRequest(L"", 1);
    ASSERT_GT(empty.size(), 5u);
    EXPECT_EQ(empty[4], 0u); // zero-length text is a single 0 byte
    size_t emptyPos = 4;
    size_t emptyLength = 99;
    ASSERT_TRUE(ReadVlq(empty, emptyPos, emptyLength));
    EXPECT_EQ(emptyLength, 0u);
}

TEST(EverythingIpcSdk3Test, DecodesVlqLengthBoundaries)
{
    for (const size_t length : {size_t{254}, size_t{255}, size_t{65534}, size_t{65535}, size_t{65789}, size_t{65790}, size_t{65791}, size_t{131325}}) {
        const std::wstring path(length, L'a');
        const Bytes payload = MakeSdk3SearchResponse({path});
        std::vector<atrium::everything::ipc::Item> items;
        ASSERT_TRUE(sdk3::ParseSearchResponse(payload.data(), payload.size(), items)) << "length=" << length;
        ASSERT_EQ(items.size(), 1u) << "length=" << length;
        EXPECT_EQ(items[0].path.size(), length);
    }
}

TEST(EverythingIpcSdk3Test, ParsesSearchResponseFullPathNamePathAndErrors)
{
    const std::wstring longPath = L"C:\\" + std::wstring(280, L'x') + L".txt";
    const std::wstring unicodePath = L"D:\\\u7528\u6237\\\u9884\u7b97.xlsx";
    const Bytes payload = MakeSdk3SearchResponse({longPath, unicodePath});
    std::vector<atrium::everything::ipc::Item> items;
    std::uint64_t total = 0;
    ASSERT_TRUE(sdk3::ParseSearchResponse(payload.data(), payload.size(), items, &total));
    EXPECT_EQ(total, 2u);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].path, longPath);
    EXPECT_EQ(items[1].path, unicodePath);
    EXPECT_FALSE(items[0].folder);

    const Bytes paged = MakeSdk3SearchResponse({longPath}, 3, 297);
    ASSERT_TRUE(sdk3::ParseSearchResponse(paged.data(), paged.size(), items, &total));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(total, 300u);

    const Bytes named = MakeSdk3NamePathResponse({{L"report.txt", L"C:\\Work"}, {L"dir", L"D:\\Data"}});
    ASSERT_TRUE(sdk3::ParseSearchResponse(named.data(), named.size(), items));
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].path, L"C:\\Work\\report.txt");
    EXPECT_EQ(items[1].path, L"D:\\Data\\dir");

    const Bytes truncated(payload.begin(), payload.end() - 2);
    EXPECT_FALSE(sdk3::ParseSearchResponse(truncated.data(), truncated.size(), items));
    EXPECT_TRUE(items.empty());

    Bytes unsupported;
    AppendU32(unsupported, sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0);
    AppendSizeT(unsupported, 0);
    AppendSizeT(unsupported, 0);
    AppendSizeT(unsupported, 0);
    AppendSizeT(unsupported, 1);
    AppendVlq(unsupported, 0);
    AppendVlq(unsupported, 1);
    AppendU32(unsupported, 99);
    AppendU32(unsupported, 0);
    AppendU8(unsupported, 21); // PROPVARIANT: not requested and not decoded here
    AppendU8(unsupported, 0);
    EXPECT_FALSE(sdk3::ParseSearchResponse(unsupported.data(), unsupported.size(), items));

    Bytes empty;
    AppendU32(empty, sizeof(size_t) == 8 ? sdk3::kSearchFlag64Bit : 0);
    AppendSizeT(empty, 0);
    AppendSizeT(empty, 0);
    AppendSizeT(empty, 0);
    AppendSizeT(empty, 0);
    AppendVlq(empty, 0);
    AppendVlq(empty, 0);
    ASSERT_TRUE(sdk3::ParseSearchResponse(empty.data(), empty.size(), items));
    EXPECT_TRUE(items.empty());
}

TEST(EverythingIpcSdk3Test, ParsesProtocolMetadataForOfflinePaths)
{
    FILETIME modified{0x11223344u, 0x55667788u};
    const Bytes payload = MakeSdk3MetadataResponse(L"Z:\\Offline\\Folder", 1234567890123ull, modified, FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE);
    std::vector<atrium::everything::ipc::Item> items;
    ASSERT_TRUE(sdk3::ParseSearchResponse(payload.data(), payload.size(), items));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].path, L"Z:\\Offline\\Folder");
    EXPECT_TRUE(items[0].folder);
    EXPECT_EQ(items[0].size, 1234567890123ull);
    EXPECT_EQ(items[0].modified.dwLowDateTime, modified.dwLowDateTime);
    EXPECT_EQ(items[0].modified.dwHighDateTime, modified.dwHighDateTime);

    // The item-flags byte is the SDK's authoritative folder indicator (Everything3_IsFolderResult);
    // decoding must still work when ATTRIBUTES is absent or reports no directory bit.
    const Bytes flagged = MakeSdk3MetadataResponse(L"Z:\\Offline\\FlaggedFolder", 42u, modified, FILE_ATTRIBUTE_NORMAL, 0x01u);
    ASSERT_TRUE(sdk3::ParseSearchResponse(flagged.data(), flagged.size(), items));
    ASSERT_EQ(items.size(), 1u);
    EXPECT_TRUE(items[0].folder);
    EXPECT_EQ(items[0].size, 42u);
}

// ---- Fake SDK 3 named-pipe server ----

bool TestWaitIo(HANDLE pipe, HANDLE event, OVERLAPPED& overlapped, DWORD timeoutMs, DWORD& transferred)
{
    if (WaitForSingleObject(event, timeoutMs) != WAIT_OBJECT_0) {
        CancelIoEx(pipe, &overlapped);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, &overlapped, &ignored, TRUE);
        return false;
    }
    return GetOverlappedResult(pipe, &overlapped, &transferred, FALSE) != FALSE;
}

bool TestWriteAll(HANDLE pipe, HANDLE event, const std::uint8_t* data, size_t size)
{
    size_t offset = 0;
    while (offset < size) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(size - offset, 65536));
        OVERLAPPED overlapped{};
        overlapped.hEvent = event;
        ResetEvent(event);
        DWORD written = 0;
        if (WriteFile(pipe, data + offset, chunk, &written, &overlapped)) {
            if (written == 0)
                return false;
        } else {
            if (GetLastError() != ERROR_IO_PENDING || !TestWaitIo(pipe, event, overlapped, 3000, written) || written == 0)
                return false;
        }
        offset += written;
    }
    return true;
}

bool TestReadExact(HANDLE pipe, HANDLE event, std::uint8_t* data, size_t size)
{
    size_t offset = 0;
    while (offset < size) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(size - offset, 65536));
        OVERLAPPED overlapped{};
        overlapped.hEvent = event;
        ResetEvent(event);
        DWORD read = 0;
        if (ReadFile(pipe, data + offset, chunk, &read, &overlapped)) {
            if (read == 0)
                return false;
        } else {
            if (GetLastError() != ERROR_IO_PENDING || !TestWaitIo(pipe, event, overlapped, 3000, read) || read == 0)
                return false;
        }
        offset += read;
    }
    return true;
}

bool TestConnectNamedPipe(HANDLE pipe, HANDLE event)
{
    OVERLAPPED overlapped{};
    overlapped.hEvent = event;
    ResetEvent(event);
    if (ConnectNamedPipe(pipe, &overlapped))
        return true;
    const DWORD error = GetLastError();
    if (error == ERROR_PIPE_CONNECTED)
        return true;
    if (error != ERROR_IO_PENDING)
        return false;
    if (WaitForSingleObject(event, 3000) != WAIT_OBJECT_0) {
        CancelIoEx(pipe, &overlapped);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, &overlapped, &ignored, TRUE);
        return false;
    }
    DWORD transferred = 0;
    return GetOverlappedResult(pipe, &overlapped, &transferred, FALSE) != FALSE;
}

bool TestWriteFrame(HANDLE pipe, HANDLE event, DWORD code, const std::uint8_t* data, size_t size)
{
    Bytes frame;
    AppendU32(frame, code);
    AppendU32(frame, static_cast<std::uint32_t>(size));
    frame.insert(frame.end(), data, data + size);
    return TestWriteAll(pipe, event, frame.data(), frame.size());
}

struct FloodOutcome {
    bool finished = false;
    ULONGLONG elapsedMs = 0;
    Exchange exchange;
};

// Serves one SDK 3 request and then keeps sending `frame` until the client leaves or the test stops it.
FloodOutcome QueryAgainstFloodingPipe(const Bytes& frame, DWORD timeoutMs)
{
    const std::wstring pipeName = L"\\\\.\\pipe\\AtriumEverythingFlood-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    HANDLE serverPipe = CreateNamedPipeW(pipeName.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536,
                                         65536, 0, nullptr);
    if (serverPipe == INVALID_HANDLE_VALUE)
        return {};
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop) {
        CloseHandle(serverPipe);
        return {};
    }
    HANDLE finishedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!finishedEvent) {
        CloseHandle(stop);
        CloseHandle(serverPipe);
        return {};
    }
    std::thread server([&] {
        HANDLE io = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (io && TestConnectNamedPipe(serverPipe, io)) {
            std::uint8_t header[8]{};
            if (TestReadExact(serverPipe, io, header, sizeof(header))) {
                const DWORD size = GetU32(header + 4);
                Bytes request(size);
                if (size <= (1u << 20) && TestReadExact(serverPipe, io, request.data(), request.size())) {
                    while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
                        if (!TestWriteAll(serverPipe, io, frame.data(), frame.size()))
                            break;
                    }
                }
            }
        }
        if (io)
            CloseHandle(io);
        CloseHandle(serverPipe);
    });
    Target target;
    target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
    target.sdk3Pipes = {pipeName};
    Exchange exchange;
    const ULONGLONG started = GetTickCount64();
    std::thread client([&] {
        exchange = Query(L"flood", 2, timeoutMs, target);
        SetEvent(finishedEvent);
    });
    const bool finished = WaitForSingleObject(finishedEvent, 3000) == WAIT_OBJECT_0;
    const ULONGLONG elapsed = finished ? GetTickCount64() - started : 0;
    SetEvent(stop);
    client.join();
    server.join();
    CloseHandle(finishedEvent);
    CloseHandle(stop);
    return {finished, elapsed, exchange};
}

bool WaitForSearchMessage(UINT message, uint32_t expectedId, std::vector<uint32_t>* seen = nullptr, DWORD timeoutMs = 3000)
{
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        bool got = false;
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == message) {
                const auto id = static_cast<uint32_t>(msg.wParam);
                if (seen)
                    seen->push_back(id);
                if (id == expectedId)
                    got = true;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (got)
            return true;
        if (GetTickCount64() >= deadline)
            return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}

// One named-pipe server instance. A nonempty response answers the first SDK 3 request; an
// empty response holds the connection open without answering until the server is destroyed.
class OneShotPipeServer {
public:
    OneShotPipeServer(std::wstring name, Bytes response = {}) : name_(std::move(name)), response_(std::move(response))
    {
        seen_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        release_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        pipe_ = CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                 PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, nullptr);
        if (pipe_ != INVALID_HANDLE_VALUE && seen_ && release_)
            thread_ = std::thread([this] { Serve(); });
    }

    ~OneShotPipeServer()
    {
        if (release_)
            SetEvent(release_);
        if (thread_.joinable())
            thread_.join();
        if (pipe_ != INVALID_HANDLE_VALUE)
            CloseHandle(pipe_);
        if (seen_)
            CloseHandle(seen_);
        if (release_)
            CloseHandle(release_);
    }

    OneShotPipeServer(const OneShotPipeServer&) = delete;
    OneShotPipeServer& operator=(const OneShotPipeServer&) = delete;

    bool Ok() const { return thread_.joinable(); }
    bool WaitRequest(DWORD timeoutMs = 2000) const { return seen_ && WaitForSingleObject(seen_, timeoutMs) == WAIT_OBJECT_0; }
    const Bytes& Request() const { return request_; }

private:
    void Serve()
    {
        HANDLE io = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!io)
            return;
        if (TestConnectNamedPipe(pipe_, io)) {
            std::uint8_t header[8]{};
            if (TestReadExact(pipe_, io, header, sizeof(header))) {
                const DWORD command = GetU32(header);
                const DWORD size = GetU32(header + 4);
                if (size <= (1u << 20)) {
                    Bytes request(size);
                    if (TestReadExact(pipe_, io, request.data(), request.size())) {
                        request_ = std::move(request);
                        SetEvent(seen_);
                        if (response_.empty()) {
                            WaitForSingleObject(release_, 10000);
                        } else if (command == sdk3::kCommandSearch) {
                            TestWriteFrame(pipe_, io, sdk3::kResponseOk, response_.data(), response_.size());
                        }
                    }
                }
            }
        }
        CloseHandle(io);
    }

    std::wstring name_;
    Bytes response_;
    HANDLE seen_ = nullptr;
    HANDLE release_ = nullptr;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::thread thread_;
    Bytes request_;
};

std::wstring UniquePipeName(const wchar_t* tag)
{
    static std::atomic<unsigned> nextId{0};
    return std::wstring(L"\\\\.\\pipe\\") + tag + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" +
           std::to_wstring(nextId.fetch_add(1));
}

// A sequence of SDK 3 pipe instances that holds each response until the test releases it.
class FakePipeSequence {
public:
    explicit FakePipeSequence(size_t requests, size_t totalMatches = 0)
        : name_(UniqueName()),
          totalMatches_(totalMatches),
          release_(requests, nullptr),
          received_(requests, nullptr),
          requests_(requests)
    {
        if (requests == 0)
            return;
        for (size_t i = 0; i < requests; ++i) {
            release_[i] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            received_[i] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!release_[i] || !received_[i])
                return;
        }
        HANDLE first = OpenInstance();
        if (first == INVALID_HANDLE_VALUE)
            return;
        ok_ = true;
        thread_ = std::thread([this, first] { Serve(first); });
    }

    ~FakePipeSequence()
    {
        for (HANDLE event : release_) {
            if (event)
                SetEvent(event);
        }
        if (thread_.joinable())
            thread_.join();
        for (HANDLE event : release_) {
            if (event)
                CloseHandle(event);
        }
        for (HANDLE event : received_) {
            if (event)
                CloseHandle(event);
        }
    }

    FakePipeSequence(const FakePipeSequence&) = delete;
    FakePipeSequence& operator=(const FakePipeSequence&) = delete;

    bool Ok() const { return ok_; }
    const std::wstring& Name() const { return name_; }
    bool WaitForRequest(size_t index, DWORD timeoutMs = 3000) const
    {
        return index < received_.size() && WaitForSingleObject(received_[index], timeoutMs) == WAIT_OBJECT_0;
    }
    void Release(size_t index) { SetEvent(release_[index]); }
    const Bytes& Request(size_t index) const { return requests_[index]; }

private:
    static std::wstring UniqueName()
    {
        static std::atomic<unsigned> nextId{0};
        return L"\\\\.\\pipe\\AtriumEverythingTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" +
               std::to_wstring(nextId.fetch_add(1));
    }

    HANDLE OpenInstance() const
    {
        return CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, nullptr);
    }

    void Serve(HANDLE pipe)
    {
        HANDLE io = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!io)
            return;
        const Bytes response = MakeSdk3SearchResponse({}, 0, totalMatches_);
        for (size_t i = 0; i < requests_.size(); ++i) {
            if (!TestConnectNamedPipe(pipe, io))
                break;
            std::uint8_t header[8]{};
            if (!TestReadExact(pipe, io, header, sizeof(header)) || GetU32(header) != sdk3::kCommandSearch)
                break;
            const DWORD size = GetU32(header + 4);
            if (size > (1u << 20))
                break;
            requests_[i].resize(size);
            if (!TestReadExact(pipe, io, requests_[i].data(), requests_[i].size()))
                break;
            // The next instance is already listening before the caller can submit its next query.
            HANDLE next = i + 1 < requests_.size() ? OpenInstance() : INVALID_HANDLE_VALUE;
            SetEvent(received_[i]);
            if (WaitForSingleObject(release_[i], 5000) != WAIT_OBJECT_0) {
                if (next != INVALID_HANDLE_VALUE)
                    CloseHandle(next);
                break;
            }
            // A superseded query closes its pipe; keep the next instance available for the latest query.
            const bool wrote = TestWriteFrame(pipe, io, sdk3::kResponseOk, response.data(), response.size());
            CloseHandle(pipe);
            pipe = next;
            if (pipe == INVALID_HANDLE_VALUE)
                break;
            if (!wrote)
                continue;
        }
        if (pipe != INVALID_HANDLE_VALUE)
            CloseHandle(pipe);
        CloseHandle(io);
    }

    std::wstring name_;
    size_t totalMatches_ = 0;
    std::vector<HANDLE> release_;
    std::vector<HANDLE> received_;
    std::vector<Bytes> requests_;
    std::thread thread_;
    bool ok_ = false;
};

TEST(EverythingIpcTransportTest, UsesSdk3NamedPipeAndAssemblesFrames)
{
    const std::wstring pipeName = L"\\\\.\\pipe\\AtriumEverythingTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    HANDLE serverPipe = CreateNamedPipeW(pipeName.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536,
                                         65536, 0, nullptr);
    ASSERT_NE(serverPipe, INVALID_HANDLE_VALUE);

    const std::vector<std::wstring> expectedPaths = {L"C:\\fake\\one.txt", L"D:\\fake\\two"};
    const Bytes responsePayload = MakeSdk3SearchResponse(expectedPaths);
    DWORD requestCommand = 0;
    Bytes requestPayload;
    bool served = false;
    std::thread server([&] {
        HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (event && TestConnectNamedPipe(serverPipe, event)) {
            std::uint8_t header[8]{};
            if (TestReadExact(serverPipe, event, header, sizeof(header))) {
                requestCommand = GetU32(header);
                const DWORD payloadSize = GetU32(header + 4);
                if (payloadSize <= (1u << 20)) {
                    requestPayload.resize(payloadSize);
                    if (TestReadExact(serverPipe, event, requestPayload.data(), requestPayload.size())) {
                        const size_t split = responsePayload.size() / 2;
                        served = TestWriteFrame(serverPipe, event, sdk3::kResponseOkMoreData, responsePayload.data(), split) &&
                                 TestWriteFrame(serverPipe, event, sdk3::kResponseOk, responsePayload.data() + split, responsePayload.size() - split);
                    }
                }
            }
        }
        if (event)
            CloseHandle(event);
        CloseHandle(serverPipe);
    });

    Target target;
    target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
    target.sdk3Pipes = {pipeName};
    const Exchange exchange = Query(L"notepad", expectedPaths.size(), 3000, target);
    server.join();

    EXPECT_TRUE(exchange.ok);
    EXPECT_TRUE(exchange.namedPipe);
    ASSERT_EQ(exchange.items.size(), expectedPaths.size());
    for (size_t i = 0; i < expectedPaths.size(); ++i)
        EXPECT_EQ(exchange.items[i].path, expectedPaths[i]);
    EXPECT_TRUE(served);
    EXPECT_EQ(requestCommand, sdk3::kCommandSearch);
    EXPECT_EQ(requestPayload, sdk3::BuildSearchRequest(L"notepad", expectedPaths.size()));
}

// ---- Fake SDK 2 window-message server ----

struct FakeWindowState {
    HWND hwnd = nullptr;
    DWORD threadId = 0;
    bool legacyOnly = false;
    DWORD requestData = 0;
    Bytes request;
    Bytes reply;
    HWND replyWindow = nullptr;
    DWORD replyId = 0;
};

LRESULT CALLBACK FakeEverythingWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    (void)wParam;
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        auto* state = static_cast<FakeWindowState*>(create->lpCreateParams);
        state->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    auto* state = reinterpret_cast<FakeWindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!state)
        return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == WM_COPYDATA) {
        const auto* copy = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (!copy || !copy->lpData || copy->cbData < 8)
            return FALSE;
        if (copy->dwData == sdk2::kCopyDataQuery2W && state->legacyOnly)
            return FALSE; // simulate Everything 1.4.0, which only understands the legacy query
        const auto* data = static_cast<const std::uint8_t*>(copy->lpData);
        state->requestData = static_cast<DWORD>(copy->dwData);
        state->request.assign(data, data + copy->cbData);
        state->replyWindow = reinterpret_cast<HWND>(static_cast<DWORD_PTR>(GetU32(data)));
        state->replyId = GetU32(data + 4);
        state->reply =
            copy->dwData == sdk2::kCopyDataQuery2W ? MakeList2FullPath({L"C:\\fake\\one.txt", L"D:\\fake\\two"}) : MakeLegacyList({{L"C:\\Users", L"docs"}});
        PostMessageW(hwnd, kFakeSendReplyMessage, 0, 0);
        return TRUE;
    }
    if (message == kFakeSendReplyMessage) {
        COPYDATASTRUCT copy{};
        copy.dwData = state->replyId;
        copy.cbData = static_cast<DWORD>(state->reply.size());
        copy.lpData = state->reply.data();
        if (state->replyWindow)
            SendMessageW(state->replyWindow, WM_COPYDATA, reinterpret_cast<WPARAM>(hwnd), reinterpret_cast<LPARAM>(&copy));
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

struct FakeWindowServer {
    std::wstring className;
    FakeWindowState state;
    HANDLE ready = nullptr;
    std::thread thread;

    explicit FakeWindowServer(bool legacyOnly) : ready(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        className = L"AtriumEverythingTestServer" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
        state.legacyOnly = legacyOnly;
        thread = std::thread([this] {
            state.threadId = GetCurrentThreadId();
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.lpfnWndProc = FakeEverythingWindowProc;
            windowClass.hInstance = GetModuleHandleW(nullptr);
            windowClass.lpszClassName = className.c_str();
            RegisterClassExW(&windowClass);
            HWND hwnd = CreateWindowExW(0, className.c_str(), L"", 0, 0, 0, 0, 0, nullptr, nullptr, windowClass.hInstance, &state);
            state.hwnd = hwnd;
            if (ready)
                SetEvent(ready);
            if (hwnd) {
                MSG msg{};
                while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            if (hwnd)
                DestroyWindow(hwnd);
            UnregisterClassW(className.c_str(), windowClass.hInstance);
        });
        if (ready)
            WaitForSingleObject(ready, 3000);
    }

    ~FakeWindowServer()
    {
        if (state.threadId)
            PostThreadMessageW(state.threadId, WM_QUIT, 0, 0);
        if (thread.joinable())
            thread.join();
        if (ready)
            CloseHandle(ready);
    }

    FakeWindowServer(const FakeWindowServer&) = delete;
    FakeWindowServer& operator=(const FakeWindowServer&) = delete;
};

Target FakeSdk2Target(const std::wstring& className)
{
    Target target;
    target.sdk2WindowClass = className;
    target.sdk3Pipes = {L"\\\\.\\pipe\\AtriumEverythingTest-Missing-" + std::to_wstring(GetCurrentProcessId())};
    return target;
}

TEST(EverythingIpcTransportTest, StalledSdk3LeavesBudgetForSdk2)
{
    const std::wstring pipeName = L"\\\\.\\pipe\\AtriumEverythingStalled-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    HANDLE stalled = CreateNamedPipeW(pipeName.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536,
                                      65536, 0, nullptr);
    ASSERT_NE(stalled, INVALID_HANDLE_VALUE);
    HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(release, nullptr);
    std::atomic<bool> connected{false};
    std::thread stalledServer([&] {
        HANDLE io = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (io && TestConnectNamedPipe(stalled, io)) {
            connected.store(true);
            WaitForSingleObject(release, 5000);
        }
        if (io)
            CloseHandle(io);
        CloseHandle(stalled);
    });

    FakeWindowServer fallback(false);
    Target target;
    target.sdk2WindowClass = fallback.className;
    target.sdk3Pipes = {pipeName};
    const Exchange exchange = Query(L"fake", 2, 1500, target);
    SetEvent(release);
    stalledServer.join();
    CloseHandle(release);

    EXPECT_TRUE(connected.load());
    EXPECT_TRUE(exchange.ok);
    EXPECT_FALSE(exchange.namedPipe);
    ASSERT_EQ(exchange.items.size(), 2u);
    EXPECT_EQ(exchange.items[0].path, L"C:\\fake\\one.txt");
    EXPECT_EQ(exchange.items[1].path, L"D:\\fake\\two");
    EXPECT_FALSE(exchange.items[0].folder);
    EXPECT_EQ(exchange.items[0].size, 4096u);
    EXPECT_EQ(exchange.items[0].modified.dwLowDateTime, 0x05060708u);
    EXPECT_EQ(exchange.items[0].modified.dwHighDateTime, 0x01020304u);
    EXPECT_EQ(fallback.state.requestData, sdk2::kCopyDataQuery2W);
}

TEST(EverythingIpcTransportTest, RejectsEmptyContinuationFramesImmediately)
{
    Bytes emptyMore;
    AppendU32(emptyMore, sdk3::kResponseOkMoreData);
    AppendU32(emptyMore, 0);
    const FloodOutcome outcome = QueryAgainstFloodingPipe(emptyMore, 1000);
    EXPECT_TRUE(outcome.finished);
    EXPECT_LT(outcome.elapsedMs, 900u);
    EXPECT_FALSE(outcome.exchange.ok);
}

TEST(EverythingIpcTransportTest, StopsBufferedContinuationFloodAtSdk3Deadline)
{
    Bytes continuous;
    AppendU32(continuous, sdk3::kResponseOkMoreData);
    AppendU32(continuous, 1);
    AppendU8(continuous, 0);
    const FloodOutcome outcome = QueryAgainstFloodingPipe(continuous, 900);
    EXPECT_TRUE(outcome.finished);
    EXPECT_GE(outcome.elapsedMs, 500u);
    EXPECT_LT(outcome.elapsedMs, 1600u);
    EXPECT_FALSE(outcome.exchange.ok);
}

TEST(EverythingIpcTransportTest, FallsBackToSdk2WindowQuery2)
{
    FakeWindowServer server(false);
    const Exchange exchange = Query(L"fake", 2, 3000, FakeSdk2Target(server.className));

    EXPECT_TRUE(exchange.ok);
    EXPECT_FALSE(exchange.namedPipe);
    ASSERT_EQ(exchange.items.size(), 2u);
    EXPECT_EQ(exchange.items[0].path, L"C:\\fake\\one.txt");
    EXPECT_EQ(exchange.items[1].path, L"D:\\fake\\two");
    EXPECT_EQ(server.state.requestData, sdk2::kCopyDataQuery2W);
    ASSERT_GE(server.state.request.size(), 36u);
    EXPECT_NE(GetU32(server.state.request, 0), 0u); // reply window
    EXPECT_EQ(GetU32(server.state.request, 4), sdk2::kReplyMessage);
    EXPECT_EQ(GetU32(server.state.request, 8), 0u); // search flags
    EXPECT_EQ(GetU32(server.state.request, 16), 2u); // max results
    EXPECT_EQ(GetU32(server.state.request, 20), 0x154u); // FULL_PATH_AND_NAME | SIZE | DATE_MODIFIED | ATTRIBUTES
    EXPECT_EQ(GetU32(server.state.request, 24), sdk2::kSortNameAscending);
    EXPECT_EQ(GetU16(server.state.request.data() + 28), static_cast<std::uint16_t>(L'f'));
    EXPECT_EQ(GetU16(server.state.request.data() + 28 + 4 * 2), 0u);
}

TEST(EverythingIpcTransportTest, FallsBackToLegacyQueryForEverything140)
{
    FakeWindowServer server(true);
    const Exchange exchange = Query(L"fake", 3, 3000, FakeSdk2Target(server.className));

    EXPECT_TRUE(exchange.ok);
    EXPECT_FALSE(exchange.namedPipe);
    ASSERT_EQ(exchange.items.size(), 1u);
    EXPECT_EQ(exchange.items[0].path, L"C:\\Users\\docs");
    EXPECT_EQ(server.state.requestData, sdk2::kCopyDataQueryW);
    ASSERT_GE(server.state.request.size(), 20u);
    EXPECT_EQ(GetU32(server.state.request, 4), 1u); // distinct legacy reply id
    EXPECT_EQ(GetU32(server.state.request, 16), 3u);
    EXPECT_EQ(GetU16(server.state.request.data() + 20), static_cast<std::uint16_t>(L'f'));
}

TEST(EverythingIpcTransportTest, EmptyQueryOrZeroResults)
{
    const Exchange skipped = Query(L"", 5, 100, Target{});
    EXPECT_FALSE(skipped.ok);

    const Exchange zero = Query(L"notepad", 0, 100, Target{});
    EXPECT_FALSE(zero.ok);

    Target missing;
    missing.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
    missing.sdk3Pipes = {L"\\\\.\\pipe\\AtriumEverythingTest-Missing-" + std::to_wstring(GetCurrentProcessId())};
    const Exchange absent = Query(L"notepad", 5, 200, missing);
    EXPECT_FALSE(absent.ok);
    EXPECT_TRUE(absent.items.empty());
}

TEST(EverythingSearchTest, KeepsOnlyLatestQueryWhenEarlierRequestIsInFlight)
{
    FakePipeSequence pipes(2);
    ASSERT_TRUE(pipes.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x123;
    {
        atrium::everything::Options options;
        options.timeoutMs = 3000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipes.Name()};
        atrium::everything::Search search(notify, kReadyMessage, options);

        const std::uint32_t first = search.Query(L"first", 5);
        ASSERT_TRUE(pipes.WaitForRequest(0));
        const std::uint32_t second = search.Query(L"second", 5);
        const std::uint32_t third = search.Query(L"third", 5);
        pipes.Release(0);
        ASSERT_TRUE(pipes.WaitForRequest(1));
        EXPECT_EQ(pipes.Request(1), sdk3::BuildSearchRequest(L"third", 5));
        pipes.Release(1);

        std::vector<std::uint32_t> seen;
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, third, &seen));
        ASSERT_EQ(seen.size(), 1u);
        EXPECT_EQ(seen[0], third);
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 0;
        EXPECT_FALSE(search.Take(first, results, &total));
        EXPECT_FALSE(search.Take(second, results, &total));
        EXPECT_TRUE(search.Take(third, results, &total));
        EXPECT_EQ(total, 0u);
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, DiscardsUnconsumedResultWhenNewQueryStarts)
{
    FakePipeSequence pipes(2, 257);
    ASSERT_TRUE(pipes.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x124;
    {
        atrium::everything::Options options;
        options.timeoutMs = 3000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipes.Name()};
        atrium::everything::Search search(notify, kReadyMessage, options);

        const std::uint32_t first = search.Query(L"first", 5);
        ASSERT_TRUE(pipes.WaitForRequest(0));
        pipes.Release(0);
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, first));

        const std::uint32_t second = search.Query(L"second", 5);
        std::vector<atrium::filesearch::Result> results;
        EXPECT_FALSE(search.Take(first, results));
        ASSERT_TRUE(pipes.WaitForRequest(1));
        EXPECT_EQ(pipes.Request(1), sdk3::BuildSearchRequest(L"second", 5));
        pipes.Release(1);
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, second));
        std::uint64_t total = 0;
        bool ok = false;
        EXPECT_TRUE(search.Take(second, results, &total, &ok));
        EXPECT_TRUE(ok);
        EXPECT_EQ(total, 257u);
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, ReportsWhenTheEverythingQueryFailed)
{
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x125;
    {
        atrium::everything::Options options;
        options.timeoutMs = 120;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {L"\\\\.\\pipe\\AtriumEverythingTest-Missing-" + std::to_wstring(GetCurrentProcessId())};
        atrium::everything::Search search(notify, kReadyMessage, options);
        const std::uint32_t id = search.Query(L"missing", 5);
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, id));
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 99;
        bool ok = true;
        ASSERT_TRUE(search.Take(id, results, &total, &ok));
        EXPECT_FALSE(ok);
        EXPECT_EQ(total, 0u);
        EXPECT_TRUE(results.empty());
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, UsesSdk3NamedPipeWithoutSdk2Window)
{
    const std::wstring pipeName = UniquePipeName(L"AtriumEverythingPipeOnly");
    OneShotPipeServer server(pipeName, MakeSdk3SearchResponse({L"C:\\fake\\pipe-only.txt"}, 0, 1));
    ASSERT_TRUE(server.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x126;
    {
        atrium::everything::Options options;
        options.timeoutMs = 2000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipeName};
        atrium::everything::Search search(notify, kReadyMessage, options);
        const std::uint32_t id = search.Query(L"pipeonly", 5);
        ASSERT_TRUE(server.WaitRequest());
        EXPECT_EQ(server.Request(), sdk3::BuildSearchRequest(L"pipeonly", 5));
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, id));
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 0;
        bool ok = false;
        ASSERT_TRUE(search.Take(id, results, &total, &ok));
        EXPECT_TRUE(ok);
        EXPECT_EQ(total, 1u);
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].path, L"C:\\fake\\pipe-only.txt");
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, UsesProtocolMetadataWithoutFilesystemLookup)
{
    const std::wstring pipeName = UniquePipeName(L"AtriumEverythingMetadata");
    const std::wstring missingPath = L"Z:\\AtriumMissing-" + std::to_wstring(GetCurrentProcessId()) + L"\\folder";
    FILETIME modified{0x01020304u, 0x05060708u};
    OneShotPipeServer server(pipeName, MakeSdk3MetadataResponse(missingPath, 9876543210ull, modified, FILE_ATTRIBUTE_DIRECTORY));
    ASSERT_TRUE(server.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x129;
    {
        atrium::everything::Options options;
        options.timeoutMs = 2000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipeName};
        atrium::everything::Search search(notify, kReadyMessage, options);
        const std::uint32_t id = search.Query(L"metadata", 5);
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, id));
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 0;
        bool ok = false;
        ASSERT_TRUE(search.Take(id, results, &total, &ok));
        EXPECT_TRUE(ok);
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].path, missingPath);
        EXPECT_TRUE(results[0].folder) << "directory state must come from Everything's attributes, not from a filesystem lookup";
        EXPECT_EQ(results[0].size, 9876543210ull);
        EXPECT_EQ(results[0].modified.dwLowDateTime, modified.dwLowDateTime);
        EXPECT_EQ(results[0].modified.dwHighDateTime, modified.dwHighDateTime);
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, SupersedingStalledQueryCancelsItAndServesLatest)
{
    const std::wstring pipeName = UniquePipeName(L"AtriumEverythingSupersede");
    OneShotPipeServer stalled(pipeName);
    ASSERT_TRUE(stalled.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x127;
    {
        atrium::everything::Options options;
        options.timeoutMs = 5000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipeName};
        atrium::everything::Search search(notify, kReadyMessage, options);
        const std::uint32_t first = search.Query(L"first", 5);
        ASSERT_TRUE(stalled.WaitRequest());

        OneShotPipeServer answering(pipeName, MakeSdk3SearchResponse({}, 0, 0));
        ASSERT_TRUE(answering.Ok());
        const std::uint32_t second = search.Query(L"second", 5);
        ASSERT_TRUE(answering.WaitRequest(800)) << "the stalled SDK 3 request must be abandoned instead of waiting for its 5s timeout";
        EXPECT_EQ(answering.Request(), sdk3::BuildSearchRequest(L"second", 5));
        ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, second));
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 99;
        bool ok = false;
        EXPECT_FALSE(search.Take(first, results, &total, &ok));
        ASSERT_TRUE(search.Take(second, results, &total, &ok));
        EXPECT_TRUE(ok);
        EXPECT_EQ(total, 0u);
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, RetiringStalledSearchDoesNotBlockCaller)
{
    const std::wstring pipeName = UniquePipeName(L"AtriumEverythingRetire");
    OneShotPipeServer stalled(pipeName);
    ASSERT_TRUE(stalled.Ok());
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x128;
    {
        atrium::everything::Options options;
        options.timeoutMs = 8000;
        options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
        options.target.sdk3Pipes = {pipeName};
        auto cleanup = std::make_unique<atrium::AsyncCleanup>();
        auto search = std::make_unique<atrium::everything::Search>(notify, kReadyMessage, options);
        search->Query(L"stalled", 5);
        ASSERT_TRUE(stalled.WaitRequest());

        const ULONGLONG retireStart = GetTickCount64();
        search->Stop();
        std::shared_ptr<atrium::everything::Search> old(std::move(search));
        cleanup->Enqueue([old = std::move(old)]() mutable { old.reset(); });
        EXPECT_LT(GetTickCount64() - retireStart, 200u) << "switching the search backend must not wait for the in-flight request on the caller";

        const ULONGLONG drainStart = GetTickCount64();
        cleanup.reset(); // drains on the reaper: the cancelled pipe read must let the destructor finish promptly
        EXPECT_LT(GetTickCount64() - drainStart, 1000u) << "an invalidated query must abandon the stalled IPC instead of waiting for its timeout";
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, RequestIdsAreUniqueAcrossBackendInstances)
{
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x12A;
    atrium::everything::Options options;
    options.timeoutMs = 100;
    options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";
    options.target.sdk3Pipes = {L"\\\\.\\pipe\\AtriumEverythingTest-Missing-" + std::to_wstring(GetCurrentProcessId())};
    {
        atrium::everything::Search first(notify, kReadyMessage, options);
        atrium::everything::Search second(notify, kReadyMessage, options);
        const std::uint32_t firstId = first.Query(L"first", 5);
        const std::uint32_t secondId = second.Query(L"second", 5);
        EXPECT_NE(firstId, 0u);
        EXPECT_NE(secondId, 0u);
        EXPECT_NE(firstId, secondId) << "a retired backend's queued notification must never match a replacement backend";

        atrium::filesearch::Options fileOptions;
        fileOptions.disableService = true;
        fileOptions.fallbackUserFolders = false;
        atrium::filesearch::FileSearch files(notify, kReadyMessage, fileOptions);
        files.Start();
        const std::uint32_t fileId = files.Query(L"file", 5);
        EXPECT_NE(fileId, 0u);
        EXPECT_NE(fileId, firstId) << "FileSearch and Everything Search must share one request ID space";
        EXPECT_NE(fileId, secondId);
        files.Stop();
    }
    DestroyWindow(notify);
}

TEST(EverythingSearchTest, QueuedNotificationFromReplacedBackendCannotConsumeNewResult)
{
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x12B;
    const std::wstring oldPath = L"C:\\AtriumBackendTest\\old.txt";
    const std::wstring newPath = L"C:\\AtriumBackendTest\\new.txt";
    atrium::everything::Options options;
    options.timeoutMs = 2000;
    options.target.sdk2WindowClass = L"AtriumEverythingNoSuchWindowClass";

    std::uint32_t oldId = 0;
    {
        const std::wstring oldPipe = UniquePipeName(L"AtriumEverythingQueuedOld");
        options.target.sdk3Pipes = {oldPipe};
        OneShotPipeServer oldServer(oldPipe, MakeSdk3SearchResponse({oldPath}));
        ASSERT_TRUE(oldServer.Ok());
        atrium::everything::Search oldSearch(notify, kReadyMessage, options);
        oldId = oldSearch.Query(L"old", 5);
        ASSERT_TRUE(oldServer.WaitRequest());
        bool queued = false;
        const ULONGLONG deadline = GetTickCount64() + 3000;
        while (!queued && GetTickCount64() < deadline) {
            MSG msg{};
            if (PeekMessageW(&msg, notify, kReadyMessage, kReadyMessage, PM_NOREMOVE) && static_cast<std::uint32_t>(msg.wParam) == oldId)
                queued = true;
            else
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        }
        ASSERT_TRUE(queued) << "the retired backend's ready notification must still be sitting in the message queue";
        oldSearch.Stop();
    }

    const std::wstring newPipe = UniquePipeName(L"AtriumEverythingQueuedNew");
    options.target.sdk3Pipes = {newPipe};
    OneShotPipeServer newServer(newPipe, MakeSdk3SearchResponse({newPath}));
    ASSERT_TRUE(newServer.Ok());
    atrium::everything::Search newSearch(notify, kReadyMessage, options);
    const std::uint32_t newId = newSearch.Query(L"new", 5);
    ASSERT_TRUE(newServer.WaitRequest());
    EXPECT_NE(oldId, newId);
    std::vector<std::uint32_t> seen;
    ASSERT_TRUE(WaitForSearchMessage(kReadyMessage, newId, &seen));
    EXPECT_NE(std::find(seen.begin(), seen.end(), oldId), seen.end()) << "the stale ready message must have reached the queue first";

    std::vector<atrium::filesearch::Result> results;
    std::uint64_t total = 0;
    bool ok = false;
    EXPECT_FALSE(newSearch.Take(oldId, results, &total, &ok)) << "a stale notification must not consume the replacement backend's result";
    ASSERT_TRUE(newSearch.Take(newId, results, &total, &ok));
    EXPECT_TRUE(ok);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].path, newPath);
    DestroyWindow(notify);
}

TEST(EverythingSearchLiveTest, PublicSearchCompletesWhenEverythingIsRunning)
{
    if (!EndpointPresent())
        GTEST_SKIP() << "Everything is not running";
    const HWND notify = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(notify, nullptr);
    constexpr UINT kReadyMessage = WM_APP + 0x122;
    {
        atrium::everything::Options options;
        options.timeoutMs = 3000;
        atrium::everything::Search search(notify, kReadyMessage, options);
        const std::uint32_t id = search.Query(L"notepad", 5);
        bool got = false;
        const ULONGLONG deadline = GetTickCount64() + 6000;
        while (!got && GetTickCount64() < deadline) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == kReadyMessage && static_cast<std::uint32_t>(msg.wParam) == id)
                    got = true;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!got)
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 25, QS_ALLINPUT);
        }
        EXPECT_TRUE(got);
        std::vector<atrium::filesearch::Result> results;
        std::uint64_t total = 0;
        bool ok = false;
        EXPECT_TRUE(search.Take(id, results, &total, &ok));
        EXPECT_TRUE(ok) << "Everything must answer, not merely time out and still produce a ready outcome";
        EXPECT_GE(total, static_cast<std::uint64_t>(results.size()));
        for (const auto& result : results)
            EXPECT_FALSE(result.path.empty());
    }
    DestroyWindow(notify);
}

} // namespace
