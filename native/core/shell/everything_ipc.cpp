#include "shell/everything_ipc.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <string_view>
#include <utility>

namespace atrium::everything::ipc {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr size_t kMaxResponseBytes = 64u * 1024u * 1024u;
constexpr size_t kPipeIoChunk = 1u << 20;
constexpr size_t kList2HeaderSize = 20;
constexpr size_t kList2ItemSize = 8;
constexpr size_t kLegacyListHeaderSize = 28;
constexpr size_t kLegacyItemSize = 12;

bool Cancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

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

// Everything SDK 3 length-prefix encoding (the SDK calls it len_vlq).
void AppendVlq(Bytes& out, size_t value)
{
    if (value < 0xffu) {
        out.push_back(static_cast<std::uint8_t>(value));
        return;
    }
    value -= 0xffu;
    out.push_back(0xffu);
    if (value < 0xffffu) {
        AppendU16(out, static_cast<std::uint16_t>(value));
        return;
    }
    value -= 0xffffu;
    out.push_back(0xffu);
    out.push_back(0xffu);
    if (value < 0xffffffffu) {
        AppendU32(out, static_cast<std::uint32_t>(value));
        return;
    }
    value -= 0xffffffffu;
    out.push_back(0xffu);
    out.push_back(0xffu);
    out.push_back(0xffu);
    out.push_back(0xffu);
    AppendU64(out, static_cast<std::uint64_t>(value));
}

std::uint32_t PeekU32(const std::uint8_t* data)
{
    std::uint32_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

bool WideToUtf8(const std::wstring& text, std::string& out)
{
    out.clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        return false;
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0)
        return false;
    out.resize(static_cast<size_t>(count));
    const int written = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), count, nullptr, nullptr);
    if (written != count) {
        out.clear();
        return false;
    }
    return true;
}

std::wstring Utf8ToWide(const std::uint8_t* data, size_t size)
{
    if (size == 0 || size > static_cast<size_t>(std::numeric_limits<int>::max()))
        return {};
    const char* text = reinterpret_cast<const char*>(data);
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, static_cast<int>(size), nullptr, 0);
    if (count > 0) {
        std::wstring out(static_cast<size_t>(count), L'\0');
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, static_cast<int>(size), out.data(), count) == count)
            return out;
    }
    // Older es.exe exports fell back to the ANSI code page; keep that tolerance for odd names.
    const int ansiCount = MultiByteToWideChar(CP_ACP, 0, text, static_cast<int>(size), nullptr, 0);
    if (ansiCount <= 0)
        return {};
    std::wstring out(static_cast<size_t>(ansiCount), L'\0');
    if (MultiByteToWideChar(CP_ACP, 0, text, static_cast<int>(size), out.data(), ansiCount) != ansiCount)
        return {};
    return out;
}

bool IsSchemeName(const std::wstring& text)
{
    const size_t colon = text.find(L':');
    return colon != std::wstring::npos && colon + 2 < text.size() && text[colon + 1] == L'/' && text[colon + 2] == L'/';
}

class Reader {
public:
    Reader(const std::uint8_t* data, size_t size) : data_(data), size_(size) {}

    size_t Remaining() const { return size_ - pos_; }

    bool U8(std::uint8_t& value)
    {
        if (Remaining() < 1)
            return false;
        value = data_[pos_++];
        return true;
    }

    bool U16(std::uint16_t& value)
    {
        if (Remaining() < 2)
            return false;
        std::memcpy(&value, data_ + pos_, sizeof(value));
        pos_ += 2;
        return true;
    }

    bool U32(std::uint32_t& value)
    {
        if (Remaining() < 4)
            return false;
        std::memcpy(&value, data_ + pos_, sizeof(value));
        pos_ += 4;
        return true;
    }

    bool U64(std::uint64_t& value)
    {
        if (Remaining() < 8)
            return false;
        std::memcpy(&value, data_ + pos_, sizeof(value));
        pos_ += 8;
        return true;
    }

    bool SizeT(bool is64, size_t& value)
    {
        if (is64) {
            std::uint64_t wide = 0;
            if (!U64(wide))
                return false;
            value = static_cast<size_t>(wide);
            return true;
        }
        std::uint32_t narrow = 0;
        if (!U32(narrow))
            return false;
        value = static_cast<size_t>(narrow);
        return true;
    }

    bool Read(void* out, size_t count)
    {
        if (Remaining() < count)
            return false;
        if (count != 0)
            std::memcpy(out, data_ + pos_, count);
        pos_ += count;
        return true;
    }

    bool Skip(size_t count)
    {
        if (Remaining() < count)
            return false;
        pos_ += count;
        return true;
    }

    bool Bytes(size_t count, std::string_view& out)
    {
        if (Remaining() < count)
            return false;
        out = std::string_view(reinterpret_cast<const char*>(data_ + pos_), count);
        pos_ += count;
        return true;
    }

