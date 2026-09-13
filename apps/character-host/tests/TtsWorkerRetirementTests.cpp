#include "platform/windows/ApplicationPaths.h"
#include <Windows.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Include the real implementation in this test translation unit so the queue,
// retirement, and drain paths are exercised without starting a process or pipe.
// Access is exposed only here; the product has no test hooks or fake IPC.
#define private public
#include "tts/TtsWorkerClient.h"
#undef private
#include "../src/tts/TtsWorkerClient.cpp"
#include <iostream>
#include <stdexcept>

void Check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
    std::cout << "PASS: " << message << '\n';
}

int main()
{
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    TtsWorkerClient client;
    auto& state = *client.state_;
    state.uiThreadId = GetCurrentThreadId();
    state.generation.store(1);
    std::vector<TtsWorkerClient::EventType> received;
    client.SetEventCallback([&](TtsWorkerClient::Event event) { received.push_back(event.type); });

    state.QueueEvent({TtsWorkerClient::EventType::Error, 0, {}, "real current-worker failure"});
    client.DrainEvents();
    Check(received.size() == 1 && received.back() == TtsWorkerClient::EventType::Error,
        "Current worker errors remain observable");

    state.QueueEvent({TtsWorkerClient::EventType::Ready});
    client.RetireWorker();
    state.QueueEvent({TtsWorkerClient::EventType::Error, 0, {}, "expected old-worker broken pipe 109"});
    state.QueueEvent({TtsWorkerClient::EventType::WorkerStopped});
    client.DrainEvents();
    Check(received.size() == 1, "Retirement drops pending Ready and expected shutdown Error/Stopped");

    state.connected.store(true);
    Check(!client.Speak(1, L"must not reach the old worker", {}, GetTickCount64()),
        "Retired workers reject new synthesis commands");
    Check(state.QueueFrame({TtsIpcProtocol::MessageType::Shutdown})
        && state.outgoingFrames.size() == 1
        && state.outgoingFrames.front().type == TtsIpcProtocol::MessageType::Shutdown,
        "Retirement preserves delivery of the graceful shutdown command");
    state.outgoingFrames.clear();
    state.connected.store(false);

    // Simulate the next Start after producer threads have joined. A retired
    // generation must remain stale even after the new one accepts events.
    state.generation.store(2);
    state.retired.store(false);
    client.SetEventCallback([&](TtsWorkerClient::Event event)
    {
        received.push_back(event.type);
        if (event.type == TtsWorkerClient::EventType::Error)
        {
            client.RetireWorker();
            state.generation.store(3);
            state.retired.store(false);
            state.QueueEvent({TtsWorkerClient::EventType::Ready});
        }
    });
    state.QueueEvent({TtsWorkerClient::EventType::Error, 0, {}, "failure that triggers a replacement"});
    state.QueueEvent({TtsWorkerClient::EventType::Ready});
    state.QueueEvent({TtsWorkerClient::EventType::WorkerStopped});
    client.DrainEvents();
    Check(received.size() == 2 && received.back() == TtsWorkerClient::EventType::Error,
        "Replacement during a callback discards the remainder of the old drained batch");
    client.DrainEvents();
    Check(received.size() == 3 && received.back() == TtsWorkerClient::EventType::Ready,
        "The replacement worker Ready is delivered");

    // Exercise actual Shutdown ordering without starting a process or pipe.
    client.started_ = true;
    client.Shutdown();
    Check(state.retired.load() && state.stopping.load(), "Normal Shutdown retires notifications before completion");
    state.QueueEvent({TtsWorkerClient::EventType::Error, 0, {}, "late shutdown reader failure"});
    client.DrainEvents();
    Check(received.size() == 3, "Late shutdown errors cannot affect the coordinator");
    std::cout << "PASS: 8 worker retirement checks (no process, model, pipe, or audio output)\n";
}
