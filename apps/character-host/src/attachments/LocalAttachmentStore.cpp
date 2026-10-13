#include "attachments/LocalAttachmentStore.h"
#include "memo/LocalCreationStorage.h"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>

namespace
{
struct Handle final
{
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
struct ImportLock final
{
    Handle handle; bool owns = false;
    explicit ImportLock(const std::filesystem::path& root)
        : handle([&]()
        {
            auto name = root.wstring();
            std::transform(name.begin(), name.end(), name.begin(), std::towupper);
            const auto hash = LocalCreationStorage::Hash([&](const auto& feed)
                { feed(name.data(), name.size() * sizeof(wchar_t)); });
            return CreateMutexW(nullptr, FALSE, (L"Local\\AIFriendsNext.Attachments." + hash).c_str());
        }())
    {
        if (!handle.value) throw std::wstring(L"附件库锁无法建立，请稍后重试。");
        const auto wait = WaitForSingleObject(handle.value, 5000);
        owns = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
        if (!owns) throw std::wstring(L"附件库正在保存，请稍后重试。");
    }
    ~ImportLock() { if (owns) ReleaseMutex(handle.value); }
};

void SafePath(const std::filesystem::path& path)
{
    auto current = path.root_path();
    for (const auto& part : path.relative_path())
    {
        current /= part;
        const auto attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) continue;
            throw std::wstring(L"附件目录不可访问，未读取或覆盖原文件。");
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
            throw std::wstring(L"附件库不能经过重定向或链接目录，原文件保持。");
    }
}

std::string HashFile(const std::filesystem::path& path, std::uint64_t expected)
{
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) throw std::wstring(L"附件副本缺失；条目和原关联仍保留。");
    if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::wstring(L"附件副本不是普通文件，未打开。");
    Handle input(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (input.value == INVALID_HANDLE_VALUE) throw std::wstring(L"附件副本无法读取，可能正被其他程序占用。");
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(input.value, &size) || size.QuadPart < 0 || static_cast<std::uint64_t>(size.QuadPart) != expected)
        throw std::wstring(L"附件副本大小与记录不符，未打开或覆盖。");
    std::array<unsigned char, 65536> buffer{}; std::uint64_t total = 0;
    const auto hash = LocalCreationStorage::Hash([&](const auto& feed)
    {
        DWORD read = 0;
        do
        {
            if (!ReadFile(input.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
                throw std::wstring(L"附件副本读取失败，未打开。");
            total += read;
            if (total > expected) throw std::wstring(L"附件副本在读取时变化，未打开。");
            if (read) feed(buffer.data(), read);
        } while (read);
    });
    if (total != expected) throw std::wstring(L"附件副本在读取时变化，未打开。");
    return MemoryJson::WideToUtf8(hash);
}

struct ContentProbe final
{
    std::string first, tail;
    bool macro = false, word = false, sheet = false, slides = false, rtfObject = false;
    void Feed(const unsigned char* data, std::size_t length)
    {
        if (first.size() < 64) first.append(reinterpret_cast<const char*>(data), std::min(length, 64 - first.size()));
        std::string scan = tail;
        scan.append(reinterpret_cast<const char*>(data), length);
        for (auto& ch : scan) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 'a' - 'A');
        const auto contains = [&](const char* text) { return scan.find(text) != std::string::npos; };
        macro = macro || contains("vbaproject.bin") || contains("vbadata.xml") || contains("macrosheet") || contains("activex/");
        word = word || contains("word/document.xml"); sheet = sheet || contains("xl/workbook.xml");
        slides = slides || contains("ppt/presentation.xml");
        rtfObject = rtfObject || contains("\\object") || contains("\\objdata");
        tail = scan.substr(scan.size() > 96 ? scan.size() - 96 : 0);
    }
    bool Matches(std::wstring_view extension) const
    {
        const auto starts = [&](std::string_view magic) { return first.starts_with(magic); };
        const auto at = [&](std::size_t offset, std::string_view magic)
        { return first.size() >= offset + magic.size() && std::string_view(first).substr(offset, magic.size()) == magic; };
        if (starts("MZ")) return false;
        if (extension == L".png") return starts(std::string_view("\x89PNG\r\n\x1a\n",8));
        if (extension == L".jpg" || extension == L".jpeg") return starts(std::string_view("\xff\xd8\xff",3));
        if (extension == L".gif") return starts("GIF87a") || starts("GIF89a");
        if (extension == L".bmp") return starts("BM");
        if (extension == L".tif" || extension == L".tiff") return starts(std::string_view("II\x2a\0",4)) || starts(std::string_view("MM\0\x2a",4));
        if (extension == L".webp") return starts("RIFF") && at(8,"WEBP");
        if (extension == L".pdf") return starts("%PDF-");
        if (extension == L".rtf") return starts("{\\rtf") && !rtfObject;
        if (extension == L".docx" || extension == L".xlsx" || extension == L".pptx")
            return starts(std::string_view("PK\x03\x04",4)) && !macro
                && (extension == L".docx" ? word : extension == L".xlsx" ? sheet : slides);
        if (extension == L".wav") return starts("RIFF") && at(8,"WAVE");
        if (extension == L".avi") return starts("RIFF") && at(8,"AVI ");
        if (extension == L".mp3") return starts("ID3") || (first.size() > 2 && static_cast<unsigned char>(first[0]) == 255
            && (static_cast<unsigned char>(first[1]) & 224) == 224);
        if (extension == L".aac") return first.size() > 2 && static_cast<unsigned char>(first[0]) == 255
            && (static_cast<unsigned char>(first[1]) & 246) == 240;
        if (extension == L".m4a" || extension == L".mp4" || extension == L".mov") return at(4,"ftyp");
        if (extension == L".flac") return starts("fLaC");
        if (extension == L".ogg") return starts("OggS");
        if (extension == L".wma" || extension == L".wmv") return starts(std::string_view("\x30\x26\xb2\x75\x8e\x66\xcf\x11",8));
        if (extension == L".mkv" || extension == L".webm") return starts(std::string_view("\x1a\x45\xdf\xa3",4));
        return extension == L".txt" || extension == L".md" || extension == L".csv";
    }
};
}

