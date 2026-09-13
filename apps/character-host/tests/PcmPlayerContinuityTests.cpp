// This target defines _WINMM_ and deliberately does not link winmm.lib. Every
// waveOut call below reaches this fake device; no test can play real audio.
#include "audio/PcmPlayer.h"

#include <mmsystem.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WINMM_
#error This test and PcmPlayer.cpp must be compiled with _WINMM_.
#endif

namespace
{
struct DeviceSnapshot final
{
    int opens = 0;
    int pauses = 0;
    int prepares = 0;
    int writes = 0;
    int successfulWrites = 0;
    int restarts = 0;
    int successfulRestarts = 0;
    int resets = 0;
    int closes = 0;
    int unpausedWrites = 0;
    bool paused = false;
    std::vector<std::uint64_t> bytesAtRestart;
};

struct FakeDevice final
{
    struct QueuedHeader final
    {
        WAVEHDR* header = nullptr;
        std::uint64_t endSample = 0;
    };

    FakeDevice()
    {
        writeEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        releaseWrite = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~FakeDevice()
    {
        CloseHandle(writeEntered);
        CloseHandle(releaseWrite);
    }

    void Reset()
    {
        const std::scoped_lock lock(mutex);
        snapshot = {};
        queue.clear();
        playbackEvent = nullptr;
        cursor = 0;
        submittedSamples = 0;
        failOperation.clear();
        failCall = 0;
        blockWriteCall = 0;
        ResetEvent(writeEntered);
        ResetEvent(releaseWrite);
    }

    DeviceSnapshot Read()
    {
        const std::scoped_lock lock(mutex);
        return snapshot;
    }

    bool Fails(std::string_view operation, int call) const
    {
        return failOperation == operation && failCall == call;
    }

    void FailAt(std::string operation, int call)
    {
        const std::scoped_lock lock(mutex);
        failOperation = std::move(operation);
        failCall = call;
    }

    void BlockWrite(int call)
    {
        const std::scoped_lock lock(mutex);
        blockWriteCall = call;
    }

    // The driver cursor counts consumed samples, independently of submission.
    // Completion flags/events follow the same contract as a WinMM device.
    void Advance(DWORD samples)
    {
        const std::scoped_lock lock(mutex);
        if (snapshot.paused || snapshot.successfulRestarts == 0)
        {
            return;
        }
        cursor = samples;
        for (const auto& item : queue)
        {
            if (item.endSample <= cursor)
            {
                item.header->dwFlags |= WHDR_DONE;
            }
        }
        if (playbackEvent != nullptr)
        {
            SetEvent(playbackEvent);
        }
    }

    std::mutex mutex;
    DeviceSnapshot snapshot;
    std::vector<QueuedHeader> queue;
    HANDLE playbackEvent = nullptr;
    HANDLE writeEntered = nullptr;
    HANDLE releaseWrite = nullptr;
    DWORD cursor = 0;
    std::uint64_t submittedSamples = 0;
    std::string failOperation;
    int failCall = 0;
    int blockWriteCall = 0;
};

FakeDevice device;

void Expect(bool condition, std::string_view message, int& failures)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

std::vector<std::uint8_t> Pcm(std::size_t sampleCount = 2400)
{
    std::vector<std::uint8_t> bytes(sampleCount * sizeof(std::int16_t));
    for (std::size_t index = 0; index < sampleCount; ++index)
    {
        const std::int16_t sample = 8192;
        std::memcpy(bytes.data() + index * sizeof(sample), &sample, sizeof(sample));
    }
    return bytes;
}

struct PlayerFixture final
{
    PlayerFixture()
    {
        device.Reset();
        MSG message{};
        // PostThreadMessage requires an existing message queue on this thread.
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        player.SetDiagnosticCallback([](std::wstring_view, std::uint64_t) {});
        player.SetPlaybackStartedCallback([this](std::uint64_t id)
        {
            starts.push_back(id);
        });
        player.SetCompletionCallback([this](std::uint64_t id)
        {
            completions.push_back(id);
        });
        player.SetFailureCallback([this](std::uint64_t id, std::wstring_view)
        {
            failed.push_back(id);
        });
        player.SetSpeechTextCallback([this](std::uint64_t id, std::wstring_view text)
        {
            texts.emplace_back(id, text);
        });
        player.Start(GetCurrentThreadId());
    }