    bool Vlq(size_t& value)
    {
        std::uint8_t byte = 0;
        if (!U8(byte))
            return false;
        if (byte < 0xffu) {
            value = byte;
            return true;
        }
        std::uint16_t word = 0;
        if (!U16(word))
            return false;
        size_t total = size_t{0xff} + static_cast<size_t>(word);
        if (word < 0xffffu) {
            value = total;
            return true;
        }
        std::uint32_t dword = 0;
        if (!U32(dword))
            return false;
        if (dword < 0xffffffffu) {
            if (total > std::numeric_limits<size_t>::max() - static_cast<size_t>(dword))
                return false;
            value = total + static_cast<size_t>(dword);
            return true;
        }
        std::uint64_t qword = 0;
        if (!U64(qword))
            return false;
        if (total > std::numeric_limits<size_t>::max() - 0xffffffffu)
            return false;
        total += 0xffffffffu;
        if (qword >= static_cast<std::uint64_t>(std::numeric_limits<size_t>::max()))
            return false;
        if (total > std::numeric_limits<size_t>::max() - static_cast<size_t>(qword))
            return false;
        value = total + static_cast<size_t>(qword);
        return true;
    }

    bool PString(std::string_view& out)
    {
        size_t length = 0;
        if (!Vlq(length))
            return false;
        return Bytes(length, out);
    }

private:
    const std::uint8_t* data_;
    size_t size_;
    size_t pos_ = 0;
};

bool ReadWideField(Reader& fields, std::wstring& out)
{
    std::uint32_t chars = 0;
    if (!fields.U32(chars))
        return false;
    const size_t count = static_cast<size_t>(chars);
    if (count > (std::numeric_limits<size_t>::max() / sizeof(wchar_t)) - 1)
        return false;
    const size_t bytes = (count + 1) * sizeof(wchar_t);
    if (fields.Remaining() < bytes)
        return false;
    out.resize(count);
    if (count != 0 && !fields.Read(out.data(), count * sizeof(wchar_t)))
        return false;
    return fields.Skip(sizeof(wchar_t)); // the terminator
}

bool ReadWideZ(const std::uint8_t* data, size_t size, std::uint32_t offset, std::wstring& out)
{
    if (offset >= size)
        return false;
    const size_t available = size - static_cast<size_t>(offset);
    std::wstring text;
    for (size_t pos = 0; pos + sizeof(wchar_t) <= available; pos += sizeof(wchar_t)) {
        wchar_t ch = 0;
        std::memcpy(&ch, data + offset + pos, sizeof(ch));
        if (ch == L'\0') {
            out = std::move(text);
            return true;
        }
        text.push_back(ch);
    }
    return false;
}

std::wstring JoinPath(const std::wstring& path, const std::wstring& name)
{
    if (path.empty())
        return name;
    std::wstring full = path;
    full += IsSchemeName(path) ? L'/' : L'\\';
    full += name;
    return full;
}

bool IsPStringType(std::uint8_t type)
{
    switch (type) {
    case 8:  // PSTRING
    case 9:  // PSTRING_MULTISTRING
    case 10: // PSTRING_STRING_REFERENCE
    case 14: // PSTRING_FOLDER_REFERENCE
    case 15: // PSTRING_FILE_OR_FOLDER_REFERENCE
        return true;
    default: return false;
    }
}

} // namespace

// ---- Everything SDK 2: window-message IPC (Everything 1.4, also answered by 1.5) ----

