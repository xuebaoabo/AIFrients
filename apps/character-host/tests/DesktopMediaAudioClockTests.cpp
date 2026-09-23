#include "renderer/DesktopMediaAudioClock.h"

#include <Windows.h>
#include <mfmediaengine.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

using Audio = DesktopMediaAudioClock;
using State = Audio::State;
using namespace std::chrono_literals;

struct DesktopMediaAudioClockTestAccess
{
    static auto Capture(Audio& audio) { return audio.CaptureNotificationForTests(); }
};

int wmain(int argc, wchar_t** argv)
{
    int checks = 0;
    const auto expect = [&](bool condition, const char* name)
    {
        ++checks;
        if (!condition) throw std::runtime_error(name);
    };
    std::filesystem::path copied, corrupt;
    try
    {
        if (argc != 2 && argc != 3)
            throw std::runtime_error("Pass the real generated H3 MP4 with AAC audio and, optionally, a silent MP4.");
        const auto source = std::filesystem::absolute(argv[1]);
        Audio audio;
        audio.SetAudioOptions(false, 0); // No test may make audible output.
        expect(audio.Sample().state == State::Stopped, "initial state is stopped");
        audio.Play(); audio.Pause();
        expect(audio.Sample().state == State::Stopped, "commands without a source remain stopped");
        const auto wait = [&](auto predicate, std::chrono::seconds timeout = 25s)
        {
            const auto deadline = std::chrono::steady_clock::now() + timeout;
            do
            {
                const auto snapshot = audio.Sample();
                if (predicate(snapshot)) return snapshot;
                if (snapshot.state == State::Failed)
                {
                    std::wcerr << L"Audio diagnostic: " << snapshot.error << L'\n';
                    throw std::runtime_error("Unexpected audio engine failure");
                }
                std::this_thread::sleep_for(10ms);
            } while (std::chrono::steady_clock::now() < deadline);
            throw std::runtime_error("Audio operation timed out");
        };
        const auto ready = [](const auto& snapshot) { return snapshot.state == State::Ready; };
        audio.Load(source, 41);
        auto sample = wait(ready);
        expect(sample.generation == 41 && sample.hasAudio, "native AAC stream is detected");
        std::this_thread::sleep_for(350ms);
        sample = audio.Sample();
        expect(sample.state == State::Ready && sample.positionSeconds == 0 && !sample.ended,
            "preload remains paused at zero");
        const auto obsolete = DesktopMediaAudioClockTestAccess::Capture(audio);
        audio.Play();
        sample = wait([](const auto& value) { return value.state == State::Playing && value.positionSeconds > .35; });
        expect(sample.positionSeconds < 2.5, "real media clock advances at playback speed");
        audio.Pause();
        sample = wait([](const auto& value) { return value.state == State::Paused; });
        const double pausedPosition = sample.positionSeconds;
        std::this_thread::sleep_for(300ms);
        sample = audio.Sample();
        expect(sample.state == State::Paused && std::abs(sample.positionSeconds - pausedPosition) < .03,
            "pause stops the native audio clock");
        audio.SetAudioOptions(true, std::numeric_limits<float>::quiet_NaN()); // Clamped to zero.
        audio.Play();
        sample = wait([&](const auto& value) { return value.positionSeconds > pausedPosition + .25; });
        expect(sample.state == State::Playing, "resume advances from the retained position");
        sample = wait([](const auto& value) { return value.state == State::Ended; });
        expect(sample.ended && sample.hasAudio && sample.positionSeconds > 4,
            "actual AAC completion reports an ended clock");
        audio.Play();
        std::this_thread::sleep_for(100ms);
        expect(audio.Sample().state == State::Ended, "ended media does not implicitly restart");

        audio.SetAudioOptions(false, 0);
        audio.Load(source, 41); // Reuse external generation: internal serial must still isolate callbacks.
        obsolete(MF_MEDIA_ENGINE_EVENT_ERROR, MF_MEDIA_ENGINE_ERR_DECODE, static_cast<std::uint32_t>(E_FAIL));
        obsolete(MF_MEDIA_ENGINE_EVENT_ENDED, 0, 0);
        sample = wait(ready);
        expect(sample.generation == 41 && !sample.ended && sample.error.empty() && sample.positionSeconds == 0,
            "replacement ignores errors and end events from the previous load");
        auto stoppedCallback = DesktopMediaAudioClockTestAccess::Capture(audio);
        audio.Stop();
        stoppedCallback(MF_MEDIA_ENGINE_EVENT_ERROR, MF_MEDIA_ENGINE_ERR_DECODE, static_cast<std::uint32_t>(E_FAIL));
        stoppedCallback(MF_MEDIA_ENGINE_EVENT_ENDED, 0, 0);
        std::this_thread::sleep_for(100ms);
        sample = audio.Sample();
        expect(sample.state == State::Stopped && sample.generation == 0 && !sample.hasAudio
            && !sample.ended && sample.error.empty(), "Stop invalidates delayed callbacks and clears state");

        const auto pid = std::to_wstring(GetCurrentProcessId());
        copied = source.parent_path() / (L"audio-test-" + pid + L"-中文 #%!.mp4");
        corrupt = source.parent_path() / (L"audio-test-" + pid + L"-invalid.mp4");
        std::filesystem::copy_file(source, copied);
        { std::ofstream stream(corrupt, std::ios::binary); stream << "invalid media for error recovery"; }
        audio.Load(copied, 42);
        sample = wait(ready);
        expect(sample.hasAudio, "Unicode and URL-reserved characters in local paths are encoded correctly");
        auto currentCallback = DesktopMediaAudioClockTestAccess::Capture(audio);
        currentCallback(MF_MEDIA_ENGINE_EVENT_ERROR, MF_MEDIA_ENGINE_ERR_DECODE, static_cast<std::uint32_t>(E_FAIL));
        sample = wait([](const auto& value) { return value.state == State::Failed; });
        expect(!sample.error.empty() && !sample.ended, "current-generation engine error is surfaced");
        audio.Load(corrupt, 43);
        sample = wait([](const auto& value) { return value.state == State::Failed; });
        expect(sample.generation == 43 && !sample.error.empty(), "corrupt media fails with a diagnostic");
        audio.Load(L"https://example.invalid/should-never-open.mp4", 44);
        sample = wait([](const auto& value) { return value.state == State::Failed; });
        expect(sample.error.find(L"local file path") != std::wstring::npos, "URL is rejected before media creation");
        audio.Load(L"\\\\example.invalid\\share\\never-open.mp4", 45);
        sample = wait([](const auto& value) { return value.state == State::Failed; });
        expect(sample.error.find(L"local file path") != std::wstring::npos, "UNC share is rejected before filesystem access");
        audio.Load(source, 46);
        audio.Play(); audio.Pause();
        sample = wait(ready);
        std::this_thread::sleep_for(100ms);
        expect(audio.Sample().positionSeconds == 0, "Play immediately followed by Pause while loading cannot autoplay");
        if (argc == 3)
        {
            audio.Load(std::filesystem::absolute(argv[2]), 47);
            // AUDIOONLY may reject a video-only resource as SRC_NOT_SUPPORTED
            // instead of reaching Ready. This allowance is local to this known
            // silent fixture; every real AAC load still requires Ready above.
            sample = wait([](const auto& value)
                { return value.state == State::Ready || value.state == State::Failed; });
            expect(!sample.hasAudio && sample.positionSeconds == 0
                && (sample.state != State::Failed || !sample.error.empty()),
                "a silent source reports no audio clock or an explicit failure");
            if (sample.state == State::Failed)
                std::wcout << L"Silent-only fixture rejected by AUDIOONLY: " << sample.error << L'\n';
            audio.Play();
            std::this_thread::sleep_for(150ms);
            sample = audio.Sample();
            expect((sample.state == State::Ready || sample.state == State::Failed)
                && !sample.hasAudio && sample.positionSeconds == 0,
                "playing a silent source does not start a phantom audio clock");
            audio.Load(source, 48);
            sample = wait(ready);
            expect(sample.hasAudio && sample.error.empty(),
                "real AAC playback remains required after recovering from a silent source");
        }
        auto afterDestruction = [&]
        {
            auto owner = std::make_unique<Audio>();
            owner->Load(source, 47);
            return DesktopMediaAudioClockTestAccess::Capture(*owner);
        }();
        for (int i = 0; i != 100; ++i)
        {
            afterDestruction(MF_MEDIA_ENGINE_EVENT_ERROR, MF_MEDIA_ENGINE_ERR_DECODE, static_cast<std::uint32_t>(E_FAIL));
            afterDestruction(MF_MEDIA_ENGINE_EVENT_ENDED, 0, 0);
        }
        expect(true, "late callbacks after destruction are harmless weak references");
        audio.Stop();
        std::filesystem::remove(copied);
        std::filesystem::remove(corrupt);
        std::cout << "Desktop media audio clock: " << checks << " checks, 0 failures (all muted).\n";
        return 0;
    }
    catch (const std::exception& failure)
    {
        std::error_code ignored;
        if (!copied.empty()) std::filesystem::remove(copied, ignored);
        if (!corrupt.empty()) std::filesystem::remove(corrupt, ignored);
        std::cerr << "Desktop media audio clock failed after " << checks << " checks: " << failure.what() << '\n';
        return 1;
    }
}
