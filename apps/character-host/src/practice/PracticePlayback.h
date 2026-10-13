#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// The cursor changes only on the PCM player's text cues or successful completion.
class PracticePlayback final
{
public:
    void SetText(std::wstring text);
    void Restart() noexcept;
    void ReplayCurrent() noexcept;
    [[nodiscard]] bool OnCue(std::wstring_view text);
    void Complete() noexcept { progress_ = text_.empty() ? 0.0f : 1.0f; }
    [[nodiscard]] std::wstring_view Current() const noexcept;
    [[nodiscard]] std::wstring_view Remaining() const noexcept { return std::wstring_view(text_).substr(currentOffset_); }
    [[nodiscard]] float Progress() const noexcept { return progress_; }
    [[nodiscard]] std::size_t LineIndex() const noexcept { return lines_.empty() ? 0 : currentLine_ + 1; }
    [[nodiscard]] std::size_t LineCount() const noexcept { return lines_.size(); }

private:
    struct Line final { std::size_t offset; std::wstring text; };
    std::wstring text_, normalized_, cue_;
    std::vector<std::size_t> offsets_;
    std::vector<Line> lines_;
    std::size_t currentLine_ = 0, currentOffset_ = 0, searchOffset_ = 0;
    float progress_ = 0;
};
