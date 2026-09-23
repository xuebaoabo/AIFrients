#include "renderer/DesktopMediaAudioClock.h"

#include <Windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfmediaengine.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
using Microsoft::WRL::ComPtr;
using AudioClock = DesktopMediaAudioClock;
using State = AudioClock::State;
using SteadyClock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void Check(HRESULT result, const char* operation)
{
    if (SUCCEEDED(result)) return;
    std::ostringstream message;
    message << operation << " failed (HRESULT 0x" << std::hex << std::uppercase
            << static_cast<unsigned long>(result) << ").";
    throw std::runtime_error(message.str());
}

struct MediaApartment final
{
    MediaApartment()
    {
        Check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "Initialize media audio MTA");
        const HRESULT result = MFStartup(MF_VERSION, MFSTARTUP_FULL);
        if (FAILED(result)) { CoUninitialize(); Check(result, "Initialize media audio foundation"); }
    }
    ~MediaApartment() { MFShutdown(); CoUninitialize(); }
};

struct FileHandle final
{
    HANDLE value = INVALID_HANDLE_VALUE;
    ~FileHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

std::filesystem::path LocalMediaPath(const std::filesystem::path& input)
{
    const auto& text = input.native();
    if (text.empty() || text.find(L'\0') != std::wstring::npos || text.find(L"://") != std::wstring::npos
        || text.starts_with(L"\\\\") || text.starts_with(L"//") || text.starts_with(L"\\??\\"))
        throw std::runtime_error("Media audio requires a local file path, not a URL or network share.");
    auto path = std::filesystem::absolute(input).lexically_normal();
    if (GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
        throw std::runtime_error("Media audio cannot read a mapped network drive.");
    FileHandle handle{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (handle.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Local media audio file could not be opened.");
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        throw std::runtime_error("Media audio source must be a regular local file.");
    const DWORD required = GetFinalPathNameByHandleW(handle.value, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!required) throw std::runtime_error("Cannot verify the final local media audio path.");
    std::wstring finalPath(required, L'\0');
    const DWORD written = GetFinalPathNameByHandleW(handle.value, finalPath.data(), required,
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!written || written >= required) throw std::runtime_error("Cannot resolve the local media audio path.");
    finalPath.resize(written);
    if (finalPath.starts_with(L"\\\\?\\UNC\\"))
        throw std::runtime_error("Media audio cannot follow a link to a network share.");
    if (finalPath.starts_with(L"\\\\?\\")) finalPath.erase(0, 4);
    path = std::filesystem::path(finalPath);
    if (GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
        throw std::runtime_error("Media audio cannot resolve to a mapped network drive.");
    return path;
}

std::wstring FileUrl(const std::filesystem::path& path)
{
    const auto wide = path.generic_wstring();
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (!length) throw std::runtime_error("Cannot encode the local media audio path.");
    std::string utf8(static_cast<std::size_t>(length), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()),
        utf8.data(), length, nullptr, nullptr)) throw std::runtime_error("Cannot encode the local media audio path.");
    std::wstring url = L"file:///";
    constexpr wchar_t Hex[] = L"0123456789ABCDEF";
    for (const unsigned char value : utf8)
    {
        if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z')
            || (value >= '0' && value <= '9') || value == '/' || value == ':'
            || value == '-' || value == '_' || value == '.' || value == '~')
            url.push_back(static_cast<wchar_t>(value));
        else { url.push_back(L'%'); url.push_back(Hex[value >> 4]); url.push_back(Hex[value & 15]); }
    }
    return url;
}

struct Bstr final
{
    explicit Bstr(const std::wstring& text) : value(SysAllocStringLen(text.data(), static_cast<UINT>(text.size())))
    {
        if (!value) throw std::bad_alloc();
    }
    ~Bstr() { SysFreeString(value); }
    BSTR value = nullptr;
};

constexpr unsigned ErrorEvent = 1, ReadyEvent = 2, EndEvent = 4;
struct SharedState final
{
    std::mutex mutex;
    std::condition_variable wake;
    bool closing = false;
    bool hasSource = false;
    bool wantsPlay = false;
    bool audioEnabled = false;
    float volume = 0.0f;
    std::uint64_t serial = 0;
    std::uint64_t revision = 0;
    std::filesystem::path path;
    AudioClock::Snapshot snapshot;
    unsigned events = 0;
    DWORD errorCode = 0;
    HRESULT errorResult = S_OK;
};

// This callback owns no engine or player. Media Foundation may call it from
// its own threads; it only queues flags. No engine method runs while locked.
void NotifyEvent(const std::weak_ptr<SharedState>& weak, std::uint64_t serial,
    DWORD event, DWORD_PTR parameter1, DWORD parameter2) noexcept
{
    // We do not request WAITFORSTABLE_STATE, but acknowledge it defensively,
    // including after cancellation, without queuing a handle that may expire.
    if (event == MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE)
    {
        if (parameter1) SetEvent(reinterpret_cast<HANDLE>(parameter1));
        return;
    }
    try
    {
        const auto shared = weak.lock();
        if (!shared) return;
        {
            std::lock_guard lock(shared->mutex);
            if (shared->closing || shared->serial != serial) return;
            if (event == MF_MEDIA_ENGINE_EVENT_ERROR || event == MF_MEDIA_ENGINE_EVENT_RESOURCELOST
                || event == MF_MEDIA_ENGINE_EVENT_STREAMRENDERINGERROR)
            {
                shared->events |= ErrorEvent;
                shared->errorCode = static_cast<DWORD>(parameter1);
                shared->errorResult = static_cast<HRESULT>(parameter2);
            }
            else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH)
                shared->events |= ReadyEvent;
            else if (event == MF_MEDIA_ENGINE_EVENT_ENDED) shared->events |= EndEvent;
            else return;
        }
        shared->wake.notify_one();
    }
    catch (...) { /* Never unwind through the system's COM callback. */ }
}

class EngineNotify final : public IMFMediaEngineNotify
{
public:
    EngineNotify(std::weak_ptr<SharedState> state, std::uint64_t serial) : state_(std::move(state)), serial_(serial) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IMFMediaEngineNotify)) return E_NOINTERFACE;
        *object = static_cast<IMFMediaEngineNotify*>(this);
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR parameter1, DWORD parameter2) override
    {
        NotifyEvent(state_, serial_, event, parameter1, parameter2);
        return S_OK;
    }
