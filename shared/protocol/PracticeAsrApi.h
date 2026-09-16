#pragma once

#include <cstdint>

// Small Windows C ABI between the always-buildable host and the optional,
// separately prepared whisper.cpp runtime. No allocator/STL object crosses it.
namespace PracticeAsr
{
inline constexpr std::uint32_t ApiVersion = 1;
inline constexpr char EngineVersion[] = "1.8.3";
inline constexpr char EngineCommit[] = "2eeeba56e9edd762b4b38467bab96c2517163158";
inline constexpr wchar_t RuntimeDirectory[] = L"runtime/asr";
inline constexpr wchar_t RuntimeName[] = L"AIFriendsAsrRuntime.dll";
inline constexpr wchar_t ModelsDirectory[] = L"models";
inline constexpr wchar_t ModelName[] = L"ggml-large-v3-turbo-q8_0.bin";
inline constexpr wchar_t VadName[] = L"ggml-silero-v6.2.0.bin";
inline constexpr std::uint64_t ModelBytes = 874188075;
inline constexpr std::uint64_t VadBytes = 885098;
inline constexpr char ModelSha256[] = "317eb69c11673c9de1e1f0d459b253999804ec71ac4c23c17ecf5fbe24e259a1";
inline constexpr char VadSha256[] = "2aa269b785eeb53a82983a20501ddf7c1d9c48e33ab63a41391ac6c9f7fb6987";
inline constexpr std::uint32_t SampleRate = 16000;
inline constexpr std::uint32_t VadFrameSamples = 512; // Silero 32 ms windows.
inline constexpr std::uint32_t MaximumTurnSamples = SampleRate * 60;
inline constexpr std::uint32_t MaximumTextBytes = 8192;

enum class Result : std::int32_t
{
    Ok, Cancelled, InvalidArguments, VersionMismatch, ModelMismatch,
    LoadFailed, VadFailed, RecognitionFailed, TextTooLong
};
using Abort = bool (__cdecl *)(void*);
struct Api final
{
    std::uint32_t size = sizeof(Api);
    std::uint32_t version = ApiVersion;
    Result (__cdecl *create)(const wchar_t* model, const wchar_t* vad,
        Abort abort, void* abortData, void** context) = nullptr;
    void (__cdecl *destroy)(void* context) = nullptr;
    // V1.8.3 resets its LSTM per call. Caller supplies a rolling 1.024 s window,
    // then consumes only probabilities for the new samples, without duplication.
    Result (__cdecl *vad)(void* context, const float* pcm, std::uint32_t samples,
        float* probabilities, std::uint32_t capacity, std::uint32_t* count) = nullptr;
    Result (__cdecl *transcribe)(void* context, const float* pcm, std::uint32_t samples,
        Abort abort, void* abortData, char* text, std::uint32_t capacity) = nullptr;
};
using GetApi = bool (__cdecl *)(std::uint32_t version, Api* api);
}
