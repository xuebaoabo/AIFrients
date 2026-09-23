#include "renderer/DesktopVideoPlayer.h"
#include "renderer/DesktopMediaAudioClock.h"

#include <Windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iomanip>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
using Microsoft::WRL::ComPtr;
using Player = DesktopVideoPlayer;
using Microseconds = std::chrono::microseconds;
// Renderers may consume frames from two alternating decoders. An epoch must
// identify the load globally, not just within one player instance.
std::atomic<std::uint64_t> NextVideoGeneration{1};
std::uint64_t NewGeneration() noexcept { return NextVideoGeneration.fetch_add(1, std::memory_order_relaxed); }

void Check(HRESULT result, const char* stage)
{
    if (FAILED(result))
    {
        std::ostringstream message;
        message << stage << " failed (HRESULT 0x" << std::hex << std::uppercase
                << static_cast<unsigned long>(result) << ").";
        throw std::runtime_error(message.str());
    }
}

struct MediaApartment final
{
    MediaApartment()
    {
        Check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "Initialize video COM apartment");
        const HRESULT result = MFStartup(MF_VERSION, MFSTARTUP_FULL);
        if (FAILED(result))
        {
            CoUninitialize();
            Check(result, "Initialize Media Foundation");
        }
    }
    ~MediaApartment() { MFShutdown(); CoUninitialize(); }
};

struct VideoFormat final
{
    UINT32 width = 0;
    UINT32 height = 0;
    LONG stride = 0;
    Microseconds duration{41667};
};

VideoFormat ReadFormat(IMFSourceReader& reader)
{
    ComPtr<IMFMediaType> type;
    Check(reader.GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &type), "Read decoded video format");
    GUID subtype{};
    Check(type->GetGUID(MF_MT_SUBTYPE, &subtype), "Read decoded video subtype");
    if (subtype != MFVideoFormat_RGB32) throw std::runtime_error("Video decoder did not provide RGB32.");
    VideoFormat format;
    Check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &format.width, &format.height), "Read video dimensions");
    if (format.width == 0 || format.height == 0 || format.width > 3840 || format.height > 2160)
        throw std::runtime_error("Video dimensions must be nonzero and no larger than 3840 x 2160.");
    UINT32 rawStride = 0;
    if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride)))
        format.stride = static_cast<LONG>(rawStride);
    else
        Check(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, format.width, &format.stride),
            "Read decoded video stride");
    UINT32 numerator = 0, denominator = 0;
    if (SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator))
        && numerator > 0 && denominator > 0)
        format.duration = Microseconds(std::max<std::int64_t>(1,
            1000000LL * denominator / numerator));
    return format;
}

std::shared_ptr<Player::Frame> CopyFrame(IMFSample& sample, const VideoFormat& format,
    std::uint64_t generation, std::uint64_t index, LONGLONG timestamp, LONGLONG firstTimestamp)
{
    auto frame = std::make_shared<Player::Frame>();
    frame->generation = generation;
    frame->index = index;
    frame->width = format.width;
    frame->height = format.height;
    frame->stride = format.width * 4;
    frame->timestamp = Microseconds(std::max<LONGLONG>(0, timestamp - firstTimestamp) / 10);
    LONGLONG duration = 0;
    frame->duration = SUCCEEDED(sample.GetSampleDuration(&duration)) && duration > 0
        ? Microseconds(std::max<LONGLONG>(1, duration / 10)) : format.duration;
    frame->bgra.resize(static_cast<std::size_t>(frame->stride) * frame->height);
    ComPtr<IMFMediaBuffer> buffer;
    Check(sample.ConvertToContiguousBuffer(&buffer), "Read decoded video buffer");
    ComPtr<IMF2DBuffer> twoDimensional;
    BYTE* scanline = nullptr;
    LONG stride = format.stride;
    bool locked2D = false;
    if (SUCCEEDED(buffer.As(&twoDimensional)))
    {
        Check(twoDimensional->Lock2D(&scanline, &stride), "Lock decoded 2D video buffer");
        locked2D = true;
    }
    else
    {
        DWORD length = 0;
        Check(buffer->Lock(&scanline, nullptr, &length), "Lock decoded video buffer");
        const auto rowBytes = std::abs(static_cast<std::int64_t>(stride));
        if (rowBytes < frame->stride || rowBytes * frame->height > length)
        {
            buffer->Unlock();
            throw std::runtime_error("Decoded video buffer is too small for its stride.");
        }
        if (stride < 0) scanline += rowBytes * (frame->height - 1);
    }
    const auto unlock = [&]
    {
        if (locked2D) twoDimensional->Unlock2D();
        else buffer->Unlock();
    };
    if (std::abs(static_cast<std::int64_t>(stride)) < frame->stride)
    {
        unlock();
        throw std::runtime_error("Decoded video stride is smaller than one pixel row.");
    }
    for (UINT32 row = 0; row < frame->height; ++row)
    {
        auto* destination = frame->bgra.data() + static_cast<std::size_t>(row) * frame->stride;
        std::memcpy(destination, scanline + static_cast<std::ptrdiff_t>(row) * stride, frame->stride);
        for (UINT32 column = 0; column < frame->width; ++column) destination[column * 4 + 3] = 255;
    }
    unlock();
    return frame;
}