namespace sdk2 {

std::vector<std::uint8_t> BuildQuery2W(const std::wstring& text, size_t maxResults, DWORD replyWindow, DWORD replyMessage)
{
    Bytes out;
    out.reserve(28 + (text.size() + 1) * sizeof(wchar_t));
    AppendU32(out, replyWindow);
    AppendU32(out, replyMessage);
    AppendU32(out, 0); // search_flags: Everything defaults (no match case/path/regex)
    AppendU32(out, 0); // offset
    AppendU32(out, static_cast<std::uint32_t>(std::min<size_t>(maxResults, 0xffffffffu)));
    AppendU32(out, kRequestFullPathAndName | kRequestSize | kRequestDateModified | kRequestAttributes);
    AppendU32(out, kSortNameAscending);
    for (const wchar_t ch : text)
        AppendU16(out, static_cast<std::uint16_t>(ch));
    AppendU16(out, 0);
    return out;
}

std::vector<std::uint8_t> BuildLegacyQueryW(const std::wstring& text, size_t maxResults, DWORD replyWindow, DWORD replyMessage)
{
    Bytes out;
    out.reserve(20 + (text.size() + 1) * sizeof(wchar_t));
    AppendU32(out, replyWindow);
    AppendU32(out, replyMessage);
    AppendU32(out, 0); // search_flags
    AppendU32(out, 0); // offset
    AppendU32(out, static_cast<std::uint32_t>(std::min<size_t>(maxResults, 0xffffffffu)));
    for (const wchar_t ch : text)
        AppendU16(out, static_cast<std::uint16_t>(ch));
    AppendU16(out, 0);
    return out;
}

bool ParseList2W(const std::uint8_t* data, size_t size, size_t maxResults, std::vector<Item>& items, std::uint64_t* totalMatchesOut)
{
    items.clear();
    if (totalMatchesOut)
        *totalMatchesOut = 0;
    if (!data || size < kList2HeaderSize)
        return false;
    Reader header(data, size);
    std::uint32_t totalItems = 0;
    std::uint32_t numItems = 0;
    std::uint32_t offset = 0;
    std::uint32_t requestFlags = 0;
    std::uint32_t sortType = 0;
    if (!header.U32(totalItems) || !header.U32(numItems) || !header.U32(offset) || !header.U32(requestFlags) || !header.U32(sortType))
        return false;
    (void)totalItems;
    (void)offset;
    (void)sortType;
    if (static_cast<size_t>(numItems) > (size - kList2HeaderSize) / kList2ItemSize)
        return false;
    const bool hasFullPath = (requestFlags & kRequestFullPathAndName) != 0;
    const bool hasPathAndName = (requestFlags & 0x00000001u) != 0 && (requestFlags & 0x00000002u) != 0;
    if (!hasFullPath && !hasPathAndName)
        return false;
    std::vector<Item> parsed;
    for (std::uint32_t i = 0; i < numItems; ++i) {
        if (maxResults != 0 && parsed.size() >= maxResults)
            break;
        const size_t itemPos = kList2HeaderSize + static_cast<size_t>(i) * kList2ItemSize;
        const std::uint32_t itemFlags = PeekU32(data + itemPos); // FOLDER (1) | DRIVE (2)
        const std::uint32_t dataOffset = PeekU32(data + itemPos + 4);
        if (dataOffset >= size)
            return false;
        Reader fields(data + dataOffset, size - static_cast<size_t>(dataOffset));
        std::wstring name;
        std::wstring folder;
        std::wstring fullPath;
        if ((requestFlags & 0x00000001u) != 0 && !ReadWideField(fields, name))
            return false;
        if ((requestFlags & 0x00000002u) != 0 && !ReadWideField(fields, folder))
            return false;
        if ((requestFlags & kRequestFullPathAndName) != 0 && !ReadWideField(fields, fullPath))
            return false;
        if ((requestFlags & kRequestExtension) != 0) {
            std::wstring extension;
            if (!ReadWideField(fields, extension))
                return false;
        }
        std::uint64_t itemSize = 0;
        if ((requestFlags & kRequestSize) != 0 && !fields.U64(itemSize))
            return false;
        if ((requestFlags & kRequestDateCreated) != 0) {
            std::uint64_t created = 0;
            if (!fields.U64(created))
                return false;
        }
        std::uint64_t modified = 0;
        if ((requestFlags & kRequestDateModified) != 0 && !fields.U64(modified))
            return false;
        if ((requestFlags & kRequestDateAccessed) != 0) {
            std::uint64_t accessed = 0;
            if (!fields.U64(accessed))
                return false;
        }
        std::uint32_t attributes = 0;
        if ((requestFlags & kRequestAttributes) != 0 && !fields.U32(attributes))
            return false;
        std::wstring resolved;
        if (hasFullPath)
            resolved = std::move(fullPath);
        else if (hasPathAndName)
            resolved = JoinPath(folder, name);
        else
            return false;
        if (!resolved.empty()) {
            Item item;
            item.path = std::move(resolved);
            item.folder = (itemFlags & 0x3u) != 0 || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            item.size = itemSize;
            item.modified.dwLowDateTime = static_cast<DWORD>(modified & 0xffffffffu);
            item.modified.dwHighDateTime = static_cast<DWORD>(modified >> 32);
            parsed.push_back(std::move(item));
        }
    }
    items = std::move(parsed);
    if (totalMatchesOut)
        *totalMatchesOut = totalItems;
    return true;
}

bool ParseLegacyListW(const std::uint8_t* data, size_t size, size_t maxResults, std::vector<Item>& items, std::uint64_t* totalMatchesOut)
{
    items.clear();
    if (totalMatchesOut)
        *totalMatchesOut = 0;
    if (!data || size < kLegacyListHeaderSize)
        return false;
    Reader header(data, size);
    std::uint32_t totalFolders = 0;
    std::uint32_t totalFiles = 0;
    std::uint32_t totalItems = 0;
    std::uint32_t numFolders = 0;
    std::uint32_t numFiles = 0;
    std::uint32_t numItems = 0;
    std::uint32_t offset = 0;
    if (!header.U32(totalFolders) || !header.U32(totalFiles) || !header.U32(totalItems) || !header.U32(numFolders) || !header.U32(numFiles) ||
        !header.U32(numItems) || !header.U32(offset))
        return false;
    (void)totalFolders;
    (void)totalFiles;
    (void)totalItems;
    (void)numFolders;
    (void)numFiles;
    (void)offset;
    if (static_cast<size_t>(numItems) > (size - kLegacyListHeaderSize) / kLegacyItemSize)
        return false;
    std::vector<Item> parsed;
    for (std::uint32_t i = 0; i < numItems; ++i) {
        if (maxResults != 0 && parsed.size() >= maxResults)
            break;
        const size_t itemPos = kLegacyListHeaderSize + static_cast<size_t>(i) * kLegacyItemSize;
        const std::uint32_t itemFlags = PeekU32(data + itemPos); // FOLDER (1) | DRIVE (2)
        const std::uint32_t filenameOffset = PeekU32(data + itemPos + 4);
        const std::uint32_t pathOffset = PeekU32(data + itemPos + 8);
        std::wstring filename;
        std::wstring folder;
        if (!ReadWideZ(data, size, filenameOffset, filename) || !ReadWideZ(data, size, pathOffset, folder))
            return false;
        std::wstring full = JoinPath(folder, filename);
        if (!full.empty()) {
            Item item;
            item.path = std::move(full);
            item.folder = (itemFlags & 0x3u) != 0;
            parsed.push_back(std::move(item));
        }
    }
    items = std::move(parsed);
    if (totalMatchesOut)
        *totalMatchesOut = totalItems;
    return true;
}

} // namespace sdk2