private:
    std::atomic<ULONG> references_{1};
    std::weak_ptr<SharedState> state_;
    std::uint64_t serial_;
};

struct EngineLease final
{
    ComPtr<IMFMediaEngine> engine;
    ComPtr<EngineNotify> notify;
    ComPtr<IMFByteStream> stream;
    void Reset() noexcept
    {
        if (engine)
        {
            engine->SetMuted(TRUE);
            engine->SetVolume(0.0);
            engine->Pause();
            engine->Shutdown();
        }
        engine.Reset(); notify.Reset(); stream.Reset();
    }
    ~EngineLease() { Reset(); }
};

std::string MediaError(IMFMediaEngine& engine, DWORD eventCode, HRESULT eventResult)
{
    ComPtr<IMFMediaError> error;
    if (SUCCEEDED(engine.GetError(&error)) && error)
    {
        eventCode = error->GetErrorCode();
        eventResult = error->GetExtendedErrorCode();
    }
    std::ostringstream text;
    text << "Media audio engine error " << eventCode << " (HRESULT 0x" << std::hex << std::uppercase
         << static_cast<unsigned long>(eventResult) << ").";
    return text.str();
}
}

struct DesktopMediaAudioClock::Impl final
{
    std::shared_ptr<SharedState> shared = std::make_shared<SharedState>();
    std::thread worker;
    Impl() : worker([state = shared] { Run(state); }) {}
    ~Impl()
    {
        { std::lock_guard lock(shared->mutex); shared->closing = true; ++shared->serial; }
        shared->wake.notify_one();
        worker.join();
    }

