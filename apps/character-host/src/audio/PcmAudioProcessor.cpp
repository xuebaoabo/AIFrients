#include "audio/PcmAudioProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
constexpr double Pi = 3.14159265358979323846;
constexpr double DefaultEpsilon = 0.0001;
constexpr double MinimumPlaybackRate = 0.75;
constexpr double MaximumPlaybackRate = 1.25;
constexpr double MinimumPitchSemitones = -4.0;
constexpr double MaximumPitchSemitones = 4.0;
constexpr std::size_t WindowSamples = 480; // 20 ms at 24 kHz.
constexpr std::size_t AnalysisHopSamples = 120;

double Interpolate(const std::vector<double>& samples, double position) noexcept
{
    if (samples.empty())
    {
        return 0.0;
    }
    const double bounded = std::clamp(
        position,
        0.0,
        static_cast<double>(samples.size() - 1U));
    const std::size_t left = static_cast<std::size_t>(bounded);
    const std::size_t right = (std::min)(left + 1U, samples.size() - 1U);
    const double fraction = bounded - static_cast<double>(left);
    return samples[left] + (samples[right] - samples[left]) * fraction;
}

std::vector<double> Resample(
    const std::vector<double>& input,
    std::size_t outputSamples)
{
    std::vector<double> output(outputSamples);
    if (input.empty() || output.empty())
    {
        return output;
    }
    if (output.size() == 1U || input.size() == 1U)
    {
        std::fill(output.begin(), output.end(), input.front());
        return output;
    }

    const double sourceStep = static_cast<double>(input.size() - 1U)
        / static_cast<double>(output.size() - 1U);
    for (std::size_t index = 0; index < output.size(); ++index)
    {
        output[index] = Interpolate(input, sourceStep * static_cast<double>(index));
    }
    return output;
}

std::vector<double> TimeStretch(
    const std::vector<double>& input,
    double stretchFactor)
{
    const std::size_t targetSamples = (std::max)(
        std::size_t{1},
        static_cast<std::size_t>(std::llround(
            static_cast<double>(input.size()) * stretchFactor)));
    if (input.size() < WindowSamples)
    {
        return Resample(input, targetSamples);
    }

    std::vector<double> output(targetSamples, 0.0);
    std::vector<double> weights(targetSamples, 0.0);
    for (std::size_t inputOffset = 0;
         inputOffset < input.size();
         inputOffset += AnalysisHopSamples)
    {
        const std::size_t outputOffset = static_cast<std::size_t>(std::llround(
            static_cast<double>(inputOffset) * stretchFactor));
        if (outputOffset >= output.size())
        {
            break;
        }
        const std::size_t samplesInWindow = (std::min)(
            WindowSamples,
            (std::min)(
                input.size() - inputOffset,
                output.size() - outputOffset));
        for (std::size_t index = 0; index < samplesInWindow; ++index)
        {
            const double phase = (
                static_cast<double>(index) + 0.5)
                / static_cast<double>(WindowSamples);
            const double window = 0.5 - 0.5 * std::cos(2.0 * Pi * phase);
            output[outputOffset + index] += input[inputOffset + index] * window;
            weights[outputOffset + index] += window;
        }
    }

    for (std::size_t index = 0; index < output.size(); ++index)
    {
        if (weights[index] > std::numeric_limits<double>::epsilon())
        {
            output[index] /= weights[index];
        }
        else
        {
            output[index] = Interpolate(
                input,
                static_cast<double>(index) / stretchFactor);
        }
    }
    return output;
}

std::vector<double> DecodeS16(const std::vector<std::uint8_t>& pcmBytes)
{
    std::vector<double> samples(pcmBytes.size() / 2U);
    for (std::size_t index = 0; index < samples.size(); ++index)
    {
        std::int16_t sample = 0;
        std::memcpy(
            &sample,
            pcmBytes.data() + index * sizeof(sample),
            sizeof(sample));
        samples[index] = static_cast<double>(sample);
    }
    return samples;
}

std::vector<std::uint8_t> EncodeS16(const std::vector<double>& samples)
{
    std::vector<std::uint8_t> pcmBytes(samples.size() * sizeof(std::int16_t));
    for (std::size_t index = 0; index < samples.size(); ++index)
    {
        const double bounded = std::clamp(
            samples[index],
            static_cast<double>(std::numeric_limits<std::int16_t>::min()),
            static_cast<double>(std::numeric_limits<std::int16_t>::max()));
        const std::int16_t sample = static_cast<std::int16_t>(std::lround(bounded));
        std::memcpy(
            pcmBytes.data() + index * sizeof(sample),
            &sample,
            sizeof(sample));
    }
    return pcmBytes;
}
}

bool PcmAudioProcessor::Process(
    std::vector<std::uint8_t>& pcmBytes,
    float playbackRate,
    float pitchSemitones) noexcept
{
    const double rate = static_cast<double>(playbackRate);
    const double pitch = static_cast<double>(pitchSemitones);
    if (pcmBytes.empty() || (pcmBytes.size() % 2U) != 0
        || !std::isfinite(rate) || rate < MinimumPlaybackRate
        || rate > MaximumPlaybackRate
        || !std::isfinite(pitch) || pitch < MinimumPitchSemitones
        || pitch > MaximumPitchSemitones)
    {
        return false;
    }
    if (std::abs(rate - 1.0) <= DefaultEpsilon
        && std::abs(pitch) <= DefaultEpsilon)
    {
        return true;
    }

    try
    {
        const std::vector<double> input = DecodeS16(pcmBytes);
        const double pitchRatio = std::pow(2.0, pitch / 12.0);
        const double stretchFactor = pitchRatio / rate;
        const std::vector<double> stretched = TimeStretch(input, stretchFactor);
        const std::size_t outputSamples = (std::max)(
            std::size_t{1},
            static_cast<std::size_t>(std::llround(
                static_cast<double>(input.size()) / rate)));
        std::vector<std::uint8_t> processed = EncodeS16(
            Resample(stretched, outputSamples));
        pcmBytes.swap(processed);
        return true;
    }
    catch (...)
    {
        return false;
    }
}