// ---- Everything SDK 3: named-pipe IPC (Everything 1.5) ----

namespace sdk3 {

std::vector<std::uint8_t> BuildSearchRequest(const std::wstring& text, size_t maxResults)
{
    std::string utf8;
    if (!WideToUtf8(text, utf8))
        return {};
    Bytes out;
    out.reserve(32 + utf8.size());
    const DWORD flags = sizeof(size_t) == 8 ? kSearchFlag64Bit : 0;
    AppendU32(out, flags);
    AppendVlq(out, utf8.size());
    out.insert(out.end(), utf8.begin(), utf8.end());
    AppendSizeT(out, 0); // viewport offset
    AppendSizeT(out, maxResults);
    // Name ascending: the SDK's default and what SDK 2 sends.
    AppendVlq(out, 1);
    AppendU32(out, kPropertyIdName);
    AppendU32(out, 0);
    // Resolve the path and read the display metadata from Everything's own index; never stat the
    // result path on disk, where an offline or unreachable network path could block the worker.
    AppendVlq(out, 4);
    AppendU32(out, kPropertyIdFullPath);
    AppendU32(out, 0);
    AppendU32(out, kPropertyIdSize);
    AppendU32(out, 0);
    AppendU32(out, kPropertyIdDateModified);
    AppendU32(out, 0);
    AppendU32(out, kPropertyIdAttributes);
    AppendU32(out, 0);
    return out;
}

namespace {

struct Property {
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    std::uint8_t type = 0;
};

struct SearchMetadata {
    bool is64 = false;
    size_t viewportCount = 0;
    std::uint64_t totalMatches = 0;
    std::vector<Property> properties;
    bool canResolvePath = false;
};

bool Expired(ULONGLONG deadline) { return deadline != 0 && GetTickCount64() >= deadline; }

bool Stopped(ULONGLONG deadline, const std::atomic<bool>* cancel) { return Cancelled(cancel) || Expired(deadline); }

void NotePathProperty(const Property& property, bool& hasFullPath, bool& hasPath, bool& hasName)
{
    if ((property.flags & 0x3u) != 0 || !IsPStringType(property.type))
        return;
    if (property.id == kPropertyIdFullPath)
        hasFullPath = true;
    else if (property.id == kPropertyIdPath)
        hasPath = true;
    else if (property.id == kPropertyIdName)
        hasName = true;
}

bool ReadSearchMetadata(Reader& reader, SearchMetadata& metadata, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    if (Stopped(deadline, cancel))
        return false;
    std::uint32_t validFlags = 0;
    if (!reader.U32(validFlags))
        return false;
    metadata.is64 = (validFlags & kSearchFlag64Bit) != 0;
    size_t folderCount = 0;
    size_t fileCount = 0;
    if (!reader.SizeT(metadata.is64, folderCount) || !reader.SizeT(metadata.is64, fileCount))
        return false;
    const auto folders = static_cast<std::uint64_t>(folderCount);
    const auto files = static_cast<std::uint64_t>(fileCount);
    metadata.totalMatches = folders > std::numeric_limits<std::uint64_t>::max() - files ? std::numeric_limits<std::uint64_t>::max() : folders + files;
    if ((validFlags & kSearchFlagTotalSize) != 0) {
        std::uint64_t totalSize = 0;
        if (!reader.U64(totalSize))
            return false;
    }
    size_t ignored = 0;
    if (!reader.SizeT(metadata.is64, ignored) || !reader.SizeT(metadata.is64, metadata.viewportCount))
        return false;
    size_t sortCount = 0;
    if (!reader.Vlq(sortCount) || sortCount > reader.Remaining() / 8)
        return false;
    for (size_t i = 0; i < sortCount; ++i) {
        if (Stopped(deadline, cancel))
            return false;
        std::uint32_t propertyId = 0;
        std::uint32_t sortFlags = 0;
        if (!reader.U32(propertyId) || !reader.U32(sortFlags))
            return false;
    }
    size_t propertyCount = 0;
    if (!reader.Vlq(propertyCount) || propertyCount > reader.Remaining() / 9)
        return false;
    metadata.properties.reserve(propertyCount);
    bool hasFullPath = false;
    bool hasPath = false;
    bool hasName = false;
    for (size_t i = 0; i < propertyCount; ++i) {
        if (Stopped(deadline, cancel))
            return false;
        Property property;
        if (!reader.U32(property.id) || !reader.U32(property.flags) || !reader.U8(property.type))
            return false;
        NotePathProperty(property, hasFullPath, hasPath, hasName);
        metadata.properties.push_back(property);
    }
    metadata.canResolvePath = hasFullPath || (hasPath && hasName);
    if (metadata.viewportCount > reader.Remaining())
        return false;
    return metadata.viewportCount == 0 || metadata.canResolvePath;
}

bool SkipPropertyValue(Reader& reader, std::uint8_t type, bool is64)
{
    switch (type) {
    case 0: // NULL
        return true;
    case 1:  // BYTE
    case 20: // BYTE_GET_TEXT
        return reader.Skip(1);
    case 2:  // WORD
    case 18: // WORD_GET_TEXT
        return reader.Skip(2);
    case 3:  // DWORD
    case 4:  // DWORD_FIXED_Q1K
    case 12: // INT32_FIXED_Q1K
    case 13: // INT32_FIXED_Q1M
    case 17: // DWORD_GET_TEXT
        return reader.Skip(4);
    case 5: // UINT64
        return reader.Skip(8);
    case 6: // UINT128
        return reader.Skip(16);
    case 7: // DIMENSIONS (two DWORDs)
        return reader.Skip(8);
    case 11: // SIZE_T
        return reader.Skip(is64 ? 8 : 4);
    case 16: { // BLOB8
        std::uint8_t length = 0;
        return reader.U8(length) && reader.Skip(length);
    }
    case 19: { // BLOB16
        std::uint16_t length = 0;
        return reader.U16(length) && reader.Skip(length);
    }
    default:
        // We never request PROPVARIANT (21) or vendor-specific types.
        return false;
    }
}

struct ItemTexts {
    std::string_view fullPath;
    std::string_view path;
    std::string_view name;
    bool hasFullPath = false;
    bool hasPath = false;
    bool hasName = false;
    std::uint64_t size = 0;
    FILETIME modified{};
    std::uint32_t attributes = 0;
    bool hasAttributes = false;
};

bool ReadPropertyValue(Reader& reader, const Property& property, bool is64, ItemTexts& texts)
{
    if ((property.flags & 0x3u) != 0) { // FORMAT | HIGHLIGHT: always a pstring
        std::string_view ignored;
        return reader.PString(ignored);
    }
    if (IsPStringType(property.type)) {
        std::string_view text;
        if (!reader.PString(text))
            return false;
        if (property.id == kPropertyIdFullPath && !texts.hasFullPath) {
            texts.fullPath = text;
            texts.hasFullPath = true;
        } else if (property.id == kPropertyIdPath && !texts.hasPath) {
            texts.path = text;
            texts.hasPath = true;
        } else if (property.id == kPropertyIdName && !texts.hasName) {
            texts.name = text;
            texts.hasName = true;
        }
        return true;
    }
    if (property.type == 3) { // DWORD
        std::uint32_t value = 0;
        if (!reader.U32(value))
            return false;
        if (property.id == kPropertyIdAttributes) {
            texts.attributes = value;
            texts.hasAttributes = true;
        }
        return true;
    }
    if (property.type == 5) { // UINT64
        std::uint64_t value = 0;
        if (!reader.U64(value))
            return false;
        if (property.id == kPropertyIdSize)
            texts.size = value;
        else if (property.id == kPropertyIdDateModified) {
            texts.modified.dwLowDateTime = static_cast<DWORD>(value & 0xffffffffu);
            texts.modified.dwHighDateTime = static_cast<DWORD>(value >> 32);
        }
        return true;
    }
    return SkipPropertyValue(reader, property.type, is64);
}

bool ReadSearchItem(Reader& reader, const SearchMetadata& metadata, Item& resolved, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    if (Stopped(deadline, cancel))
        return false;
    std::uint8_t itemFlags = 0;
    if (!reader.U8(itemFlags))
        return false;
    ItemTexts texts;
    for (const Property& property : metadata.properties) {
        if (Stopped(deadline, cancel))
            return false;
        if (!ReadPropertyValue(reader, property, metadata.is64, texts))
            return false;
    }
    if (texts.hasFullPath) {
        resolved.path = Utf8ToWide(reinterpret_cast<const std::uint8_t*>(texts.fullPath.data()), texts.fullPath.size());
    } else {
        if (!texts.hasPath || !texts.hasName)
            return false;
        const std::wstring folder = Utf8ToWide(reinterpret_cast<const std::uint8_t*>(texts.path.data()), texts.path.size());
        const std::wstring name = Utf8ToWide(reinterpret_cast<const std::uint8_t*>(texts.name.data()), texts.name.size());
        resolved.path = JoinPath(folder, name);
    }
    // The item-flags byte identifies folders (Everything3_IsFolderResult); also honor the
    // ATTRIBUTES directory bit when the response includes that property.
    resolved.folder = (itemFlags & 0x01u) != 0 || (texts.hasAttributes && (texts.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    resolved.size = texts.size;
    resolved.modified = texts.modified;
    return true;
}

} // namespace

bool ParseSearchResponse(const std::uint8_t* data, size_t size, std::vector<Item>& items, std::uint64_t* totalMatchesOut, ULONGLONG deadline,
                         const std::atomic<bool>* cancel)
{
    items.clear();
    if (totalMatchesOut)
        *totalMatchesOut = 0;
    if (!data || Cancelled(cancel))
        return false;
    Reader reader(data, size);
    SearchMetadata metadata;
    if (!ReadSearchMetadata(reader, metadata, deadline, cancel))
        return false;
    std::vector<Item> parsed;
    for (size_t i = 0; i < metadata.viewportCount; ++i) {
        Item resolved;
        if (!ReadSearchItem(reader, metadata, resolved, deadline, cancel))
            return false;
        if (!resolved.path.empty())
            parsed.push_back(std::move(resolved));
    }
    items = std::move(parsed);
    if (totalMatchesOut)
        *totalMatchesOut = metadata.totalMatches;
    return true;
}

} // namespace sdk3

// ---- Transports ----

namespace {

std::wstring EscapeInstanceName(const std::wstring& instance)
{
    std::wstring escaped;
    for (const wchar_t ch : instance) {
        if (ch == L'%' || ch == L':' || ch == L'\\') {
            auto hex = [](unsigned value) -> wchar_t { return static_cast<wchar_t>(value < 10 ? L'0' + value : L'A' + (value - 10)); };
            const auto code = static_cast<unsigned>(ch);
            escaped += L'%';
            escaped += hex((code >> 4) & 0xf);
            escaped += hex(code & 0xf);
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

struct PipeConnection {
    HANDLE handle = INVALID_HANDLE_VALUE;
    HANDLE event = nullptr;

    ~PipeConnection() { Close(); }
    PipeConnection() = default;
    PipeConnection(const PipeConnection&) = delete;
    PipeConnection& operator=(const PipeConnection&) = delete;

    void Close()
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
        if (event) {
            CloseHandle(event);
            event = nullptr;
        }
    }
};

bool DoneOrCancelled(ULONGLONG deadline, const std::atomic<bool>* cancel) { return Cancelled(cancel) || (deadline != 0 && GetTickCount64() >= deadline); }

bool WaitOverlapped(HANDLE handle, HANDLE event, OVERLAPPED& overlapped, ULONGLONG deadline, const std::atomic<bool>* cancel, DWORD& transferred)
{
    for (;;) {
        if (DoneOrCancelled(deadline, cancel)) {
            CancelIoEx(handle, &overlapped);
            DWORD ignored = 0;
            GetOverlappedResult(handle, &overlapped, &ignored, TRUE);
            return false;
        }
        const ULONGLONG now = GetTickCount64();
        const DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 25));
        const DWORD wait = WaitForSingleObject(event, waitMs);
        if (wait == WAIT_OBJECT_0)
            return GetOverlappedResult(handle, &overlapped, &transferred, FALSE) != FALSE;
        if (wait != WAIT_TIMEOUT) {
            CancelIoEx(handle, &overlapped);
            DWORD ignored = 0;
            GetOverlappedResult(handle, &overlapped, &ignored, TRUE);
            return false;
        }
    }
}

bool PipeWrite(PipeConnection& pipe, const void* data, size_t size, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    while (size > 0) {
        if (DoneOrCancelled(deadline, cancel))
            return false;
        const size_t chunk = std::min<size_t>(size, kPipeIoChunk);
        OVERLAPPED overlapped{};
        overlapped.hEvent = pipe.event;
        ResetEvent(pipe.event);
        DWORD written = 0;
        const BOOL ok = WriteFile(pipe.handle, bytes, static_cast<DWORD>(chunk), &written, &overlapped);
        if (ok) {
            if (written == 0)
                return false;
        } else {
            if (GetLastError() != ERROR_IO_PENDING || !WaitOverlapped(pipe.handle, pipe.event, overlapped, deadline, cancel, written) || written == 0)
                return false;
        }
        bytes += written;
        size -= written;
        if (DoneOrCancelled(deadline, cancel))
            return false;
    }
    return true;
}

bool PipeReadExact(PipeConnection& pipe, void* data, size_t size, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    auto* bytes = static_cast<std::uint8_t*>(data);
    while (size > 0) {
        if (DoneOrCancelled(deadline, cancel))
            return false;
        const size_t chunk = std::min<size_t>(size, kPipeIoChunk);
        OVERLAPPED overlapped{};
        overlapped.hEvent = pipe.event;
        ResetEvent(pipe.event);
        DWORD read = 0;
        const BOOL ok = ReadFile(pipe.handle, bytes, static_cast<DWORD>(chunk), &read, &overlapped);
        if (ok) {
            if (read == 0)
                return false;
        } else {
            if (GetLastError() != ERROR_IO_PENDING || !WaitOverlapped(pipe.handle, pipe.event, overlapped, deadline, cancel, read) || read == 0)
                return false;
        }
        bytes += read;
        size -= read;
        if (DoneOrCancelled(deadline, cancel))
            return false;
    }
    return true;
}

bool OpenAnyPipe(const std::vector<std::wstring>& names, ULONGLONG deadline, const std::atomic<bool>* cancel, PipeConnection& pipe)
{
    for (const std::wstring& name : names) {
        if (name.empty())
            continue;
        for (;;) {
            if (DoneOrCancelled(deadline, cancel))
                return false;
            HANDLE handle = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (handle != INVALID_HANDLE_VALUE) {
                HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (!event) {
                    CloseHandle(handle);
                    return false;
                }
                pipe.handle = handle;
                pipe.event = event;
                return true;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_PIPE_BUSY)
                break;
            for (;;) {
                if (DoneOrCancelled(deadline, cancel))
                    return false;
                const ULONGLONG now = GetTickCount64();
                const DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 25));
                if (WaitNamedPipeW(name.c_str(), waitMs))
                    break;
                const DWORD waitError = GetLastError();
                if (waitError != ERROR_SEM_TIMEOUT && waitError != WAIT_TIMEOUT && waitError != 0)
                    return false;
            }
        }
    }
    return false;
}

bool SendPipeCommand(PipeConnection& pipe, DWORD command, const Bytes& payload, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    if (DoneOrCancelled(deadline, cancel) || payload.size() > std::numeric_limits<DWORD>::max())
        return false;
    Bytes message;
    message.reserve(8 + payload.size());
    AppendU32(message, command);
    AppendU32(message, static_cast<DWORD>(payload.size()));
    message.insert(message.end(), payload.begin(), payload.end());
    return PipeWrite(pipe, message.data(), message.size(), deadline, cancel);
}

bool ReadPipeResponse(PipeConnection& pipe, ULONGLONG deadline, const std::atomic<bool>* cancel, Bytes& payload)
{
    payload.clear();
    for (;;) {
        if (DoneOrCancelled(deadline, cancel))
            return false;
        std::uint8_t header[8]{};
        if (!PipeReadExact(pipe, header, sizeof(header), deadline, cancel))
            return false;
        const DWORD code = PeekU32(header);
        const DWORD size = PeekU32(header + 4);
        if (size > kMaxResponseBytes || payload.size() > kMaxResponseBytes - size)
            return false;
        if (code == sdk3::kResponseOk || code == sdk3::kResponseOkMoreData) {
            if (code == sdk3::kResponseOkMoreData && size == 0)
                return false; // a continuation frame must make progress
            const size_t offset = payload.size();
            payload.resize(offset + size);
            if (size != 0 && !PipeReadExact(pipe, payload.data() + offset, size, deadline, cancel))
                return false;
            if (code == sdk3::kResponseOk)
                return true;
            continue;
        }
        std::uint8_t sink[512];
        size_t remaining = size;
        while (remaining > 0) {
            const size_t chunk = std::min<size_t>(remaining, sizeof(sink));
            if (!PipeReadExact(pipe, sink, chunk, deadline, cancel))
                break;
            remaining -= chunk;
        }
        return false;
    }
}

bool QuerySdk3(const std::wstring& text, size_t maxResults, ULONGLONG deadline, const Target& target, const std::atomic<bool>* cancel, std::vector<Item>& items,
               std::uint64_t& totalMatches)
{
    items.clear();
    totalMatches = 0;
    if (DoneOrCancelled(deadline, cancel))
        return false;
    const std::vector<std::wstring> pipes = target.sdk3Pipes.empty() ? DefaultNamedPipes() : target.sdk3Pipes;
    PipeConnection pipe;
    if (!OpenAnyPipe(pipes, deadline, cancel, pipe))
        return false;
    const Bytes request = sdk3::BuildSearchRequest(text, maxResults);
    if (request.empty())
        return false;
    if (!SendPipeCommand(pipe, sdk3::kCommandSearch, request, deadline, cancel))
        return false;
    Bytes response;
    if (!ReadPipeResponse(pipe, deadline, cancel, response))
        return false;
    std::vector<Item> parsed;
    if (!sdk3::ParseSearchResponse(response.data(), response.size(), parsed, &totalMatches, deadline, cancel))
        return false;
    items = std::move(parsed);
    return true;
}

constexpr wchar_t kReplyWindowClass[] = L"AtriumEverythingIpcReply";

struct ReplyState {
    DWORD message = sdk2::kReplyMessage;
    bool received = false;
    Bytes bytes;
};

LRESULT CALLBACK ReplyWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    (void)wParam;
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    if (message == WM_COPYDATA) {
        auto* state = reinterpret_cast<ReplyState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        const auto* copy = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (state && copy && copy->dwData == state->message) {
            if (copy->cbData == 0) {
                state->bytes.clear();
                state->received = true;
            } else if (copy->lpData && copy->cbData <= kMaxResponseBytes) {
                const auto* begin = static_cast<const std::uint8_t*>(copy->lpData);
                state->bytes.assign(begin, begin + copy->cbData);
                state->received = true;
            }
            return TRUE;
        }
        return FALSE;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool EnsureReplyClass()
{
    static std::once_flag once;
    static bool ready = false;
    std::call_once(once, [] {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = ReplyWindowProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = kReplyWindowClass;
        const ATOM atom = RegisterClassExW(&windowClass);
        ready = atom != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    });
    return ready;
}

struct ReplyWindowGuard {
    HWND hwnd = nullptr;
    explicit ReplyWindowGuard(HWND window) : hwnd(window) {}
    ~ReplyWindowGuard()
    {
        if (hwnd)
            DestroyWindow(hwnd);
    }
    ReplyWindowGuard() = delete;
    ReplyWindowGuard(const ReplyWindowGuard&) = delete;
    ReplyWindowGuard& operator=(const ReplyWindowGuard&) = delete;
};

bool SendWindowQuery(HWND everything, HWND reply, ReplyState& state, DWORD copyData, const Bytes& request, ULONGLONG deadline, const std::atomic<bool>* cancel)
{
    if (DoneOrCancelled(deadline, cancel) || request.size() > std::numeric_limits<DWORD>::max())
        return false;
    state.received = false;
    state.bytes.clear();
    COPYDATASTRUCT copy{};
    copy.dwData = copyData;
    copy.cbData = static_cast<DWORD>(request.size());
    copy.lpData = const_cast<std::uint8_t*>(request.data());
    for (;;) {
        if (DoneOrCancelled(deadline, cancel))
            return false;
        const ULONGLONG now = GetTickCount64();
        const DWORD timeoutMs = static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 100));
        DWORD_PTR result = 0;
        SetLastError(0);
        const LRESULT sent = SendMessageTimeoutW(everything, WM_COPYDATA, reinterpret_cast<WPARAM>(reply), reinterpret_cast<LPARAM>(&copy),
                                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, timeoutMs, &result);
        if (sent != 0) {
            if (result == 0)
                return false;
            break;
        }
        const DWORD error = GetLastError();
        if (DoneOrCancelled(deadline, cancel))
            return false;
        if (error != ERROR_TIMEOUT && error != 0)
            return false;
    }
    while (!state.received) {
        if (DoneOrCancelled(deadline, cancel))
            return false;
        const ULONGLONG current = GetTickCount64();
        const DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(deadline - current, 25));
        MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            if (state.received)
                break;
        }
        if (DoneOrCancelled(deadline, cancel))
            return false;
    }
    return true;
}