void LocalAttachmentStore::Initialize(const std::filesystem::path& root) noexcept
{
    try
    {
        if (root.empty()) throw std::wstring(L"附件库路径未配置。");
        root_ = std::filesystem::absolute(root).lexically_normal(); SafePath(root_);
        static_cast<void>(ReadLibrary()); initialized_ = true; error_.clear();
    }
    catch (const std::wstring& message) { error_ = message; initialized_ = false; }
    catch (...) { error_ = L"附件库格式不支持或读取失败，原文件保持。"; initialized_ = false; }
}

std::vector<LocalAttachment> LocalAttachmentStore::ReadLibrary(std::string* baseline, bool* exists)
{
    SafePath(root_); SafePath(root_ / L"index.json");
    const auto snapshot = LocalCreationStorage::Read(root_ / L"index.json");
    if (baseline) *baseline = snapshot.bytes;
    if (exists) *exists = snapshot.exists;
    if (!snapshot.exists) return {};
    const auto root = MemoryJson::Parse(snapshot.bytes); const auto* version = root.FindMember("version");
    const auto* items = root.FindMember("items");
    if (!root.HasExactlyMembers({"version","items"}) || !version
        || version->type != MemoryJson::ValueType::Integer || version->integerValue != 1 || !items)
        throw std::runtime_error("Unsupported local attachment index");
    return ParseLocalAttachments(*items, MaximumLocalAttachmentLibraryItems);
}

std::vector<LocalAttachment> LocalAttachmentStore::Library() noexcept
{
    try { if (!initialized_) throw std::wstring(L"附件库尚未就绪。"); auto values = ReadLibrary(); error_.clear(); return values; }
    catch (const std::wstring& message) { error_ = message; }
    catch (...) { error_ = L"附件库读取失败或格式不支持，原文件保持。"; }
    return {};
}