std::filesystem::path LocalVideoPath(const std::filesystem::path& input)
{
    const auto text = input.native();
    if (text.empty() || text.find(L"://") != std::wstring::npos || text.starts_with(L"\\\\")
        || text.starts_with(L"//"))
        throw std::runtime_error("Desktop video requires a local file path, not a URL or network share.");
    const auto path = std::filesystem::absolute(input).lexically_normal();
    if (GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
        throw std::runtime_error("Desktop video cannot read a mapped network drive.");
    if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("Desktop video file was not found.");
    return path;
}
}

struct DesktopVideoPlayer::Impl final
{
    std::mutex mutex;
    std::condition_variable condition;
    bool shutdown = false;
    bool pendingLoad = false;
    bool wantsPlayback = false;
    bool endOfStream = false;
    bool completionReported = false;
    std::uint64_t generation = 0;
    State state = State::Stopped;
    std::filesystem::path path;
    std::wstring error;
    std::deque<std::shared_ptr<const Frame>> frames;
    std::shared_ptr<const Frame> current;
    Microseconds position{};
    std::optional<Clock::time_point> anchor;
    std::unique_ptr<DesktopMediaAudioClock> audio;
    bool hasAudio = false;
    bool audioStarted = false;
    bool audioEnabled = false;
    float audioVolume = 0;
    std::thread worker;

    Impl() : worker([this] { Run(); }) {}
    ~Impl()
    {
        {
            std::lock_guard lock(mutex);
            shutdown = true;
            generation = NewGeneration();
        }
        condition.notify_all();
        worker.join();
    }

    Microseconds Position(Clock::time_point now) const
    {
        return position + (anchor && now > *anchor
            ? std::chrono::duration_cast<Microseconds>(now - *anchor) : Microseconds::zero());
    }

    void Clear()
    {
        if (audio) audio->Stop();
        hasAudio = false;
        audioStarted = false;
        frames.clear();
        current.reset();
        error.clear();
        endOfStream = false;
        completionReported = false;
        position = Microseconds::zero();
        anchor.reset();
    }

    bool WaitForSpace(std::uint64_t request)
    {
        std::unique_lock lock(mutex);
        condition.wait(lock, [&] { return shutdown || generation != request || frames.size() < MaximumBufferedFrames; });
        return !shutdown && generation == request;
    }

