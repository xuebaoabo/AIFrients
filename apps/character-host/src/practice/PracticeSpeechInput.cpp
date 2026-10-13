#include "practice/PracticeSpeechInput.h"
#include "PracticeAsrApi.h"
#include "memory/MemoryJson.h"
#include "platform/windows/ApplicationPaths.h"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using Error = PracticeInputError;
constexpr std::size_t Frame = PracticeAsr::VadFrameSamples;
constexpr std::size_t VadBatch = Frame * 8;    // Evaluate every 256 ms.
constexpr std::size_t VadWindow = Frame * 32;  // LSTM warm context for v1.8.3's stateless API.
constexpr std::size_t PreRoll = Frame * 16;    // 512 ms, retains the initial consonant.
constexpr std::size_t EndSilence = Frame * 34; // 1088 ms, allows a brief pause without a long handoff.
constexpr std::size_t TailPadding = Frame * 10;
constexpr UINT WaveHeaderBytes = static_cast<UINT>(sizeof(WAVEHDR));

class Microphone final
{
public:
    ~Microphone()
    {
        // A broken driver must never retain pointers into freed WAVEHDR memory.
        // The OS reclaims this bounded allocation with the process if close fails.
        if (!Stop()) static_cast<void>(buffers_.release());
    }
    bool Start(const std::atomic_uint64_t& generation, std::uint64_t token)
    {
        const std::lock_guard lock(mutex_);
        if (generation.load() != token || device_) return false;
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 1;
        format.nSamplesPerSec = PracticeAsr::SampleRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 2;
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        if (waveInOpen(&device_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
        { device_ = nullptr; return false; }
        next_ = 0;
        for (auto& buffer : *buffers_)
        {
            buffer.header = {};
            buffer.header.lpData = reinterpret_cast<LPSTR>(buffer.samples.data());
            buffer.header.dwBufferLength = static_cast<DWORD>(sizeof(buffer.samples));
            if (waveInPrepareHeader(device_, &buffer.header, WaveHeaderBytes) != MMSYSERR_NOERROR
                || waveInAddBuffer(device_, &buffer.header, WaveHeaderBytes) != MMSYSERR_NOERROR)
            { StopLocked(); return false; }
        }
        if (generation.load() != token || waveInStart(device_) != MMSYSERR_NOERROR)
        { StopLocked(); return false; }
        return true;
    }
    bool Stop() noexcept { const std::lock_guard lock(mutex_); return StopLocked(); }
    Error Read(std::vector<float>& output)
    {
        const std::lock_guard lock(mutex_);
        if (!device_) return Error::None;
        // Every outstanding buffer being full means capture may have dropped
        // audio. Reject this turn instead of submitting an incomplete sentence.
        if (std::all_of(buffers_->begin(), buffers_->end(), [](const Buffer& b) { return (b.header.dwFlags & WHDR_DONE) != 0; }))
            return Error::CaptureOverrun;
        for (std::size_t visited = 0; visited < buffers_->size(); ++visited)
        {
            auto& buffer = (*buffers_)[next_];
            if (!(buffer.header.dwFlags & WHDR_DONE)) break;
            if (buffer.header.dwBytesRecorded != sizeof(buffer.samples)) return Error::MicrophoneUnavailable;
            for (const auto sample : buffer.samples) output.push_back(static_cast<float>(sample) / 32768.0f);
            buffer.header.dwBytesRecorded = 0;
            if (waveInAddBuffer(device_, &buffer.header, WaveHeaderBytes) != MMSYSERR_NOERROR)
                return Error::MicrophoneUnavailable;
            next_ = (next_ + 1) % buffers_->size();
        }
        return Error::None;
    }
private:
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, Frame> samples{}; };
    bool StopLocked() noexcept
    {
        if (!device_) return true;
        waveInStop(device_);
        // Reset confirms recording stopped and all driver-owned buffers returned.
        if (waveInReset(device_) != MMSYSERR_NOERROR) return false;
        for (auto& buffer : *buffers_)
            if (buffer.header.dwFlags & WHDR_PREPARED) waveInUnprepareHeader(device_, &buffer.header, WaveHeaderBytes);
        if (waveInClose(device_) == MMSYSERR_NOERROR)
        {
            device_ = nullptr;
            for (auto& buffer : *buffers_) SecureZeroMemory(buffer.samples.data(), sizeof(buffer.samples));
            return true;
        }
        return false;
    }
    std::mutex mutex_;
    HWAVEIN device_ = nullptr;
    std::unique_ptr<std::array<Buffer, 48>> buffers_ = std::make_unique<std::array<Buffer, 48>>();
    std::size_t next_ = 0;
};

Error RuntimeError(PracticeAsr::Result result)
{
    using R = PracticeAsr::Result;
    switch (result)
    {
    case R::VersionMismatch: return Error::VersionMismatch;
    case R::ModelMismatch: return Error::ModelMismatch;
    case R::LoadFailed: return Error::LoadFailed;
    case R::VadFailed: return Error::VadFailed;
    case R::TextTooLong: return Error::TextTooLong;
    default: return Error::RecognitionFailed;
    }
}
}

