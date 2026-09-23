#include "renderer/DesktopVideoPlayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using Player = DesktopVideoPlayer;
using State = Player::State;

int wmain(int argc, wchar_t** argv)
{
    int checks = 0;
    const auto expect = [&](bool passed, const char* name)
    {
        ++checks;
        if (!passed) throw std::runtime_error(name);
    };
    try
    {
        if (argc != 2) throw std::runtime_error("Pass the generated H3 MP4 with native audio.");
        Player player;
        player.SetAudioOptions(false, 0); // Every check is inaudible.
        const auto generation = player.Load(argv[1], false);
        double maximumClockSkew = 0;
        const auto wait = [&](auto predicate, auto timeout)
        {
            const auto deadline = Player::Clock::now() + timeout;
            Player::Snapshot value;
            do
            {
                value = player.Sample();
                if (value.audioPlaying && value.frame)
                    maximumClockSkew = std::max(maximumClockSkew, std::abs(value.positionSeconds
                        - std::chrono::duration<double>(value.frame->timestamp).count()));
                if (value.state == State::Failed || !value.audioError.empty())
                    throw std::runtime_error("Native AV playback failed; silent fallback does not pass this test.");
                if (predicate(value)) return value;
                std::this_thread::sleep_for(10ms);
            } while (Player::Clock::now() < deadline);
            throw std::runtime_error("Native AV playback timed out.");
        };
        auto sample = wait([](const auto& s) { return s.state == State::Ready && s.frame; }, 15s);
        expect(sample.hasAudio, "SourceReader detects the actual AAC stream");
        std::this_thread::sleep_for(400ms);
        sample = player.Sample();
        expect(sample.frame->index == 0 && sample.positionSeconds == 0 && !sample.audioPlaying,
            "preloading both decoders cannot start either clock");
        player.Play();
        sample = wait([](const auto& s) { return s.audioPlaying && s.positionSeconds > .6; }, 8s);
        expect(sample.generation == generation && sample.frame->generation == generation,
            "audio and video retain the same load generation");
        const auto videoTime = std::chrono::duration<double>(sample.frame->timestamp).count();
        expect(std::abs(videoTime - sample.positionSeconds) < .25,
            "decoded video follows the real audio clock within 250 ms");
        player.Pause();
        std::this_thread::sleep_for(100ms);
        const auto paused = player.Sample();
        std::this_thread::sleep_for(350ms);
        sample = player.Sample();
        expect(sample.state == State::Paused && !sample.audioPlaying && sample.frame == paused.frame
            && sample.positionSeconds == paused.positionSeconds, "pause freezes both media streams");
        player.Resume();
        sample = wait([&](const auto& s) { return s.audioPlaying && s.positionSeconds > paused.positionSeconds + .3; }, 5s);
        expect(sample.frame->index > paused.frame->index, "resume advances video from the retained audio position");
        sample = wait([](const auto& s) { return s.completed; }, 10s);
        expect(sample.state == State::Ended && sample.frame && !sample.audioPlaying,
            "completion waits for the audio tail as well as the final video frame");
        expect(maximumClockSkew < .25, "video follows the audio clock throughout playback and resume within 250 ms");
        expect(!player.Sample().completed, "completion is emitted once");
        const auto replacement = player.Load(argv[1], false);
        sample = wait([](const auto& s) { return s.state == State::Ready && s.frame; }, 15s);
        std::this_thread::sleep_for(150ms);
        sample = player.Sample();
        expect(sample.generation == replacement && replacement != generation && !sample.audioPlaying
            && sample.positionSeconds == 0 && sample.frame->index == 0,
            "replacement preloads at zero without inheriting old audio events");
        player.Stop();
        std::this_thread::sleep_for(100ms);
        sample = player.Sample();
        expect(sample.state == State::Stopped && !sample.frame && !sample.audioPlaying && !sample.hasAudio,
            "Stop cancels both workers and clears the visible media generation");
        std::cout << "Desktop native AV: " << checks << " checks, 0 failures; maximum observed clock skew "
            << maximumClockSkew * 1000 << " ms.\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Desktop native AV failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