    void Decode(const std::filesystem::path& requestedPath, std::uint64_t request)
    {
        const auto localPath = LocalVideoPath(requestedPath);
        MediaApartment apartment;
        ComPtr<IMFAttributes> attributes;
        Check(MFCreateAttributes(&attributes, 1), "Create video reader attributes");
        Check(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE), "Enable RGB32 video processing");
        ComPtr<IMFSourceReader> reader;
        Check(MFCreateSourceReaderFromURL(localPath.c_str(), attributes.Get(), &reader), "Open local desktop video");
        ComPtr<IMFMediaType> audioType;
        if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &audioType)))
        {
            std::lock_guard lock(mutex);
            if (shutdown || generation != request) return;
            if (!audio) audio = std::make_unique<DesktopMediaAudioClock>();
            hasAudio = true;
            audio->SetAudioOptions(audioEnabled, audioVolume);
            audio->Load(localPath, request);
        }
        Check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE), "Disable unused video file streams");
        Check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE), "Select desktop video stream");
        ComPtr<IMFMediaType> outputType;
        Check(MFCreateMediaType(&outputType), "Create decoded video type");
        Check(outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Set decoded video major type");
        Check(outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32), "Set decoded video RGB32 type");
        Check(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, outputType.Get()),
            "Configure decoded RGB32 video");
        auto format = ReadFormat(*reader.Get());
        std::optional<LONGLONG> firstTimestamp;
        std::uint64_t index = 0;
        Microseconds lastTimestamp{};
        while (WaitForSpace(request))
        {
            DWORD flags = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;
            Check(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &timestamp, &sample),
                "Decode desktop video frame");
            if (flags & MF_SOURCE_READERF_ERROR) throw std::runtime_error("Desktop video decoder reported a stream error.");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) format = ReadFormat(*reader.Get());
            std::shared_ptr<Frame> frame;
            if (sample)
            {
                if (!firstTimestamp) firstTimestamp = timestamp;
                frame = CopyFrame(*sample.Get(), format, request, index++, timestamp, *firstTimestamp);
                if (frame->timestamp < lastTimestamp) throw std::runtime_error("Video timestamps move backwards.");
                lastTimestamp = frame->timestamp;
            }
            std::lock_guard lock(mutex);
            if (shutdown || generation != request) return;
            if (frame)
            {
                frames.push_back(std::move(frame));
                if (state == State::Loading) state = State::Ready;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            {
                if (index == 0) throw std::runtime_error("Desktop video contains no decodable frames.");
                endOfStream = true;
                return;
            }
        }
    }

    void Run()
    {
        for (;;)
        {
            std::filesystem::path requestedPath;
            std::uint64_t request;
            {
                std::unique_lock lock(mutex);
                condition.wait(lock, [&] { return shutdown || pendingLoad; });
                if (shutdown) return;
                request = generation;
                requestedPath = path;
                pendingLoad = false;
            }
            try { Decode(requestedPath, request); }
            catch (const std::exception& failure)
            {
                std::lock_guard lock(mutex);
                if (generation == request && !shutdown)
                {
                    Clear();
                    const std::string message = failure.what();
                    error.assign(message.begin(), message.end());
                    state = State::Failed;
                    wantsPlayback = false;
                }
            }
            catch (...)
            {
                std::lock_guard lock(mutex);
                if (generation == request && !shutdown)
                {
                    Clear();
                    error = L"Unknown desktop video decoder failure.";
                    state = State::Failed;
                    wantsPlayback = false;
                }
            }
        }
    }
};

DesktopVideoPlayer::DesktopVideoPlayer() : impl_(std::make_unique<Impl>()) {}
DesktopVideoPlayer::~DesktopVideoPlayer() = default;

std::uint64_t DesktopVideoPlayer::Load(const std::filesystem::path& path, bool playImmediately)
{
    auto requestedPath = path;
    std::lock_guard lock(impl_->mutex);
    impl_->Clear();
    impl_->path = std::move(requestedPath);
    impl_->generation = NewGeneration();
    impl_->wantsPlayback = playImmediately;
    impl_->pendingLoad = true;
    impl_->state = State::Loading;
    impl_->condition.notify_all();
    return impl_->generation;
}

void DesktopVideoPlayer::Play(Clock::time_point now)
{
    std::lock_guard lock(impl_->mutex);
    if (impl_->state == State::Loading || impl_->state == State::Ready || impl_->state == State::Paused)
    {
        impl_->wantsPlayback = true;
        if (impl_->current)
        {
            impl_->anchor = now;
            impl_->state = State::Playing;
        }
    }
}

void DesktopVideoPlayer::Pause(Clock::time_point now)
{
    std::lock_guard lock(impl_->mutex);
    impl_->wantsPlayback = false;
    if (impl_->audio) impl_->audio->Pause();
    impl_->audioStarted = false;
    if (impl_->state == State::Playing)
    {
        impl_->position = impl_->Position(now);
        impl_->anchor.reset();
        impl_->state = State::Paused;
    }
}

