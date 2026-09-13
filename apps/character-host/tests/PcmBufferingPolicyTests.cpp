#include "audio/PcmBufferingPolicy.h"

#include <cstdint>
#include <iostream>
#include <string_view>

namespace
{
void Expect(bool condition, std::string_view message, int& failures)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// Replay a producer that delivers 640 ms of audio every 800 ms. A recovery
// reserve should group those late packets into longer continuous playback.
int ReplaySlowProducer(bool recover)
{
    PcmBufferingPolicy policy;
    policy.Reset(0, 1.0f);
    std::uint64_t pendingBytes = 0;
    int remainingMs = 0;
    int gaps = 0;
    bool started = false;
    bool buffering = true;
    for (std::uint64_t now = 0; now < 16000; now += 20)
    {
        if (remainingMs > 0)
        {
            remainingMs -= 20;
            if (remainingMs == 0 && now < 8800)
            {
                ++gaps;
                buffering = true;
                if (recover)
                {
                    policy.OnUnderrun();
                }
            }
        }
        if (now <= 8800 && now % 800 == 0)
        {
            policy.ObserveChunk(now, 640 * 48);
            pendingBytes += 640 * 48;
        }
        if (pendingBytes != 0 && (!buffering || policy.Ready(pendingBytes, now >= 8800)))
        {
            remainingMs += static_cast<int>(pendingBytes / 48);
            pendingBytes = 0;
            started = true;
            buffering = false;
        }
    }
    return started && remainingMs == 0 && pendingBytes == 0 ? gaps : 1000;
}
}

int main()
{
    int failures = 0;
    PcmBufferingPolicy policy;
    policy.Reset(0, 1.0f, true);
    policy.ObserveChunk(0, 640 * 48);
    Expect(!policy.Ready(640 * 48, false), "complete-reply mode holds the first packet", failures);
    policy.ObserveChunk(10000, 640 * 48);
    Expect(!policy.Ready(60000 * 48, false), "even a large reserve cannot start an unfinished reply", failures);
    Expect(policy.Ready(1280 * 48, true), "the completed reply is immediately eligible", failures);
    Expect(!policy.Ready(0, true), "empty completed reply never opens playback", failures);
    policy.Reset(3000, 1.25f, true);
    Expect(!policy.Ready(10000 * 48, false), "speed and old prebuffer do not bypass completion", failures);
    Expect(policy.Ready(20 * 48, true), "a short completed reply does not wait for a buffer threshold", failures);
    policy.Reset(0, 1.0f, true);
    Expect(!policy.Ready(20 * 48, false), "a new reply must complete independently", failures);
    policy.Reset(0, 1.0f);
    policy.ObserveChunk(1000, 640 * 48);
    Expect(policy.Ready(640 * 48, false), "zero startup buffer preserves first-packet latency", failures);
    policy.OnUnderrun();
    policy.ObserveChunk(1900, 640 * 48);
    Expect(!policy.Ready(640 * 48, false), "one late packet cannot restart a short burst", failures);
    Expect(policy.Ready(1280 * 48, false), "two packets restore continuous playback", failures);
    Expect(policy.Ready(80 * 48, true), "completed short tail bypasses recovery threshold", failures);
    Expect(!policy.Ready(0, true), "empty completed stream submits no audio", failures);

    policy.Reset(0, 1.0f);
    policy.ObserveChunk(0, 640 * 48);
    policy.OnUnderrun();
    policy.ObserveChunk(650, 640 * 48);
    Expect(policy.Ready(640 * 48, false), "10 ms jitter does not wait for a second codec packet", failures);

    policy.Reset(1000, 1.25f);
    Expect(!policy.Ready(1000 * 48, false), "faster playback requires more source PCM", failures);
    Expect(policy.Ready(1250 * 48, false), "prebuffer accounts for output speed", failures);
    policy.Reset(1000, 0.75f);
    Expect(policy.Ready(750 * 48, false), "slower playback avoids excess startup waiting", failures);
    policy.ObserveChunk(0, 640 * 48);
    policy.ObserveChunk(60000, 640 * 48);
    policy.OnUnderrun();
    Expect(policy.TargetMs() == 3000, "long producer stall cannot create an unbounded buffer", failures);
    policy.Reset(0, 1.0f);
    Expect(policy.Ready(20 * 48, false), "cancel or new request clears recovery state", failures);
    Expect(ReplaySlowProducer(true) < ReplaySlowProducer(false),
        "late-packet trace has fewer interruptions and drains every sample", failures);

    std::cout << "PcmBufferingPolicyTests: " << (failures == 0 ? "PASS" : "FAIL")
              << " (trace gaps " << ReplaySlowProducer(false) << " -> "
              << ReplaySlowProducer(true) << ")\n";
    return failures == 0 ? 0 : 1;
}
