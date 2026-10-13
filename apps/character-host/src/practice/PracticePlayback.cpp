#include "practice/PracticePlayback.h"

namespace
{
bool Separator(wchar_t c) noexcept
{
    return std::wstring_view(L" \t\r\n.,!?;:。！？；：，、\"'“”‘’()（）-—").find(c) != std::wstring_view::npos;
}
wchar_t Fold(wchar_t c) noexcept
{
    if (c >= L'A' && c <= L'Z') return c + (L'a' - L'A');
    if (c >= L'А' && c <= L'Я') return c + (L'а' - L'А');
    return c == L'Ё' ? L'ё' : c;
}
}

void PracticePlayback::SetText(std::wstring text)
{
    text_ = std::move(text);
    normalized_.clear(); offsets_.clear(); lines_.clear();
    std::size_t start = 0;
    const auto addLine = [&](std::size_t end)
    {
        while (start < end && (text_[start] == L' ' || text_[start] == L'\r' || text_[start] == L'\n')) ++start;
        if (start < end) lines_.push_back({start, text_.substr(start, end - start)});
        start = end;
    };
    for (std::size_t i = 0; i < text_.size(); ++i)
    {
        const auto c = text_[i];
        if (!Separator(c)) { normalized_ += Fold(c); offsets_.push_back(i); }
        const bool sentence = std::wstring_view(L"!?。！？\n").find(c) != std::wstring_view::npos
            || (c == L'.' && (i + 1 == text_.size() || text_[i + 1] == L' ' || text_[i + 1] == L'\n'));
        if (sentence || (i - start >= 100 && (c == L' ' || c == L',' || c == L'，'))) addLine(i + 1);
    }
    addLine(text_.size());
    Restart();
}

void PracticePlayback::Restart() noexcept
{
    currentLine_ = currentOffset_ = searchOffset_ = 0;
    progress_ = 0; cue_.clear();
}

void PracticePlayback::ReplayCurrent() noexcept
{
    searchOffset_ = static_cast<std::size_t>(std::lower_bound(offsets_.begin(), offsets_.end(), currentOffset_) - offsets_.begin());
}

bool PracticePlayback::OnCue(std::wstring_view text)
{
    std::wstring normalized;
    for (const auto c : text) if (!Separator(c)) normalized += Fold(c);
    if (normalized.empty()) return false;
    const auto found = normalized_.find(normalized, searchOffset_);
    if (found == std::wstring::npos) return false;
    currentOffset_ = offsets_[found];
    searchOffset_ = found + normalized.size();
    currentLine_ = 0;
    while (currentLine_ + 1 < lines_.size() && lines_[currentLine_ + 1].offset <= currentOffset_) ++currentLine_;
    cue_ = text;
    progress_ = static_cast<float>(found) / static_cast<float>(normalized_.size());
    return true;
}

std::wstring_view PracticePlayback::Current() const noexcept
{
    return !cue_.empty() ? std::wstring_view(cue_) : lines_.empty() ? L"" : std::wstring_view(lines_[currentLine_].text);
}
