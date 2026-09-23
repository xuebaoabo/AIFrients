#include "renderer/DesktopVideoPlayer.h"

#include <Windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace
{
using Player = DesktopVideoPlayer;
using State = Player::State;
using namespace std::chrono_literals;

struct Results final
{
    int checks = 0;
    int failures = 0;
    void Expect(bool condition, std::string_view name)
    {
        ++checks;
        if (!condition) { ++failures; std::cerr << "FAILED: " << name << '\n'; }
    }
};

template<typename Predicate>
Player::Snapshot Wait(Player& player, Player::Clock::time_point sampleTime, Predicate predicate)
{
    const auto deadline = Player::Clock::now() + 15s;
    while (Player::Clock::now() < deadline)
    {
        auto sample = player.Sample(sampleTime);
        if (predicate(sample)) return sample;
        if (sample.state == State::Failed)
        {
            std::wcerr << sample.error << L'\n';
            throw std::runtime_error("Video decoder failed while waiting for a frame.");
        }
        std::this_thread::sleep_for(5ms);
    }
    throw std::runtime_error("Timed out waiting for the desktop video worker.");
}

void VerifyFailureAndCancellation(const std::filesystem::path& video, Results& results)
{
    Player player;
    const auto before = Player::Clock::now();
    player.Load(L"https://example.invalid/video.mp4");
    results.Expect(Player::Clock::now() - before < 250ms, "Load returns before file access or decoding");
    auto failed = Wait(player, before, [](const auto& sample) { return sample.state == State::Failed; });
    results.Expect(!failed.error.empty() && !failed.frame && !failed.completed,
        "network URLs fail locally and expose a fallback diagnostic without a frame");
    player.Load(video.parent_path() / L"missing-desktop-video-test.mp4");
    failed = Wait(player, before, [](const auto& sample) { return sample.state == State::Failed; });
    results.Expect(!failed.frame && !failed.error.empty(), "a missing local file fails without retaining an old frame");

    const auto corrupt = std::filesystem::temp_directory_path()
        / (L"AIFriendsDesktopVideoCorrupt-" + std::to_wstring(GetCurrentProcessId()) + L".mp4");
    {
        std::ofstream output(corrupt, std::ios::binary);
        output << "This is an invalid MP4 fixture.";
    }
    player.Load(corrupt);
    failed = Wait(player, before, [](const auto& sample) { return sample.state == State::Failed; });
    results.Expect(!failed.frame && !failed.error.empty(), "a corrupt local video fails cleanly");
    std::filesystem::remove(corrupt);

    const auto cancelled = player.Load(video);
    player.Stop();
    std::this_thread::sleep_for(50ms);
    auto stopped = player.Sample();
    results.Expect(stopped.state == State::Stopped && stopped.generation > cancelled
        && !stopped.frame && !stopped.completed && stopped.bufferedFrames == 0,
        "Stop invalidates an in-flight load and rejects its late frames");
    player.Load(video.parent_path() / L"missing-before-replacement.mp4");
    const auto current = player.Load(video, false);
    auto ready = Wait(player, before, [](const auto& sample) { return sample.state == State::Ready && sample.frame; });
    results.Expect(ready.generation == current && ready.frame->generation == current && ready.error.empty(),
        "a replacement generation survives a cancelled prior request's error");
    const auto previousFrame = ready.frame;
    const auto replacement = player.Load(video, false);
    const auto loading = player.Sample(before);
    results.Expect(!loading.frame || loading.frame->generation == replacement,
        "clip switching immediately removes the preceding generation's displayed frame");
    ready = Wait(player, before, [](const auto& sample) { return sample.state == State::Ready && sample.frame; });
    results.Expect(ready.frame->generation == replacement && previousFrame->generation == current,
        "retained immutable snapshots do not mutate into the replacement clip");
    Player standby;
    const auto otherGeneration = standby.Load(video, false);
    const auto other = Wait(standby, before, [](const auto& sample) { return sample.state == State::Ready && sample.frame; });
    results.Expect(other.frame->index == ready.frame->index && otherGeneration != replacement
        && other.frame->generation != ready.frame->generation,
        "alternating decoder instances cannot alias a renderer's generation/index texture cache");
}

void VerifyPlayback(const std::filesystem::path& video, Results& results)
{
    Player player;
    const auto start = Player::Clock::now();
    const auto generation = player.Load(video, false);
    auto sample = Wait(player, start, [](const auto& value) { return value.state == State::Ready && value.frame; });
    const auto first = sample.frame;
    results.Expect(first->width == 1024 && first->height == 576 && first->stride == 4096
        && first->bgra.size() == 1024U * 576U * 4U && first->index == 0 && first->timestamp == 0us,
        "the real H264 candidate decodes to a tightly packed 1024x576 BGRA first frame");
    bool opaque = true;
    for (std::size_t index = 3; index < first->bgra.size(); index += 4)
        opaque = opaque && first->bgra[index] == 255;
    results.Expect(opaque, "decoded RGB32 receives opaque alpha for Direct2D upload");
    sample = Wait(player, start, [](const auto& value) { return value.bufferedFrames == Player::MaximumBufferedFrames; });
    std::this_thread::sleep_for(75ms);
    sample = player.Sample(start + 10s);
    results.Expect(sample.state == State::Ready && sample.frame == first
        && sample.bufferedFrames == Player::MaximumBufferedFrames && !sample.completed,
        "paused preload remains bounded at three queued frames and never advances on elapsed wall time");

    player.Play(start);
    sample = player.Sample(start + 80ms);
    results.Expect(sample.state == State::Playing && sample.frame->index > 0,
        "Play presents frames according to the steady-clock playhead");
    player.Pause(start + 80ms);
    const auto paused = player.Sample(start + 2s);
    results.Expect(paused.state == State::Paused && paused.frame == sample.frame && !paused.completed,
        "Pause retains its frame while the wall clock advances");
    player.Resume(start + 2s);
    results.Expect(player.Sample(start + 2s).frame == paused.frame,
        "Resume excludes paused wall time instead of jumping ahead");

    unsigned int completed = 0;
    const auto deadline = Player::Clock::now() + 15s;
    auto virtualTime = start + 2s;
    while (sample.state != State::Ended && Player::Clock::now() < deadline)
    {
        virtualTime += 20ms;
        sample = player.Sample(virtualTime);
        results.Expect(sample.bufferedFrames <= Player::MaximumBufferedFrames,
            "decoder queue stays bounded during playback");
        if (sample.completed) ++completed;
        if (sample.state == State::Failed)
        {
            std::wcerr << sample.error << L'\n';
            throw std::runtime_error("Real H264 playback failed.");
        }
        std::this_thread::sleep_for(2ms);
    }
    results.Expect(sample.state == State::Ended && sample.frame && sample.frame->index == 48
        && sample.generation == generation && completed == 1,
        "the real 49-frame MP4 finishes exactly once after its last frame duration");
    results.Expect(sample.frame && sample.frame->bgra != first->bgra,
        "the moving candidate reaches a genuinely different final decoded frame");
    for (int index = 0; index < 5; ++index)
        results.Expect(!player.Sample(virtualTime + 1s).completed, "completion is not replayed on subsequent samples");
    player.Stop();
    sample = player.Sample();
    results.Expect(sample.state == State::Stopped && !sample.frame && sample.error.empty(),
        "Stop after completion clears the frame and diagnostic for static fallback");
}

void VerifyDestructor(const std::filesystem::path& video, Results& results)
{
    auto player = std::make_unique<Player>();
    player->Load(video, false);
    Wait(*player, Player::Clock::now(), [](const auto& sample)
        { return sample.bufferedFrames == Player::MaximumBufferedFrames; });
    const auto before = Player::Clock::now();
    player.reset();
    results.Expect(Player::Clock::now() - before < 3s,
        "destruction cancels a full decoder queue and joins the worker without deadlock");
}
}

int wmain(int argc, wchar_t** argv)
{
    const auto video = std::filesystem::absolute(argc > 1 ? std::filesystem::path(argv[1])
        : std::filesystem::path(L"output/character-resources/desktop_life_pilot_v1/realistic/video_v1/sample.mp4"));
    Results results;
    try
    {
        if (!std::filesystem::is_regular_file(video)) throw std::runtime_error("Pass the real 49-frame H264 candidate path.");
        VerifyFailureAndCancellation(video, results);
        VerifyPlayback(video, results);
        VerifyDestructor(video, results);
    }
    catch (const std::exception& error)
    {
        ++results.failures;
        std::cerr << "Test stopped: " << error.what() << '\n';
    }
    std::cout << "Desktop video player: " << results.checks << " checks, " << results.failures << " failures.\n";
    return results.failures == 0 ? 0 : 1;
}