bool QuerySdk2(const std::wstring& text, size_t maxResults, ULONGLONG deadline, const Target& target, const std::atomic<bool>* cancel, std::vector<Item>& items,
               std::uint64_t& totalMatches)
{
    items.clear();
    totalMatches = 0;
    if (DoneOrCancelled(deadline, cancel) || target.sdk2WindowClass.empty() || !EnsureReplyClass())
        return false;
    const HWND everything = FindWindowW(target.sdk2WindowClass.c_str(), nullptr);
    if (!everything)
        return false;
    ReplyState state;
    const HWND reply = CreateWindowExW(0, kReplyWindowClass, L"", 0, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), &state);
    if (!reply)
        return false;
    ReplyWindowGuard guard(reply);
    ChangeWindowMessageFilterEx(reply, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    const DWORD replyWindow = static_cast<DWORD>(reinterpret_cast<DWORD_PTR>(reply));
    // Everything 1.4.1+ and 1.5: structured Query2 with full paths and an explicit sort.
    state.message = sdk2::kReplyMessage;
    if (SendWindowQuery(everything, reply, state, sdk2::kCopyDataQuery2W, sdk2::BuildQuery2W(text, maxResults, replyWindow, state.message), deadline, cancel) &&
        sdk2::ParseList2W(state.bytes.data(), state.bytes.size(), maxResults, items, &totalMatches))
        return true;
    // Everything 1.4.0: legacy Query format. A fresh reply id ignores any late Query2 answer.
    items.clear();
    totalMatches = 0;
    state.message = 1;
    if (!DoneOrCancelled(deadline, cancel) &&
        SendWindowQuery(everything, reply, state, sdk2::kCopyDataQueryW, sdk2::BuildLegacyQueryW(text, maxResults, replyWindow, state.message), deadline,
                        cancel) &&
        sdk2::ParseLegacyListW(state.bytes.data(), state.bytes.size(), maxResults, items, &totalMatches))
        return true;
    items.clear();
    return false;
}

} // namespace