    static void Run(const std::shared_ptr<SharedState>& shared) noexcept
    {
        std::unique_ptr<MediaApartment> apartment;
        EngineLease media;
        std::uint64_t serial = 0, revision = 0;
        bool ready = false, started = false, playApplied = false, ended = false;
        bool optionsApplied = false, enabled = false;
        float volume = 0;
        SteadyClock::time_point loadStarted{};
        SteadyClock::time_point lastProgress{};
        double progressPosition = 0;
        for (;;)
        {
            std::filesystem::path path;
            std::uint64_t request = 0, generation = 0;
            bool hasSource = false, wantsPlay = false, requestedEnabled = false;
            float requestedVolume = 0;
            unsigned events = 0;
            DWORD errorCode = 0; HRESULT errorResult = S_OK;
            {
                std::unique_lock lock(shared->mutex);
                const auto changed = [&] { return shared->closing || shared->serial != serial
                    || shared->revision != revision || shared->events != 0; };
                if (media.engine && (!ready || (playApplied && !ended)))
                    shared->wake.wait_for(lock, 10ms, changed);
                else shared->wake.wait(lock, changed);
                if (shared->closing) break;
                request = shared->serial; revision = shared->revision; path = shared->path;
                generation = shared->snapshot.generation; hasSource = shared->hasSource;
                wantsPlay = shared->wantsPlay; requestedEnabled = shared->audioEnabled; requestedVolume = shared->volume;
                events = std::exchange(shared->events, 0U);
                errorCode = shared->errorCode; errorResult = shared->errorResult;
            }
            try
            {
                if (request != serial)
                {
                    media.Reset(); // No SharedState mutex is held across Shutdown.
                    serial = request; ready = started = playApplied = ended = optionsApplied = false;
                    progressPosition = 0; lastProgress = {};
                    if (!hasSource) continue;
                    const auto local = LocalMediaPath(path);
                    if (!apartment) apartment = std::make_unique<MediaApartment>();
                    ComPtr<IMFAttributes> attributes;
                    Check(MFCreateAttributes(&attributes, 1), "Create media audio attributes");
                    media.notify.Attach(new EngineNotify(shared, serial));
                    Check(attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, media.notify.Get()), "Set media audio callback");
                    ComPtr<IMFMediaEngineClassFactory> factory;
                    Check(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                        IID_PPV_ARGS(&factory)), "Create media audio factory");
                    Check(factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attributes.Get(), &media.engine),
                        "Create audio-only media engine");
                    Check(media.engine->SetMuted(TRUE), "Mute media audio before loading");
                    Check(media.engine->SetVolume(0.0), "Set safe initial media audio volume");
                    Check(media.engine->SetAutoPlay(FALSE), "Disable media audio autoplay");
                    Check(media.engine->SetLoop(FALSE), "Disable implicit media audio looping");
                    Check(media.engine->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC), "Preload local media audio");
                    // Open the verified Unicode filesystem path directly. Passing an
                    // escaped file URL to SetSource can reinterpret '%' or '#' in
                    // a legitimate Windows filename and fail to find the file.
                    Check(MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST,
                        MF_FILEFLAGS_NONE, local.c_str(), &media.stream), "Open local media audio byte stream");
                    ComPtr<IMFMediaEngineEx> extended;
                    Check(media.engine.As(&extended), "Query media byte stream support");
                    const Bstr url(FileUrl(local));
                    Check(extended->SetSourceFromByteStream(media.stream.Get(), url.value),
                        "Set local media audio byte stream");
                    // SetSourceFromByteStream starts loading this stream. Calling
                    // Load again would discard it and resolve the URL instead.
                    loadStarted = SteadyClock::now();
                    events = 0; // Events from this engine will be collected on the next pass.
                }
                if (!media.engine) continue;
                if (events & ErrorEvent) throw std::runtime_error(MediaError(*media.engine.Get(), errorCode, errorResult));
                const auto readyState = media.engine->GetReadyState();
                const bool metadata = readyState >= MF_MEDIA_ENGINE_READY_HAVE_METADATA;
                const bool hasAudio = metadata && media.engine->HasAudio();
                ready = ready || (events & ReadyEvent) || readyState >= MF_MEDIA_ENGINE_READY_HAVE_FUTURE_DATA
                    || (metadata && !hasAudio);
                if (!ready && SteadyClock::now() - loadStarted > 20s)
                    throw std::runtime_error("Local media audio did not become ready within 20 seconds.");
                if (ready && hasAudio)
                {
                    const double duration = media.engine->GetDuration();
                    if (!std::isfinite(duration) || duration <= 0)
                        throw std::runtime_error("Local media audio must have a finite positive duration.");
                }
                if (!optionsApplied || enabled != requestedEnabled || volume != requestedVolume)
                {
                    Check(media.engine->SetMuted(TRUE), "Mute while applying media audio options");
                    Check(media.engine->SetVolume(requestedEnabled ? requestedVolume : 0.0), "Set media audio volume");
                    Check(media.engine->SetMuted(!requestedEnabled || requestedVolume <= 0), "Set media audio mute");
                    enabled = requestedEnabled; volume = requestedVolume; optionsApplied = true;
                }
                ended = ended || (events & EndEvent) || media.engine->IsEnded();
                if (ready && hasAudio && !ended && wantsPlay != playApplied)
                {
                    Check(wantsPlay ? media.engine->Play() : media.engine->Pause(),
                        wantsPlay ? "Play local media audio" : "Pause local media audio");
                    playApplied = wantsPlay;
                    started = started || wantsPlay;
                    lastProgress = SteadyClock::now();
                }
                const double observed = media.engine->GetCurrentTime();
                const double position = std::isfinite(observed) && observed >= 0 ? observed : 0;
                if (playApplied && !ended)
                {
                    const auto now = SteadyClock::now();
                    if (position > progressPosition + .001)
                    {
                        progressPosition = position;
                        lastProgress = now;
                    }
                    else if (now - lastProgress > 10s)
                        throw std::runtime_error("Local media audio clock stopped advancing before completion.");
                }
                AudioClock::Snapshot snapshot;
                snapshot.generation = generation; snapshot.positionSeconds = position;
                snapshot.hasAudio = hasAudio; snapshot.ended = ended;
                snapshot.state = ended ? State::Ended : !ready ? State::Loading
                    : playApplied && hasAudio ? State::Playing : started ? State::Paused : State::Ready;
                {
                    std::lock_guard lock(shared->mutex);
                    if (!shared->closing && shared->serial == serial)
                    {
                        snapshot.positionSeconds = std::max(snapshot.positionSeconds, shared->snapshot.positionSeconds);
                        shared->snapshot = std::move(snapshot);
                    }
                }
            }
            catch (const std::exception& failure)
            {
                media.Reset();
                const std::string text = failure.what();
                std::lock_guard lock(shared->mutex);
                if (!shared->closing && shared->serial == serial)
                {
                    shared->snapshot.state = State::Failed;
                    shared->snapshot.ended = false;
                    shared->snapshot.error.assign(text.begin(), text.end());
                    shared->wantsPlay = false;
                }
            }
            catch (...)
            {
                media.Reset();
                std::lock_guard lock(shared->mutex);
                if (!shared->closing && shared->serial == serial)
                {
                    shared->snapshot.state = State::Failed;
                    shared->snapshot.error = L"Unknown media audio failure.";
                    shared->wantsPlay = false;
                }
            }
        }
        media.Reset();
        apartment.reset();
    }
};