    ~PlayerFixture()
    {
        SetEvent(device.releaseWrite);
        player.Shutdown();
        Pump();
    }

    void Pump()
    {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            static_cast<void>(player.HandleThreadMessage(message));
        }
    }

    template <typename Predicate>
    bool Until(Predicate predicate, DWORD timeoutMs = 2000)
    {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        do
        {
            Pump();
            if (predicate())
            {
                return true;
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        } while (GetTickCount64() < deadline);
        Pump();
        return predicate();
    }

    void PumpFor(DWORD durationMs)
    {
        static_cast<void>(Until([] { return false; }, durationMs));
    }

    void Begin(std::uint64_t id)
    {
        player.BeginStream(id, {});
    }

    PcmPlayer player;
    std::vector<std::uint64_t> starts;
    std::vector<std::uint64_t> completions;
    std::vector<std::uint64_t> failed;
    std::vector<std::pair<std::uint64_t, std::wstring>> texts;
};

void TestWholeReplyAndSentenceCursors(int& failures)
{
    PlayerFixture fixture;
    Expect(PcmPlayer::PlaybackSettings{}.waitForCompleteReply,
        "whole-reply buffering is the public default", failures);
    Expect(fixture.player.IsStarted(), "audio worker starts", failures);
    fixture.Begin(11);
    fixture.player.SubmitText(11, L"第一句。");
    fixture.player.Submit(11, Pcm());
    fixture.PumpFor(80);
    fixture.player.SubmitText(11, L"第二句。");
    fixture.player.Submit(11, Pcm());
    fixture.PumpFor(80);
    auto snapshot = device.Read();
    Expect(snapshot.writes == 0 && snapshot.restarts == 0,
        "no device writes or restart before EndStream", failures);
    Expect(fixture.starts.empty() && fixture.texts.empty(),
        "no started notification or subtitle while generating", failures);
    Expect(!fixture.player.IsPlaying(11) && fixture.player.GetPlaybackLevel(11) == 0,
        "preparation is not reported as audible playback", failures);

    fixture.player.EndStream(11);
    if (!fixture.Until([] { return device.Read().successfulRestarts == 1; }))
    {
        Expect(false, "complete reply restarts the device", failures);
        return;
    }
    snapshot = device.Read();
    Expect(snapshot.pauses == 1 && snapshot.successfulWrites == 2,
        "both sentence buffers are submitted to a paused device", failures);
    Expect(snapshot.unpausedWrites == 0 && snapshot.bytesAtRestart == std::vector<std::uint64_t>{9600},
        "restart sees the complete reply and no buffer could autostart", failures);
    fixture.PumpFor(40);
    Expect(fixture.starts.empty() && fixture.texts.empty(),
        "submission and restart do not announce unconsumed samples", failures);

    device.Advance(1);
    Expect(fixture.Until([&]
    {
        return fixture.starts.size() == 1 && fixture.texts.size() == 1;
    }), "device cursor begins the first sentence", failures);
    Expect(fixture.starts == std::vector<std::uint64_t>{11}
        && fixture.texts == std::vector<std::pair<std::uint64_t, std::wstring>>{{11, L"第一句。"}},
        "first audible sentence has the correct request and text", failures);
    Expect(fixture.player.IsPlaying(11) && fixture.player.GetPlaybackLevel(11) > 0,
        "public playback telemetry follows consumed PCM", failures);

    device.Advance(2400);
    fixture.PumpFor(60);
    Expect(fixture.texts.size() == 1,
        "stationary exact sentence boundary does not advance subtitle", failures);
    device.Advance(2401);
    Expect(fixture.Until([&] { return fixture.texts.size() == 2; }),
        "first consumed sample of second sentence advances subtitle", failures);
    Expect(fixture.texts.size() == 2 && fixture.texts[1].second == L"第二句。",
        "second sentence text remains aligned after first buffer completes", failures);
    device.Advance(4800);
    Expect(fixture.Until([&] { return fixture.completions.size() == 1; }),
        "device completion finishes the reply", failures);
    Expect(fixture.completions == std::vector<std::uint64_t>{11}
        && fixture.failed.empty() && fixture.starts.size() == 1,
        "one complete reply reports one start and one success", failures);
    Expect(device.Read().successfulRestarts == 1,
        "sentence transitions never restart the device", failures);
}

void TestSlowProducerAndLatePcm(int& failures)
{
    PlayerFixture fixture;
    fixture.Begin(21);
    fixture.player.SubmitText(21, L"慢慢生成也要连续播放。");
    // Production deliberately takes longer than these chunks would play.
    for (int chunk = 0; chunk < 8; ++chunk)
    {
        fixture.player.Submit(21, Pcm());
        fixture.PumpFor(130);
        Expect(device.Read().writes == 0 && device.Read().restarts == 0,
            "slow producer never starts an incomplete reply", failures);
    }
    fixture.player.EndStream(21);
    fixture.player.Submit(21, Pcm(24000));
    fixture.player.SubmitText(21, L"迟到内容不得混入。");
    Expect(fixture.Until([] { return device.Read().successfulRestarts == 1; }),
        "slow but finished producer can start", failures);
    Expect(device.Read().bytesAtRestart == std::vector<std::uint64_t>{38400},
        "PCM submitted after EndStream is rejected", failures);
    device.Advance(1);
    Expect(fixture.Until([&] { return fixture.texts.size() == 1; }),
        "slow reply still delivers its original caption", failures);
    device.Advance(19200);
    Expect(fixture.Until([&] { return fixture.completions.size() == 1; }),
        "slow reply drains without waiting for more generation", failures);
    Expect(fixture.failed.empty() && fixture.texts.size() == 1
        && device.Read().successfulRestarts == 1,
        "finished slow reply needs no recovery or late caption", failures);
}

void TestCancelledBeforeEnd(int& failures)
{
    PlayerFixture fixture;
    fixture.Begin(31);
    fixture.player.SubmitText(31, L"取消的内容。");
    fixture.player.Submit(31, Pcm(24000));
    fixture.PumpFor(60);
    fixture.player.Stop();
    fixture.player.EndStream(31);
    fixture.PumpFor(80);
    Expect(device.Read().writes == 0 && device.Read().restarts == 0,
        "cancelling generation never plays its queued PCM", failures);
    Expect(fixture.starts.empty() && fixture.completions.empty()
        && fixture.texts.empty() && fixture.failed.empty(),
        "cancelled generation has no stale UI notifications", failures);
}

void TestCancelDuringPreparation(bool replace, int& failures)
{
    PlayerFixture fixture;
    device.BlockWrite(1);
    fixture.Begin(41);
    fixture.player.SubmitText(41, L"旧请求。");
    fixture.player.Submit(41, Pcm());
    fixture.player.Submit(41, Pcm());
    fixture.player.EndStream(41);
    if (!fixture.Until([]
    {
        return WaitForSingleObject(device.writeEntered, 0) == WAIT_OBJECT_0;
    }))
    {
        Expect(false, "controlled device write reaches preparation gate", failures);
        return;
    }

    HANDLE changed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread changer([&]
    {
        if (replace)
        {
            fixture.Begin(42);
            fixture.player.SubmitText(42, L"新请求。");
            fixture.player.Submit(42, Pcm());
            fixture.player.EndStream(42);
        }
        else
        {
            fixture.player.Stop();
        }
        SetEvent(changed);
    });
    const bool changedWithoutDriver = fixture.Until([&]
    {
        return WaitForSingleObject(changed, 0) == WAIT_OBJECT_0;
    }, 600);
    SetEvent(device.releaseWrite);
    changer.join();
    CloseHandle(changed);
    Expect(changedWithoutDriver,
        "cancellation/replacement does not wait on a blocked device write", failures);

    if (replace)
    {
        Expect(fixture.Until([] { return device.Read().successfulRestarts == 1; }),
            "replacement can prepare and start after cancelled device work", failures);
        Expect(device.Read().bytesAtRestart == std::vector<std::uint64_t>{4800},
            "only replacement PCM is present at the only restart", failures);
        device.Advance(1);
        Expect(fixture.Until([&] { return fixture.texts.size() == 1; }),
            "replacement receives its own sentence cue", failures);
        device.Advance(2400);
        Expect(fixture.Until([&] { return fixture.completions.size() == 1; }),
            "replacement completes", failures);
        Expect(fixture.starts == std::vector<std::uint64_t>{42}
            && fixture.completions == std::vector<std::uint64_t>{42}
            && fixture.texts == std::vector<std::pair<std::uint64_t, std::wstring>>{{42, L"新请求。"}},
            "cancelled request cannot publish a start, subtitle, or completion", failures);
    }
    else
    {
        Expect(fixture.Until([] { return device.Read().resets > 0; }),
            "cancelling preparation resets the paused device", failures);
        fixture.PumpFor(60);
        Expect(device.Read().successfulRestarts == 0 && fixture.starts.empty()
            && fixture.completions.empty() && fixture.texts.empty(),
            "cancelled prepared buffers never restart or complete", failures);
    }
    Expect(fixture.failed.empty(), "intentional cancellation is not a playback failure", failures);
}

void TestDeviceFailure(std::string operation, int call, int& failures)
{
    PlayerFixture fixture;
    device.FailAt(operation, call);
    fixture.Begin(51);
    fixture.player.SubmitText(51, L"不能只播放这一半。");
    fixture.player.Submit(51, Pcm());
    fixture.player.SubmitText(51, L"后半句。");
    fixture.player.Submit(51, Pcm());
    fixture.player.Submit(51, Pcm());
    fixture.player.EndStream(51);
    const bool failed = fixture.Until([&] { return !fixture.failed.empty(); });
    Expect(failed, operation + " failure reports a failed whole reply", failures);
    fixture.PumpFor(40);
    const auto snapshot = device.Read();
    Expect(snapshot.successfulRestarts == 0 && snapshot.unpausedWrites == 0,
        operation + " failure cannot play an earlier portion", failures);
    Expect(fixture.failed == std::vector<std::uint64_t>{51}
        && fixture.completions.empty() && fixture.starts.empty() && fixture.texts.empty(),
        operation + " failure emits exactly one failure and no audible UI", failures);
}

void TestEmptyReply(int& failures)
{
    PlayerFixture fixture;
    fixture.Begin(61);
    fixture.player.SubmitText(61, L"没有对应音频。");
    fixture.player.EndStream(61);
    Expect(fixture.Until([&] { return fixture.failed.size() == 1; }),
        "empty generated reply fails promptly", failures);
    Expect(device.Read().writes == 0 && device.Read().restarts == 0
        && fixture.starts.empty() && fixture.texts.empty() && fixture.completions.empty(),
        "empty reply cannot announce speech or successful completion", failures);
}
}

extern "C" MMRESULT WINAPI waveOutOpen(
    LPHWAVEOUT output, UINT, LPCWAVEFORMATEX, DWORD_PTR callback, DWORD_PTR, DWORD flags)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.opens;
    if (device.Fails("open", device.snapshot.opens))
    {
        return MMSYSERR_ERROR;
    }
    if (flags != CALLBACK_EVENT || output == nullptr)
    {
        return MMSYSERR_INVALPARAM;
    }
    *output = reinterpret_cast<HWAVEOUT>(&device);
    device.playbackEvent = reinterpret_cast<HANDLE>(callback);
    device.snapshot.paused = false;
    device.cursor = 0;
    device.submittedSamples = 0;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutPause(HWAVEOUT)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.pauses;
    if (device.Fails("pause", device.snapshot.pauses))
    {
        return MMSYSERR_ERROR;
    }
    device.snapshot.paused = true;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutPrepareHeader(HWAVEOUT, LPWAVEHDR header, UINT)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.prepares;
    if (device.Fails("prepare", device.snapshot.prepares))
    {
        return MMSYSERR_ERROR;
    }
    header->dwFlags |= WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutWrite(HWAVEOUT, LPWAVEHDR header, UINT)
{
    std::unique_lock lock(device.mutex);
    const int call = ++device.snapshot.writes;
    if (device.Fails("write", call))
    {
        return MMSYSERR_ERROR;
    }
    if (call == device.blockWriteCall)
    {
        SetEvent(device.writeEntered);
        lock.unlock();
        const DWORD result = WaitForSingleObject(device.releaseWrite, 3000);
        lock.lock();
        if (result != WAIT_OBJECT_0)
        {
            return MMSYSERR_ERROR;
        }
    }
    ++device.snapshot.successfulWrites;
    if (!device.snapshot.paused)
    {
        ++device.snapshot.unpausedWrites;
    }
    header->dwFlags = (header->dwFlags | WHDR_INQUEUE) & ~WHDR_DONE;
    device.submittedSamples += header->dwBufferLength / 2;
    device.queue.push_back({header, device.submittedSamples});
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutRestart(HWAVEOUT)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.restarts;
    if (device.Fails("restart", device.snapshot.restarts))
    {
        return MMSYSERR_ERROR;
    }
    ++device.snapshot.successfulRestarts;
    device.snapshot.bytesAtRestart.push_back(device.submittedSamples * 2);
    device.snapshot.paused = false;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutGetPosition(HWAVEOUT, LPMMTIME position, UINT)
{
    const std::scoped_lock lock(device.mutex);
    position->wType = TIME_SAMPLES;
    position->u.sample = device.cursor;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutReset(HWAVEOUT)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.resets;
    for (const auto& item : device.queue)
    {
        item.header->dwFlags |= WHDR_DONE;
    }
    device.cursor = 0;
    device.submittedSamples = 0;
    device.snapshot.paused = false;
    if (device.playbackEvent != nullptr)
    {
        SetEvent(device.playbackEvent);
    }
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutUnprepareHeader(HWAVEOUT, LPWAVEHDR header, UINT)
{
    const std::scoped_lock lock(device.mutex);
    std::erase_if(device.queue, [header](const FakeDevice::QueuedHeader& item)
    {
        return item.header == header;
    });
    header->dwFlags &= ~(WHDR_PREPARED | WHDR_INQUEUE);
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutClose(HWAVEOUT)
{
    const std::scoped_lock lock(device.mutex);
    ++device.snapshot.closes;
    device.playbackEvent = nullptr;
    return MMSYSERR_NOERROR;
}

extern "C" MMRESULT WINAPI waveOutGetErrorTextW(MMRESULT, LPWSTR text, UINT count)
{
    if (count == 0 || text == nullptr)
    {
        return MMSYSERR_INVALPARAM;
    }
    constexpr std::wstring_view message = L"injected fake device failure";
    const std::size_t length = std::min(message.size(), static_cast<std::size_t>(count - 1));
    std::copy_n(message.data(), length, text);
    text[length] = L'\0';
    return MMSYSERR_NOERROR;
}

int main()
{
    HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread watchdog([finished]
    {
        if (WaitForSingleObject(finished, 30000) != WAIT_OBJECT_0)
        {
            std::cerr << "FAILED: PcmPlayer continuity tests exceeded 30 seconds\n";
            TerminateProcess(GetCurrentProcess(), 2);
        }
    });
    int failures = 0;
    TestWholeReplyAndSentenceCursors(failures);
    TestSlowProducerAndLatePcm(failures);
    TestCancelledBeforeEnd(failures);
    TestCancelDuringPreparation(false, failures);
    TestCancelDuringPreparation(true, failures);
    TestDeviceFailure("open", 1, failures);
    TestDeviceFailure("pause", 1, failures);
    TestDeviceFailure("prepare", 2, failures);
    TestDeviceFailure("write", 2, failures);
    TestDeviceFailure("restart", 1, failures);
    TestEmptyReply(failures);
    SetEvent(finished);
    watchdog.join();
    CloseHandle(finished);
    std::cout << "PcmPlayerContinuityTests: " << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}
