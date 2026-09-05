#pragma once

#include "character/CharacterDefinition.h"
#include "chat/ConversationCoordinator.h"
#include "platform/windows/ApplicationPaths.h"
#include "presentation/PresentationController.h"
#include "recovery/StartupRecoveryManager.h"
#include "renderer/SceneRenderer.h"
#include "tts/TtsCoordinator.h"

#include <optional>
#include <string>
#include <vector>

enum class DiagnosticSeverity { Normal, Warning, Error };

struct DiagnosticItem final
{
    std::string id;
    std::wstring name;
    DiagnosticSeverity severity = DiagnosticSeverity::Normal;
    std::wstring summary;
    std::wstring detail;
};

struct DiagnosticsSnapshot final
{
    std::wstring version;
    DiagnosticSeverity overallStatus = DiagnosticSeverity::Normal;
    std::wstring conclusion;
    std::vector<DiagnosticItem> items;
};

// References are inspected synchronously on the application UI thread only.
struct RuntimeDiagnosticsContext final
{
    const ApplicationPaths& paths;
    const AIFriendsAppDataLayout& data;
    const AIFriendsRuntimeConfig& config;
    const RuntimeConfigRecoveryResult& configRecovery;
    const StartupRecoveryManager* recovery;
    const CharacterDefinition& character;
    const PresentationController& presentation;
    const SceneRenderer& scene;
    const ConversationCoordinator& conversation;
    const TtsCoordinator& tts;
    bool presentationReady = false;
};

struct DiagnosticsRun final
{
    DiagnosticsSnapshot snapshot;
    // Internal input for the one short background probe; never rendered.
    std::optional<std::wstring> ollamaEndpoint;
};

class RuntimeDiagnosticsService final
{
public:
    static constexpr std::size_t ItemCount = 13;
    [[nodiscard]] static const wchar_t* GetItemName(std::size_t index) noexcept;
    // Execute one real check on the UI thread; Ollama retains its separate async probe.
    [[nodiscard]] static DiagnosticsRun CollectItem(
        const RuntimeDiagnosticsContext& context, std::size_t itemIndex);
    [[nodiscard]] static DiagnosticsRun Collect(const RuntimeDiagnosticsContext& context);
    static void CompleteOllama(DiagnosticsSnapshot& snapshot, LocalEndpointStatus status);
    static void Summarize(DiagnosticsSnapshot& snapshot);
};
