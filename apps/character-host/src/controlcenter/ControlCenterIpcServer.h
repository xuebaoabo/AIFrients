#pragma once

#include <Windows.h>

#include <memory>
#include <functional>
#include <string>
#include <string_view>

struct RuntimeDiagnosticsContext;
namespace MemoryJson { struct Value; }

// Optional native subsystem. Start, Stop and ProcessPendingCollection are called
// on the application UI thread; the worker never keeps runtime-state references.
class ControlCenterIpcServer final
{
public:
    // Invoked only on the application UI thread. Returns a bounded result JSON
    // object; the transport owns envelopes and never logs parameter contents.
    using CommandHandler = std::function<std::string(std::string_view, const MemoryJson::Value&)>;
    ControlCenterIpcServer() noexcept;
    ~ControlCenterIpcServer();
    ControlCenterIpcServer(const ControlCenterIpcServer&) = delete;
    ControlCenterIpcServer& operator=(const ControlCenterIpcServer&) = delete;

    [[nodiscard]] bool Start(HWND uiWindow, UINT collectMessage, CommandHandler handler = {}, std::wstring_view isolatedInstanceKey = {}) noexcept;
    void Stop() noexcept;
    void ProcessPendingCollection(const RuntimeDiagnosticsContext& context) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