DesktopMediaAudioClock::DesktopMediaAudioClock() : impl_(std::make_unique<Impl>()) {}
DesktopMediaAudioClock::~DesktopMediaAudioClock() = default;

void DesktopMediaAudioClock::Load(const std::filesystem::path& path, std::uint64_t generation)
{
    const auto shared = impl_->shared;
    {
        std::lock_guard lock(shared->mutex);
        shared->path = path; ++shared->serial; ++shared->revision;
        shared->hasSource = true; shared->wantsPlay = false; shared->events = 0;
        shared->errorCode = 0; shared->errorResult = S_OK;
        shared->snapshot = {}; shared->snapshot.generation = generation; shared->snapshot.state = State::Loading;
    }
    shared->wake.notify_one();
}

void DesktopMediaAudioClock::Play()
{
    const auto shared = impl_->shared;
    {
        std::lock_guard lock(shared->mutex);
        if (!shared->hasSource || shared->wantsPlay || shared->snapshot.state == State::Ended
            || shared->snapshot.state == State::Failed) return;
        shared->wantsPlay = true; ++shared->revision;
    }
    shared->wake.notify_one();
}

void DesktopMediaAudioClock::Pause()
{
    const auto shared = impl_->shared;
    {
        std::lock_guard lock(shared->mutex);
        if (!shared->wantsPlay) return;
        shared->wantsPlay = false; ++shared->revision;
    }
    shared->wake.notify_one();
}

void DesktopMediaAudioClock::Stop()
{
    const auto shared = impl_->shared;
    {
        std::lock_guard lock(shared->mutex);
        ++shared->serial; ++shared->revision; shared->hasSource = false; shared->wantsPlay = false;
        shared->events = 0; shared->path.clear(); shared->snapshot = {};
    }
    shared->wake.notify_one();
}

void DesktopMediaAudioClock::SetAudioOptions(bool enabled, float volume)
{
    volume = std::isfinite(volume) ? std::clamp(volume, 0.0f, 1.0f) : 0.0f;
    const auto shared = impl_->shared;
    {
        std::lock_guard lock(shared->mutex);
        if (shared->audioEnabled == enabled && shared->volume == volume) return;
        shared->audioEnabled = enabled; shared->volume = volume; ++shared->revision;
    }
    shared->wake.notify_one();
}

DesktopMediaAudioClock::Snapshot DesktopMediaAudioClock::Sample() const
{
    std::lock_guard lock(impl_->shared->mutex);
    return impl_->shared->snapshot;
}

DesktopMediaAudioClock::Notification DesktopMediaAudioClock::CaptureNotificationForTests() const
{
    const auto shared = impl_->shared;
    std::lock_guard lock(shared->mutex);
    return [weak = std::weak_ptr<SharedState>(shared), serial = shared->serial]
        (std::uint32_t event, std::uintptr_t parameter1, std::uint32_t parameter2)
    { NotifyEvent(weak, serial, event, parameter1, parameter2); };
}
