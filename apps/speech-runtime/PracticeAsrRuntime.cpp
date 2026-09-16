#include "PracticeAsrApi.h"
#include "installer/Sha256.h"
#include "whisper.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

namespace
{
using R = PracticeAsr::Result;
struct Runtime final
{
    whisper_context* model = nullptr;
    whisper_vad_context* vad = nullptr;
    int threads = 1;
    ~Runtime() { if (vad) whisper_vad_free(vad); if (model) whisper_free(model); }
};
void QuietLog(ggml_log_level, const char*, void*) {} // Never print audio-derived data.
bool Cancelled(PracticeAsr::Abort abort, void* data) { return abort && abort(data); }

// Native Unicode paths, no UTF-8 fopen limitation on Windows; read only.
struct ModelFile final
{
    std::ifstream file;
    explicit ModelFile(const wchar_t* path) : file(std::filesystem::path(path), std::ios::binary) {}
    whisper_model_loader Loader()
    {
        return {this,
            [](void* p, void* dst, size_t bytes) -> size_t
            {
                auto& in = static_cast<ModelFile*>(p)->file;
                in.read(static_cast<char*>(dst), static_cast<std::streamsize>(bytes));
                return static_cast<size_t>(in.gcount());
            },
            [](void* p) { return !static_cast<ModelFile*>(p)->file.good(); },
            [](void* p) { static_cast<ModelFile*>(p)->file.close(); }};
    }
};
R __cdecl Create(const wchar_t* modelPath, const wchar_t* vadPath,
    PracticeAsr::Abort abort, void* abortData, void** output)
{
    if (!output) return R::InvalidArguments;
    *output = nullptr;
    if (!modelPath || !vadPath) return R::InvalidArguments;
    try
    {
        whisper_log_set(QuietLog, nullptr);
        ggml_log_set(QuietLog, nullptr);
        if (std::strcmp(whisper_version(), PracticeAsr::EngineVersion) != 0) return R::VersionMismatch;
        if (Cancelled(abort, abortData)) return R::Cancelled;
        using namespace aifriends::installer;
        if (Sha256ToHex(ComputeFileSha256(modelPath)) != PracticeAsr::ModelSha256
            || Sha256ToHex(ComputeFileSha256(vadPath)) != PracticeAsr::VadSha256) return R::ModelMismatch;
        if (Cancelled(abort, abortData)) return R::Cancelled;
        auto runtime = std::make_unique<Runtime>();
        runtime->threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1U, 8U));
        auto modelParams = whisper_context_default_params();
        modelParams.use_gpu = false;
        modelParams.flash_attn = false;
        ModelFile modelFile(modelPath);
        auto modelLoader = modelFile.Loader();
        runtime->model = whisper_init_with_params(&modelLoader, modelParams);
        if (!runtime->model || !whisper_is_multilingual(runtime->model)) return R::LoadFailed;
        if (Cancelled(abort, abortData)) return R::Cancelled;
        auto vadParams = whisper_vad_default_context_params();
        vadParams.use_gpu = false;
        vadParams.n_threads = std::min(runtime->threads, 2);
        ModelFile vadFile(vadPath);
        auto vadLoader = vadFile.Loader();
        runtime->vad = whisper_vad_init_with_params(&vadLoader, vadParams);
        if (!runtime->vad) return R::LoadFailed;
        if (Cancelled(abort, abortData)) return R::Cancelled;
        *output = runtime.release();
        return R::Ok;
    }
    catch (...) { return R::LoadFailed; }
}
void __cdecl Destroy(void* context) { delete static_cast<Runtime*>(context); }
R __cdecl Vad(void* context, const float* samples, std::uint32_t count,
    float* probabilities, std::uint32_t capacity, std::uint32_t* written)
{
    if (!context || !samples || !probabilities || !written || count == 0 || count > 16384) return R::InvalidArguments;
    *written = 0;
    try
    {
        auto* runtime = static_cast<Runtime*>(context);
        if (!whisper_vad_detect_speech(runtime->vad, samples, static_cast<int>(count))) return R::VadFailed;
        const int size = whisper_vad_n_probs(runtime->vad);
        const auto* probs = whisper_vad_probs(runtime->vad);
        if (!probs || size <= 0 || static_cast<std::uint32_t>(size) > capacity) return R::VadFailed;
        for (int i = 0; i < size; ++i)
        {
            if (!std::isfinite(probs[i])) return R::VadFailed;
            probabilities[i] = probs[i];
        }
        *written = static_cast<std::uint32_t>(size);
        return R::Ok;
    }
    catch (...) { return R::VadFailed; }
}
R __cdecl Transcribe(void* context, const float* samples, std::uint32_t count,
    PracticeAsr::Abort abort, void* abortData, char* output, std::uint32_t capacity)
{
    if (!context || !samples || !output || capacity < 2 || count == 0
        || count > PracticeAsr::MaximumTurnSamples) return R::InvalidArguments;
    output[0] = '\0';
    try
    {
        if (Cancelled(abort, abortData)) return R::Cancelled;
        auto* runtime = static_cast<Runtime*>(context);
        auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.n_threads = runtime->threads;
        params.translate = false;
        params.language = "auto"; // Keep Chinese help available in both practice languages.
        params.detect_language = false; // true means detect-only, NOT transcribe.
        params.no_context = true;
        params.initial_prompt = nullptr;
        params.carry_initial_prompt = false;
        params.prompt_tokens = nullptr;
        params.prompt_n_tokens = 0;
        params.no_timestamps = true;
        params.print_special = params.print_progress = params.print_realtime = params.print_timestamps = false;
        params.debug_mode = false;
        params.temperature = 0;
        params.temperature_inc = 0;
        params.greedy.best_of = 1;
        params.suppress_blank = true;
        params.suppress_nst = true;
        params.vad = false; // Silero already delimited this exact utterance.
        params.abort_callback = abort;
        params.abort_callback_user_data = abortData;
        if (whisper_full(runtime->model, params, samples, static_cast<int>(count)) != 0)
            return Cancelled(abort, abortData) ? R::Cancelled : R::RecognitionFailed;
        if (Cancelled(abort, abortData)) return R::Cancelled;
        std::string text;
        for (int i = 0; i < whisper_full_n_segments(runtime->model); ++i)
        {
            if (whisper_full_get_segment_no_speech_prob(runtime->model, i) > 0.6f) continue;
            const char* segment = whisper_full_get_segment_text(runtime->model, i);
            if (segment) text += segment;
            if (text.size() >= capacity) return R::TextTooLong;
        }
        // No translation, grammar rewriting, prompt conditioning or LLM cleanup.
        std::memcpy(output, text.c_str(), text.size() + 1);
        return R::Ok;
    }
    catch (...) { return R::RecognitionFailed; }
}
}

extern "C" __declspec(dllexport) bool __cdecl AIFriendsGetPracticeAsrApi(std::uint32_t version, PracticeAsr::Api* api)
{
    if (!api || version != PracticeAsr::ApiVersion || api->size != sizeof(PracticeAsr::Api)) return false;
    *api = {sizeof(PracticeAsr::Api), PracticeAsr::ApiVersion, Create, Destroy, Vad, Transcribe};
    return true;
}