struct PracticeSpeechInput::Implementation final
{
    std::atomic_uint64_t generation = 0;
    std::atomic<PracticeInputPhase> phase = PracticeInputPhase::Idle;
    std::atomic<float> level = 0;
    std::atomic_bool done = false;
    std::atomic_bool captureCloseFailed = false;
    std::mutex mutex;
    // Guarded by mutex; the UI never reads the worker-owned runtime pointer.
    bool apiVerified = false, runtimeLoaded = false;
    Error lastError = Error::None;
    std::optional<PracticeInputResult> result;
    std::thread worker;
    Microphone microphone;
    HMODULE library = nullptr;
    PracticeAsr::Api api;
    void* runtime = nullptr;

    struct Cancellation final { Implementation* self; std::uint64_t token; };
    static bool __cdecl Abort(void* data)
    {
        const auto& c = *static_cast<Cancellation*>(data);
        return c.self->generation.load() != c.token;
    }
    void SetPhase(std::uint64_t token, PracticeInputPhase next)
    {
        const std::lock_guard lock(mutex);
        if (generation.load() == token) phase.store(next);
    }
    Error Load(Cancellation& cancel)
    {
        if (runtime) return Error::None;
        const auto root = GetApplicationExecutablePath().parent_path() / PracticeAsr::RuntimeDirectory;
        const auto dll = root / PracticeAsr::RuntimeName;
        const auto model = root / PracticeAsr::ModelsDirectory / PracticeAsr::ModelName;
        const auto vad = root / PracticeAsr::ModelsDirectory / PracticeAsr::VadName;
        if (!std::filesystem::is_regular_file(dll)) return Error::RuntimeMissing;
        if (!std::filesystem::is_regular_file(model)) return Error::ModelMissing;
        if (!std::filesystem::is_regular_file(vad)) return Error::VadMissing;
        if (!library)
        {
            library = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!library) return Error::LoadFailed;
            const auto getApi = reinterpret_cast<PracticeAsr::GetApi>(GetProcAddress(library, "AIFriendsGetPracticeAsrApi"));
            if (!getApi || !getApi(PracticeAsr::ApiVersion, &api) || api.version != PracticeAsr::ApiVersion
                || !api.create || !api.destroy || !api.vad || !api.transcribe)
            { FreeLibrary(library); library = nullptr; return Error::VersionMismatch; }
            const std::lock_guard lock(mutex);
            apiVerified = true;
        }
        const auto code = api.create(model.c_str(), vad.c_str(), Abort, &cancel, &runtime);
        {
            const std::lock_guard lock(mutex);
            runtimeLoaded = code == PracticeAsr::Result::Ok && runtime != nullptr;
        }
        return code == PracticeAsr::Result::Ok ? Error::None : RuntimeError(code);
    }
    void Run(std::uint64_t token) noexcept
    {
        PracticeInputResult completion; completion.token = token;
        Cancellation cancel{this, token};
        try
        {
            completion.error = Load(cancel);
            if (completion.error == Error::None && !Abort(&cancel))
            {
                SetPhase(token, PracticeInputPhase::Opening);
                if (!microphone.Start(generation, token)) completion.error = Error::MicrophoneUnavailable;
                else if (!Abort(&cancel))
                {
                    SetPhase(token, PracticeInputPhase::Listening);
                    CaptureAndTranscribe(cancel, completion);
                }
            }
        }
        catch (...) { completion.error = Error::Unexpected; }
        const bool closed = microphone.Stop();
        captureCloseFailed.store(!closed);
        if (!closed) completion.error = Error::CaptureStopFailed;
        level.store(0);
        {
            const std::lock_guard lock(mutex);
            if (generation.load() == token)
            {
                lastError = completion.error;
                phase.store(completion.error == Error::None ? PracticeInputPhase::Idle : PracticeInputPhase::Fault);
                result = std::move(completion);
            }
        }
        done.store(true, std::memory_order_release);
    }
    void CaptureAndTranscribe(Cancellation& cancel, PracticeInputResult& completion)
    {
        std::vector<float> rolling, batch, preRoll, utterance;
        rolling.reserve(VadWindow); batch.reserve(VadBatch); preRoll.reserve(PreRoll + Frame);
        utterance.reserve(PracticeAsr::MaximumTurnSamples);
        std::size_t voicedRun = 0, voicedSamples = 0, silence = 0;
        bool speaking = false, finished = false;
        auto lastBuffer = std::chrono::steady_clock::now();
        while (!finished && !Abort(&cancel))
        {
            std::vector<float> fresh;
            completion.error = microphone.Read(fresh);
            if (completion.error != Error::None) return;
            if (fresh.empty())
            {
                if (std::chrono::steady_clock::now() - lastBuffer > std::chrono::seconds(3))
                { completion.error = Error::CaptureStalled; return; }
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }
            lastBuffer = std::chrono::steady_clock::now();
            double energy = 0;
            for (const auto value : fresh) energy += static_cast<double>(value) * value;
            level.store(std::clamp(static_cast<float>(std::sqrt(energy / static_cast<double>(fresh.size())) * 5), 0.0f, 1.0f));
            for (std::size_t offset = 0; offset < fresh.size() && !finished && !Abort(&cancel); offset += Frame)
            {
                batch.insert(batch.end(), fresh.begin() + offset, fresh.begin() + offset + Frame);
                if (batch.size() < VadBatch) continue;
                rolling.insert(rolling.end(), batch.begin(), batch.end());
                if (rolling.size() > VadWindow) rolling.erase(rolling.begin(), rolling.end() - VadWindow);
                std::array<float, 32> probabilities{};
                std::uint32_t count = 0;
                const auto code = api.vad(runtime, rolling.data(), static_cast<std::uint32_t>(rolling.size()),
                    probabilities.data(), static_cast<std::uint32_t>(probabilities.size()), &count);
                if (Abort(&cancel)) return;
                if (code != PracticeAsr::Result::Ok || count < 8)
                { completion.error = Error::VadFailed; return; }
                for (std::size_t frame = 0; frame < 8 && !finished; ++frame)
                {
                    const auto begin = batch.begin() + frame * Frame;
                    const float probability = probabilities[count - 8 + frame];
                    if (!speaking)
                    {
                        preRoll.insert(preRoll.end(), begin, begin + Frame);
                        if (preRoll.size() > PreRoll) preRoll.erase(preRoll.begin(), preRoll.end() - PreRoll);
                        voicedRun = probability >= 0.5f ? voicedRun + 1 : 0;
                        if (voicedRun < 3) continue;
                        speaking = true; utterance = preRoll;
                        voicedSamples = voicedRun * Frame; silence = 0;
                        SetPhase(cancel.token, PracticeInputPhase::Hearing);
                    }
                    else
                    {
                        utterance.insert(utterance.end(), begin, begin + Frame);
                        if (probability >= 0.35f) { silence = 0; voicedSamples += Frame; }
                        else silence += Frame;
                    }
                    if (utterance.size() >= PracticeAsr::MaximumTurnSamples)
                    {
                        utterance.resize(PracticeAsr::MaximumTurnSamples);
                        completion.reachedLimit = true; finished = true;
                    }
                    else if (silence >= EndSilence)
                    {
                        if (voicedSamples < Frame * 5)
                        {
                            speaking = false; voicedRun = 0; preRoll.clear(); utterance.clear();
                            SetPhase(cancel.token, PracticeInputPhase::Listening);
                        }
                        else
                        {
                            utterance.resize(utterance.size() - (silence - TailPadding));
                            finished = true;
                        }
                    }
                }
                batch.clear();
            }
        }
        const bool closed = microphone.Stop(); // Never collect audio while ASR/LLM/TTS owns the turn.
        captureCloseFailed.store(!closed);
        if (!closed) { completion.error = Error::CaptureStopFailed; return; }
        level.store(0);
        if (Abort(&cancel) || !finished) return;
        // Short Chinese help is valid speech. Zero padding supplies Whisper's
        // minimum analysis window without altering or translating the content.
        if (utterance.size() < PracticeAsr::SampleRate) utterance.resize(PracticeAsr::SampleRate, 0);
        SetPhase(cancel.token, PracticeInputPhase::Transcribing);
        std::array<char, PracticeAsr::MaximumTextBytes> text{};
        const auto code = api.transcribe(runtime, utterance.data(), static_cast<std::uint32_t>(utterance.size()),
            Abort, &cancel, text.data(), static_cast<std::uint32_t>(text.size()));
        if (!Abort(&cancel))
        {
            if (code == PracticeAsr::Result::Ok) completion.text = MemoryJson::Utf8ToWide(text.data());
            else completion.error = RuntimeError(code);
        }
        SecureZeroMemory(utterance.data(), utterance.size() * sizeof(float));
        SecureZeroMemory(text.data(), text.size());
    }
};

