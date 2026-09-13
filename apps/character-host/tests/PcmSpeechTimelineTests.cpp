#include "audio/PcmSpeechTimeline.h"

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
}

int main()
{
    int failures = 0;
    PcmSpeechTimeline timeline;
    timeline.Add(0, L"第一句。");
    timeline.Add(24000, L"第二句！");
    Expect(timeline.Advance(0) == L"第一句。", "first actual sample activates its sentence", failures);
    Expect(!timeline.Advance(12000), "generation ahead cannot advance text before audio", failures);
    Expect(!timeline.Advance(23999), "next sentence stays hidden before exact boundary", failures);
    Expect(!timeline.Advance(23999), "stalled device cursor keeps the current sentence", failures);
    Expect(timeline.Advance(24000) == L"第二句！", "sentence changes at its device sample boundary", failures);
    Expect(!timeline.Advance(30000), "a cue is delivered once", failures);

    timeline.Add(48000, L"第三句。");
    timeline.Add(72000, L"第四句。");
    Expect(timeline.Advance(75000) == L"第四句。", "delayed observation catches up to the current sentence", failures);
    timeline.Add(96000, L"旧请求。");
    timeline = {};
    timeline.Add(0, L"新请求。");
    Expect(timeline.Advance(0) == L"新请求。", "request reset discards pending old text", failures);
    Expect(!timeline.Advance(100000), "cancelled sentence cannot return later", failures);

    // Boundaries are assigned from processed buffer lengths, not source lengths.
    timeline = {};
    timeline.Add(19200, L"加速后的下一句。");
    Expect(!timeline.Advance(19199), "speed-adjusted boundary is still sample precise", failures);
    Expect(timeline.Advance(19200) == L"加速后的下一句。", "playback speed does not shift text off its PCM", failures);
    std::cout << "PcmSpeechTimelineTests: " << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}