bool LocalAttachmentStore::Import(const std::filesystem::path& selected, LocalAttachment& result, bool& reused) noexcept
{
    std::filesystem::path temporary; bool ownsTemporary = false;
    try
    {
        if (!initialized_) throw std::wstring(error_.empty() ? L"附件库尚未就绪。" : error_);
        ImportLock lock(root_); std::string baseline; bool baselineExists = false;
        auto library = ReadLibrary(&baseline, &baselineExists);
        LocalAttachment candidate; candidate.name = selected.filename().wstring(); candidate.extension = selected.extension().wstring();
        std::transform(candidate.extension.begin(), candidate.extension.end(), candidate.extension.begin(), std::towlower);
        std::uint64_t limit = 0;
        if (!LocalAttachmentFormat(candidate.extension, candidate.kind, limit))
            throw std::wstring(L"此格式不支持。可选择图片、PDF/文本或无宏Office文档、音频/视频；不接收可执行文件、旧式或含宏Office文件。");
        const auto attributes = GetFileAttributesW(selected.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) throw std::wstring(L"选择的文件不存在或不可访问。");
        if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::wstring(L"请选择普通文件；目录和链接不能作为附件。");
        Handle source(CreateFileW(selected.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (source.value == INVALID_HANDLE_VALUE) throw std::wstring(L"文件正在使用或无法读取，请关闭编辑它的程序后重试。");
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(source.value,&size) || size.QuadPart <= 0) throw std::wstring(L"空文件或大小无法读取，未添加。");
        candidate.bytes = static_cast<std::uint64_t>(size.QuadPart);
        if (candidate.bytes > limit) throw std::wstring(L"文件超过此类型上限：图片/文档20 MiB，音频100 MiB，视频256 MiB。");
        candidate.sha256.assign(64,'0');
        if (!ValidLocalAttachment(candidate)) throw std::wstring(L"文件名或附件信息不支持，未添加。");
        SafePath(root_ / L"objects"); std::filesystem::create_directories(root_ / L"objects"); SafePath(root_ / L"objects");
        std::uint64_t occupied = 0;
        for (const auto& entry : std::filesystem::directory_iterator(root_ / L"objects"))
        {
            SafePath(entry.path());
            if (!entry.is_regular_file()) throw std::wstring(L"附件库含非普通文件，停止导入并保留原件。");
            const auto bytes = entry.file_size();
            // Saturate usage before checking the candidate: a full library must
            // still permit re-associating an existing verified blob.
            if (bytes > MaximumLocalAttachmentLibraryBytes - occupied)
                occupied = MaximumLocalAttachmentLibraryBytes;
            else occupied += bytes;
        }
        // Hash before allocating a second copy, so duplicates remain usable at the quota.
        std::array<unsigned char,65536> buffer{}; std::uint64_t total = 0; ContentProbe probe;
        const auto hash = LocalCreationStorage::Hash([&](const auto& feed)
        {
            DWORD read = 0;
            do
            {
                if (!ReadFile(source.value,buffer.data(),static_cast<DWORD>(buffer.size()),&read,nullptr)) throw std::wstring(L"文件读取失败，未添加。");
                total += read; if (total > candidate.bytes) throw std::wstring(L"文件在读取时变化，未添加。");
                if (read) { probe.Feed(buffer.data(),read); feed(buffer.data(),read); }
            } while (read);
        });
        if (total != candidate.bytes || !probe.Matches(candidate.extension))
            throw std::wstring(L"文件内容与格式不匹配，或文档包含宏/活动对象，未添加。");
        candidate.sha256 = MemoryJson::WideToUtf8(hash);
        const auto path = root_ / L"objects" / LocalAttachmentKey(candidate); SafePath(path);
        const bool exists = std::filesystem::exists(path);
        if (exists)
        {
            if (HashFile(path,candidate.bytes) != candidate.sha256) throw std::wstring(L"已存附件副本校验不符，未覆盖或打开。");
        }
        else
        {
            if (candidate.bytes > MaximumLocalAttachmentLibraryBytes - occupied)
                throw std::wstring(L"添加后附件库会超过1 GiB；未复制，本轮不永久清理副本。");
            ULARGE_INTEGER free{};
            if (!GetDiskFreeSpaceExW((root_ / L"objects").c_str(),&free,nullptr,nullptr)
                || free.QuadPart < candidate.bytes + LocalAttachmentFreeSpaceReserve)
                throw std::wstring(L"磁盘可用空间不足；需保留32 MiB余量，原文件和关联保持。");
            GUID guid{}; wchar_t id[40]{};
            if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,id,40)) throw std::runtime_error("Attachment copy ID unavailable");
            temporary = root_ / L"objects" / (std::wstring(id) + L".part");
            Handle output(CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            if (output.value == INVALID_HANDLE_VALUE) throw std::wstring(L"附件副本无法创建，原文件保持。");
            ownsTemporary = true; LARGE_INTEGER start{};
            if (!SetFilePointerEx(source.value,start,nullptr,FILE_BEGIN)) throw std::runtime_error("Attachment rewind failed");
            total = 0; DWORD read = 0;
            do
            {
                if (!ReadFile(source.value,buffer.data(),static_cast<DWORD>(buffer.size()),&read,nullptr)) throw std::runtime_error("Attachment copy read failed");
                DWORD written = 0;
                if (read && (!WriteFile(output.value,buffer.data(),read,&written,nullptr) || written != read)) throw std::runtime_error("Attachment copy write failed");
                total += read;
            } while (read && total <= candidate.bytes);
            if (total != candidate.bytes || !FlushFileBuffers(output.value)) throw std::runtime_error("Attachment copy incomplete");
            CloseHandle(output.value); output.value = INVALID_HANDLE_VALUE;
            if (HashFile(temporary,candidate.bytes) != candidate.sha256) throw std::wstring(L"复制期间文件内容变化，未关联，原文件保持。");
            if (!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("Attachment copy publish failed");
            ownsTemporary = false;
        }
        const auto recorded = std::find_if(library.begin(),library.end(),[&](const auto& value)
            { return value.sha256 == candidate.sha256 && value.extension == candidate.extension; });
        if (recorded == library.end())
        {
            if (library.size() >= MaximumLocalAttachmentLibraryItems) throw std::wstring(L"附件库索引已满，副本保留但未建立关联。");
            library.push_back(candidate); std::string document = "{\"version\":1,\"items\":";
            AppendLocalAttachments(document,library,MaximumLocalAttachmentLibraryItems); document += "}\n";
            if (LocalCreationStorage::Save(root_/L"index.json",std::move(document),baseline,baselineExists,nullptr) != LocalStoreSaveOutcome::Saved)
                throw std::wstring(L"附件索引保存失败或被别处修改；副本保留，未改变当前条目关联。");
        }
        result = std::move(candidate); reused = exists; error_.clear(); return true;
    }
    catch (const std::wstring& message) { error_ = message; }
    catch (...) { error_ = L"附件复制或原子保存失败，原文件与当前关联保持；可重试。"; }
    if (ownsTemporary) DeleteFileW(temporary.c_str()); // Only this failed import's unpublished temporary.
    return false;
}

bool LocalAttachmentStore::Resolve(const LocalAttachment& reference, std::filesystem::path& verifiedPath) noexcept
{
    try
    {
        if (!initialized_) throw std::wstring(L"附件库尚未就绪。");
        if (!ValidLocalAttachment(reference)) throw std::wstring(L"附件信息不支持，未打开。");
        const auto library = ReadLibrary();
        const auto known = std::find_if(library.begin(),library.end(),[&](const auto& value)
            { return value.sha256 == reference.sha256 && value.extension == reference.extension && value.bytes == reference.bytes; });
        if (known == library.end()) throw std::wstring(L"附件库记录缺失，原关联保留，未打开未知文件。");
        auto path = root_ / L"objects" / LocalAttachmentKey(reference); SafePath(path);
        if (HashFile(path,reference.bytes) != reference.sha256) throw std::wstring(L"附件副本内容校验不符，未打开。");
        verifiedPath.swap(path); error_.clear(); return true;
    }
    catch (const std::wstring& message) { error_ = message; }
    catch (...) { error_ = L"附件库不可读取或格式不支持，原关联保持。"; }
    return false;
}