PracticeSpeechInput::PracticeSpeechInput() : impl_(std::make_unique<Implementation>()) {}
PracticeSpeechInput::~PracticeSpeechInput() { Shutdown(); }
std::uint64_t PracticeSpeechInput::BeginTurn()
{
    if (impl_->worker.joinable()) return 0; // Poll joins finished work first.
    const std::lock_guard lock(impl_->mutex);
    const auto token = ++impl_->generation;
    impl_->result.reset(); impl_->done.store(false);
    impl_->lastError = Error::None;
    impl_->phase.store(impl_->runtime ? PracticeInputPhase::Opening : PracticeInputPhase::Loading);
    try { impl_->worker = std::thread([this, token] { impl_->Run(token); }); }
    catch (...)
    {
        impl_->phase.store(PracticeInputPhase::Fault);
        impl_->result = PracticeInputResult{token, Error::Unexpected, {}, false};
        impl_->lastError = Error::Unexpected;
        impl_->done.store(true);
    }
    return token;
}
void PracticeSpeechInput::Cancel() noexcept
{
    {
        const std::lock_guard lock(impl_->mutex);
        ++impl_->generation; impl_->result.reset(); impl_->phase.store(PracticeInputPhase::Idle);
    }
    const bool closed = impl_->microphone.Stop(); // Does not wait for model loading or inference.
    impl_->captureCloseFailed.store(!closed);
    if (!closed) impl_->phase.store(PracticeInputPhase::Fault);
    impl_->level.store(0);
}
void PracticeSpeechInput::Shutdown() noexcept
{
    Cancel();
    if (impl_->worker.joinable()) impl_->worker.join();
    if (impl_->runtime) { impl_->api.destroy(impl_->runtime); impl_->runtime = nullptr; }
    if (impl_->library) { FreeLibrary(impl_->library); impl_->library = nullptr; }
    {
        const std::lock_guard lock(impl_->mutex);
        impl_->apiVerified = false; impl_->runtimeLoaded = false; impl_->lastError = Error::None;
    }
}
std::optional<PracticeInputResult> PracticeSpeechInput::Poll()
{
    if (impl_->worker.joinable() && impl_->done.load(std::memory_order_acquire)) impl_->worker.join();
    const std::lock_guard lock(impl_->mutex);
    auto result = std::move(impl_->result); impl_->result.reset();
    if (result && result->token != impl_->generation.load()) result.reset();
    return result;
}
PracticeInputPhase PracticeSpeechInput::Phase() const noexcept { return impl_->phase.load(); }
float PracticeSpeechInput::Level() const noexcept { return impl_->level.load(); }
bool PracticeSpeechInput::Busy() const noexcept { return impl_->worker.joinable(); }
bool PracticeSpeechInput::CaptureCloseFailed() const noexcept { return impl_->captureCloseFailed.load(); }
PracticeSpeechDiagnostics PracticeSpeechInput::GetDiagnostics() const noexcept
{
    const std::lock_guard lock(impl_->mutex);
    return {impl_->phase.load(), impl_->lastError, impl_->apiVerified,
        impl_->runtimeLoaded, impl_->captureCloseFailed.load()};
}
std::wstring PracticeSpeechInput::Describe(PracticeInputError error)
{
    switch (error)
    {
    case Error::RuntimeMissing: return L"缺少本地识别模块（runtime/asr），可继续用键盘。";
    case Error::ModelMissing: return L"缺少 large-v3-turbo-q8_0 模型，可继续用键盘。";
    case Error::VadMissing: return L"缺少 Silero v6.2.0 模型，可继续用键盘。";
    case Error::VersionMismatch: return L"识别模块版本不匹配，请准备固定版本；键盘仍可用。";
    case Error::ModelMismatch: return L"识别模型校验不符，请核对文件；键盘仍可用。";
    case Error::MicrophoneUnavailable: return L"麦克风不可用，请检查设备、权限或占用；可继续打字。";
    case Error::CaptureStalled: return L"麦克风停止返回音频，已停止收音；请检查设备后重新开启。";
    case Error::CaptureOverrun: return L"录音处理未能跟上，已停止本轮，避免漏字；可继续打字。";
    case Error::VadFailed: return L"语音检测失败，已停止收音；可重开麦克风或打字。";
    case Error::TextTooLong: return L"转写超出单条限制，未自动发送；请分成短句重说。";
    case Error::LoadFailed: return L"本地识别加载失败，请核对模型和运行文件；可继续打字。";
    case Error::CaptureStopFailed: return L"驱动未确认麦克风关闭，自动收音已禁用；请重试关闭或退出应用。";
    default: return L"本次识别未完成，已停止收音；可重开麦克风或打字。";
    }
}