void DesktopVideoPlayer::SetAudioOptions(bool enabled, float volume)
{
    std::lock_guard lock(impl_->mutex);
    impl_->audioEnabled = enabled;
    impl_->audioVolume = volume;
    if (impl_->audio) impl_->audio->SetAudioOptions(enabled, volume);
}

void DesktopVideoPlayer::Stop()
{
    std::lock_guard lock(impl_->mutex);
    impl_->generation = NewGeneration();
    impl_->pendingLoad = false;
    impl_->wantsPlayback = false;
    impl_->Clear();
    impl_->state = State::Stopped;
    impl_->condition.notify_all();
}

DesktopVideoPlayer::Snapshot DesktopVideoPlayer::Sample(Clock::time_point now)
{
    std::lock_guard lock(impl_->mutex);
    using AudioState = DesktopMediaAudioClock::State;
    const auto audio = impl_->hasAudio && impl_->audio ? impl_->audio->Sample() : DesktopMediaAudioClock::Snapshot{};
    const bool audioValid = impl_->hasAudio && audio.generation == impl_->generation;
    const bool audioWaiting = impl_->hasAudio && (!audioValid || audio.state == AudioState::Loading);
    const bool audioMaster = audioValid && (audio.state == AudioState::Loading || (audio.hasAudio
        && (audio.state == AudioState::Ready || audio.state == AudioState::Playing || audio.state == AudioState::Paused)));
    const auto audioPosition = Microseconds(std::isfinite(audio.positionSeconds)
        ? static_cast<std::int64_t>(std::clamp(audio.positionSeconds, 0.0, 86400.0) * 1000000) : 0);
    if (!impl_->current && !impl_->frames.empty())
    {
        impl_->current = impl_->frames.front();
        impl_->frames.pop_front();
        impl_->position = impl_->current->timestamp;
        if (impl_->wantsPlayback && !audioWaiting)
        {
            impl_->anchor = now;
            impl_->state = State::Playing;
        }
        else impl_->state = State::Ready;
    }
    if (impl_->current && impl_->state == State::Ready && impl_->wantsPlayback && !audioWaiting)
    {
        impl_->anchor = now;
        impl_->state = State::Playing;
    }
    if (impl_->state == State::Playing)
    {
        if (audioMaster)
        {
            if (!impl_->audioStarted)
            {
                impl_->audio->Play();
                impl_->audioStarted = true;
            }
            impl_->position = audioPosition;
            impl_->anchor.reset();
        }
        else if (!impl_->anchor)
        {
            // If rendering was delayed through the audio tail, catch up to its
            // final position before switching back to a wall clock.
            if (audioValid && audio.state == AudioState::Ended)
                impl_->position = std::max(impl_->position, audioPosition);
            impl_->anchor = now;
        }
        const auto position = impl_->Position(now);
        while (!impl_->frames.empty() && impl_->frames.front()->timestamp <= position)
        {
            impl_->current = impl_->frames.front();
            impl_->frames.pop_front();
        }
        if (impl_->endOfStream && impl_->frames.empty() && impl_->current
            && position >= impl_->current->timestamp + impl_->current->duration
            && (!audioMaster || audio.ended))
        {
            impl_->position = position;
            impl_->anchor.reset();
            impl_->state = State::Ended;
            impl_->wantsPlayback = false;
        }
    }
    const bool completed = impl_->state == State::Ended && !impl_->completionReported;
    if (completed) impl_->completionReported = true;
    impl_->condition.notify_all();
    return {impl_->state, impl_->generation, impl_->current, completed, impl_->error, impl_->frames.size(),
        std::chrono::duration<double>(impl_->Position(now)).count(), impl_->hasAudio,
        impl_->state == State::Playing && audioValid && audio.hasAudio && audio.state == AudioState::Playing && !audio.ended,
        audioValid && audio.state == AudioState::Ready && !audio.hasAudio
            ? L"Media engine could not expose the detected audio track." : audio.error};
}