std::vector<std::wstring> DefaultNamedPipes()
{
    DWORD sessionId = 0;
    const bool haveSession = ProcessIdToSessionId(GetCurrentProcessId(), &sessionId) != FALSE;
    auto namesForInstance = [&](const std::wstring& instance) {
        std::vector<std::wstring> names;
        std::wstring suffix;
        if (!instance.empty())
            suffix = L" (" + EscapeInstanceName(instance) + L")";
        if (haveSession)
            names.push_back(L"\\\\.\\PIPE\\Everything IPC Session " + std::to_wstring(sessionId) + suffix);
        names.push_back(L"\\\\.\\PIPE\\Everything IPC" + suffix);
        return names;
    };
    std::vector<std::wstring> names = namesForInstance(L"");
    std::vector<std::wstring> alpha = namesForInstance(L"1.5a");
    names.insert(names.end(), alpha.begin(), alpha.end());
    return names;
}

bool EndpointPresent(const std::wstring& sdk2WindowClass) { return !sdk2WindowClass.empty() && FindWindowW(sdk2WindowClass.c_str(), nullptr) != nullptr; }

Exchange Query(const std::wstring& text, size_t maxResults, DWORD timeoutMs, const Target& target, const std::atomic<bool>* cancel)
{
    Exchange exchange;
    if (text.empty() || maxResults == 0 || Cancelled(cancel))
        return exchange;
    const ULONGLONG started = GetTickCount64();
    const DWORD totalMs = std::max<DWORD>(timeoutMs, 1);
    const ULONGLONG deadline = started + totalMs;
    // A connected but wedged SDK 3 server must not consume the whole budget:
    // keep the last third for the SDK 2 transport that Everything 1.4/1.5 also answer.
    const DWORD sdk2Reserve = std::max<DWORD>(1, totalMs / 3 + (totalMs % 3 != 0 ? 1 : 0));
    const ULONGLONG sdk3Deadline = started + (sdk2Reserve < totalMs ? totalMs - sdk2Reserve : totalMs);
    std::vector<Item> items;
    std::uint64_t totalMatches = 0;
    if (!Cancelled(cancel) && QuerySdk3(text, maxResults, sdk3Deadline, target, cancel, items, totalMatches)) {
        exchange.ok = true;
        exchange.namedPipe = true;
        exchange.items = std::move(items);
        exchange.totalMatches = totalMatches;
        return exchange;
    }
    if (!DoneOrCancelled(deadline, cancel) && QuerySdk2(text, maxResults, deadline, target, cancel, items, totalMatches)) {
        exchange.ok = true;
        exchange.namedPipe = false;
        exchange.items = std::move(items);
        exchange.totalMatches = totalMatches;
    }
    return exchange;
}

} // namespace atrium::everything::ipc
