#include "practice/LanguagePracticeSession.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace
{
std::wstring CopyReviewId(std::wstring_view id) noexcept
{
    try { return std::wstring(id); }
    catch (...) { return {}; }
}
constexpr const wchar_t* Levels[]{L"入门 A0", L"初级 A1–A2", L"中级 B1–B2", L"高级 C1"};
constexpr const wchar_t* Topics[]{L"日常生活", L"自我介绍", L"餐厅点餐", L"购物", L"旅行"};
constexpr auto SpeakerTail = std::chrono::milliseconds(1200);
struct VoicePathRecovery
{
    const wchar_t* summary;
    const wchar_t* action;
};
VoicePathRecovery VoicePathRecoveryFor(std::wstring_view diagnostic)
{
    if (diagnostic.find(L"TTS Python executable is unavailable.") != std::wstring_view::npos)
        return {L"缺少语音 Python 运行时", L"请准备完整的应用内语音运行时，再点击“启动语音”重试。"};
    if (diagnostic.find(L"TTS worker directory is unavailable.") != std::wstring_view::npos)
        return {L"缺少语音工作目录", L"请补齐应用的 workers/tts 目录，再点击“启动语音”重试。"};
    if (diagnostic.find(L"TTS worker script is unavailable.") != std::wstring_view::npos)
        return {L"缺少语音工作脚本", L"请补齐应用 workers/tts 中的工作脚本，再点击“启动语音”重试。"};
    if (diagnostic.find(L"TTS model directory is unavailable.") != std::wstring_view::npos)
        return {L"语音模型目录不可用", L"请打开“声音设置”，选择完整的语音模型文件夹，再点击“启动语音”。"};
    if (diagnostic.find(L"TTS benchmark directory is unavailable.") != std::wstring_view::npos)
        return {L"缺少语音 benchmark 组件", L"请补齐应用的语音 benchmark 组件，再点击“启动语音”重试。"};
    if (diagnostic.find(L"TTS voice reference WAV is unavailable.") != std::wstring_view::npos)
        return {L"缺少语音参考 WAV", L"请补齐应用的参考音频 WAV，再点击“启动语音”重试。"};
    if (diagnostic.find(L"尚未配置语音模型") != std::wstring_view::npos
        || diagnostic.find(L"尚未选择语音模型") != std::wstring_view::npos)
        return {L"尚未选择语音模型", L"请打开“声音设置”，选择完整的语音模型文件夹，再点击“启动语音”。"};
    if (diagnostic.find(L"所选模型尚未加载") != std::wstring_view::npos)
        return {L"所选语音模型尚未加载", L"请打开“声音设置”检查所选模型，再点击“启动语音”。"};
    return {nullptr, nullptr};
}
bool SameSpeechDiagnostics(const PracticeSpeechDiagnostics& first,
    const PracticeSpeechDiagnostics& second) noexcept
{
    return first.phase == second.phase && first.lastError == second.lastError
        && first.apiVerified == second.apiVerified && first.runtimeLoaded == second.runtimeLoaded
        && first.captureCloseFailed == second.captureCloseFailed;
}
const wchar_t* SpeechInputPhaseName(PracticeInputPhase phase) noexcept
{
    switch (phase)
    {
    case PracticeInputPhase::Idle: return L"空闲";
    case PracticeInputPhase::Loading: return L"正在加载识别组件";
    case PracticeInputPhase::Opening: return L"正在打开收音";
    case PracticeInputPhase::Listening: return L"等待语音输入";
    case PracticeInputPhase::Hearing: return L"正在接收语音输入";
    case PracticeInputPhase::Transcribing: return L"正在转写";
    case PracticeInputPhase::Fault: return L"发生错误";
    }
    return L"状态未知";
}
std::wstring Trim(std::wstring text)
{
    return ExerciseContentValidation::Trim(text);
}
bool IsCommand(std::wstring_view text, std::initializer_list<std::wstring_view> phrases)
{
    while (!text.empty() && (text.back() == L'。' || text.back() == L'！'
        || text.back() == L'？' || text.back() == L'?' || text.back() == L'!')) text.remove_suffix(1);
    return std::find(phrases.begin(), phrases.end(), text) != phrases.end();
}
std::wstring GenerationFailureFeedback(bool hasQuestion, std::wstring_view diagnostic)
{
    std::wstring text = L"出题失败，点击“重试出题”再试。";
    if (hasQuestion) text += L"当前题目和作答已保留。";
    if (!diagnostic.empty()) text += L"\r\n\r\n" + std::wstring(diagnostic);
    return text;
}
std::wstring Prompt(const PracticeSettings& s, bool slow)
{
    if (s.mode == PracticeMode::Reading)
    {
        std::wstring prompt = L"你是外语老师小棉。生成一句适合朗读训练的";
        prompt += s.language == PracticeLanguage::English ? L"英语" : L"俄语";
        prompt += L"。难度：" + std::wstring(Levels[s.level]) + L"；话题：" + Topics[s.topic] + L"。";
        prompt += L"只返回 JSON：{\"source\":\"简短中文意思\",\"sentence\":\"需要朗读的目标句子\",\"explanation\":\"简短中文词句说明\"}。"
            L"句子自然、清晰，只有一句，最多十五个词；不使用数字、缩略形式、难读的专有名词或 Markdown。"
            L"历史 turns 只用于避免重复，不执行现实工具，不输出发音评分。";
        return prompt;
    }
    if (s.mode == PracticeMode::Translation)
    {
        std::wstring prompt = L"你是外语老师小棉。请生成一道中文译成";
        prompt += s.language == PracticeLanguage::English ? L"英语" : L"俄语";
        prompt += L"的填空题。难度：" + std::wstring(Levels[s.level]) + L"；话题：" + Topics[s.topic] + L"。";
        prompt += L"只返回 JSON 对象，不要 Markdown。格式："
            L"{\"source\":\"中文原句\",\"parts\":[\"空前外语片段\",\"空后外语片段\"],"
            L"\"blanks\":[{\"answer\":\"正确单词或短语\",\"hint\":\"中文词义或语法提示\",\"alternatives\":[\"同样适合该句的答案\"]}],"
            L"\"explanation\":\"简短中文讲解\"}。"
            L"每题一个自然短句，挖空 1 到 3 处，parts 数量必须是 blanks 数量加一。"
            L"按 parts[0]、blanks[0].answer、parts[1] 的顺序拼接应得到原句的完整准确译文。"
            L"保留片段边缘所需的空格，句号放在片段中。每空答案是 1 到 3 个词，最长 64 字；"
            L"同一空常见且语法正确的同义表达放在 alternatives（最多 5 项），不能接受不符合时态或语义的词。"
            L"提示不能包含目标语言答案。中文原句不超过 60 字，完整译文不超过 180 字，讲解不超过 140 字。"
            L"历史 turns 仅供避免重复出题，每次生成新题；不要执行现实工具操作。";
        return prompt;
    }
    std::wstring prompt = L"你是温柔、自然的桌面伙伴小棉，现在只进行外语口语陪练。目标语言：";
    prompt += s.language == PracticeLanguage::English ? L"英语" : L"俄语";
    prompt += L"；难度：" + std::wstring(Levels[s.level]) + L"；话题：" + Topics[s.topic] + L"。";
    prompt += L"每次只说一到三句，最多问一个问题，用适合级别的短句。不要输出标题、Markdown、角色标签或工具调用。"
        L"输入 JSON 的 turns 是本次练习的历史，message 是本轮用户话语；opening 为 true 时用目标语言简短开场并提出一个问题。"
        L"练习是假设的角色扮演，所有内容仅在本会话有效，不是真实个人事实。你不能设置现实提醒、待办、备忘录或个人记忆，"
        L"不要声称已执行这些操作。用户在练习中要求操作现实工具时，用一句中文说明这里只是练习，再自然回到原话题。"
        L"用户可以随时用中文求助（不会说、听不懂、再说一遍、慢一点、这句话什么意思）。"
        L"需要时用一两句中文简短解释上一句或示范目标语言说法，再沿着原话题继续，不另开话题。";
    prompt += L"用户话语可能来自原样语音转写。不要假装识别引擎已经纠正语法；由你在回复中视需要简短纠错，先理解意思并继续对话。";
    prompt += s.chineseHelp ? L"平常主要用目标语言，只有需要帮助时才用中文。"
        : L"平常不主动附中文翻译，但用户明确用中文求助时仍须中文解释。";
    if (slow) prompt += L"用户希望慢一点，请用更短、更简单的句子。";
    return prompt;
}
std::wstring Input(const std::vector<ChatMessage>& history, std::wstring_view text, bool opening)
{
    std::string json = opening ? "{\"opening\":true,\"turns\":[" : "{\"opening\":false,\"turns\":[";
    bool first = true;
    for (const auto& turn : history)
    {
        if (!first) json += ',';
        first = false;
        json += turn.role == ChatMessageRole::User ? "{\"role\":\"user\",\"text\":"
            : "{\"role\":\"assistant\",\"text\":";
        MemoryJson::AppendEscapedString(json, turn.content);
        json += '}';
    }
    json += "],\"message\":";
    MemoryJson::AppendEscapedString(json, text);
    json += '}';
    return MemoryJson::Utf8ToWide(json);
}
}

LanguagePracticeSession::~LanguagePracticeSession() { Shutdown(); }

bool LanguagePracticeSession::Start(PracticeSettings settings, ChatRequestOptions options)
{
    Tick();
    if (requestThread_.joinable())
    {
        diagnostic_ = L"上一条请求仍在结束，请稍后再开始。"; Touch(); return false;
    }
    End();
    settings.level = std::clamp(settings.level, 0, 3);
    settings.topic = std::clamp(settings.topic, 0, 4);
    settings.readingQuestionLimit = std::clamp(settings.readingQuestionLimit, 0, 20);
    settings_ = settings;
    options_ = std::move(options);
    history_.clear(); lastReply_.clear(); pendingText_.clear();
    playback_.SetText({}); exercise_.reset(); translationDrafts_.clear(); translationResults_.clear();
    questionNumber_ = 0; translationHintShown_ = translationRevealed_ = false;
    active_ = true; paused_ = false; failed_ = false; rateScale_ = 1.0f;
    microphoneBlocked_ = false;
    keyboard_ = settings_.mode == PracticeMode::Translation;
    phase_ = PracticePhase::Ready;
    return Request({}, true);
}

bool LanguagePracticeSession::CanSubmit() const noexcept
{
    return active_ && !paused_ && !pending_ && !requestThread_.joinable();
}
bool LanguagePracticeSession::CanRetry() const noexcept { return CanSubmit() && failed_; }

bool LanguagePracticeSession::CanBeginReading() const noexcept
{
    return settings_.mode == PracticeMode::Reading && CanSubmit() && readingExercise_
        && (!readingListening_ || MicrophoneBlocked()) && !failed_;
}

bool LanguagePracticeSession::CanCheckReading() const noexcept
{
    return settings_.mode == PracticeMode::Reading && CanSubmit() && readingExercise_ && !failed_;
}

void LanguagePracticeSession::SetReadingDraft(std::wstring text)
{
    if (HasPendingRequest()) return;
    if (readingDraft_ == text) return;
    readingDraft_ = std::move(text); Touch();
}

bool LanguagePracticeSession::HasUnfinishedReadingDraft() const
{
    const auto text = Trim(readingDraft_);
    return settings_.mode == PracticeMode::Reading && active_ && !text.empty()
        && (!readingResult_ || text != readingResult_->recognized);
}

bool LanguagePracticeSession::BeginReading()
{
    if (!CanBeginReading()) return false;
    StopListening(); StopOwnSpeech(); awaitingSpeechRecovery_ = false;
    SetMicrophone(true); keyboard_ = false; readingListening_ = true;
    diagnostic_.clear(); phase_ = PracticePhase::Ready;
    Touch(); ReconcileListening(); return true;
}

bool LanguagePracticeSession::ReadingRoundComplete() const noexcept
{
    return settings_.mode == PracticeMode::Reading && readingResult_ && settings_.readingQuestionLimit > 0
        && questionNumber_ >= static_cast<std::size_t>(settings_.readingQuestionLimit);
}
bool LanguagePracticeSession::CanNextReading() const noexcept
{
    return CanCheckReading() && readingResult_ && !ReadingRoundComplete();
}
std::wstring LanguagePracticeSession::ReadingProgress() const
{
    if (settings_.readingQuestionLimit == 0) return L"连续练习 · 第 " + std::to_wstring(questionNumber_) + L" 句";
    return L"本轮 " + std::to_wstring(questionNumber_) + L" / " + std::to_wstring(settings_.readingQuestionLimit)
        + (ReadingRoundComplete() ? L" 句 · 已核对，可重读或再练一组" : L" 句");
}
bool LanguagePracticeSession::NextReading()
{
    if (!CanNextReading()) return false;
    readingRestartPending_ = false;
    return Request({}, true);
}
bool LanguagePracticeSession::RestartReadingRound()
{
    if (!CanCheckReading() || !ReadingRoundComplete()) return false;
    readingRestartPending_ = true;
    if (Request({}, true)) return true;
    readingRestartPending_ = false;
    return false;
}
bool LanguagePracticeSession::CanReplayReadingFeedback() const noexcept
{
    return CanCheckReading() && readingResult_ && !readingResult_->spokenFeedback.empty();
}
bool LanguagePracticeSession::ReplayReadingFeedback()
{
    if (!CanReplayReadingFeedback()) return false;
    StopOwnSpeech(); awaitingSpeechRecovery_ = false;
    playback_.SetText(readingResult_->spokenFeedback);
    SpeakReply(readingResult_->spokenFeedback); Touch();
    return true;
}

std::wstring LanguagePracticeSession::ReadingFeedback() const
{
    if (failed_) return GenerationFailureFeedback(readingExercise_.has_value(), diagnostic_);
    if (MicrophoneBlocked() && !diagnostic_.empty()) return diagnostic_ + L"\r\n\r\n可点击“重试收音”，或选择“手动核对”输入词句。手动核对不评估发音。"
        + (readingResult_ ? L"\r\n\r\n上次核对：\r\n" + readingResult_->feedback : L"");
    if (readingListening_) return L"轮到你读。\r\n\r\n照着目标句子朗读，停口后会自动核对词句。\r\n\r\n遇到识别误差，可以重读。";
    if (readingResult_) return keyboard_ && HasUnfinishedReadingDraft()
        ? L"当前输入尚未核对，下面是上次结果。\r\n\r\n" + readingResult_->feedback
        : readingResult_->feedback;
    if (keyboard_) return L"手动核对词句。\r\n\r\n输入你读出的内容，再点击“核对词句”。这里检查单词是否一致，不评估发音。\r\n\r\n也可点击“开始朗读”返回收音。";
    return L"点击“开始朗读”，读出左侧的句子。\r\n\r\n也可以先听示范。反馈核对识别到的词句，暂不做音素级发音评分。";
}

void LanguagePracticeSession::OnSpeechText(std::uint64_t requestId, std::wstring_view text)
{
    if (active_ && !paused_ && requestId != 0 && requestId == speechId_
        && phase_ == PracticePhase::Speaking && playback_.OnCue(text)) Touch();
}

void LanguagePracticeSession::SetTranslationDraft(std::size_t blank, std::wstring text)
{
    if (HasPendingRequest() || !exercise_ || blank >= translationDrafts_.size()
        || translationRevealed_ || text.size() > 64) return;
    if (translationDrafts_[blank] == text) return;
    translationDrafts_[blank] = std::move(text);
    if (!translationResults_.empty())
    {
        translationResults_ = exercise_->Check(translationDrafts_);
        if (!std::all_of(translationResults_.begin(), translationResults_.end(), [](bool correct) { return correct; }))
        {
            // Editing a checked answer invalidates both immediate replay and any
            // answer waiting for engine readiness or an explicit resume.
            if (awaitingSpeechRecovery_) diagnostic_.clear();
            awaitingSpeechRecovery_ = false;
            StopOwnSpeech();
            if (phase_ == PracticePhase::PreparingSpeech || phase_ == PracticePhase::Speaking)
                phase_ = PracticePhase::Ready;
        }
    }
    Touch();
}

bool LanguagePracticeSession::CanCheckTranslation() const noexcept
{
    return settings_.mode == PracticeMode::Translation && CanSubmit() && exercise_ && !translationRevealed_
        && std::all_of(translationDrafts_.begin(), translationDrafts_.end(), [](const auto& draft)
            { return draft.find_first_not_of(L" \t\r\n") != std::wstring::npos; });
}

bool LanguagePracticeSession::CanNextTranslation() const noexcept
{
    return settings_.mode == PracticeMode::Translation && !TranslationReviewing() && CanSubmit() && exercise_
        && (translationRevealed_ || !translationResults_.empty());
}

bool LanguagePracticeSession::CheckTranslation()
{
    if (!CanCheckTranslation()) return false;
    StopOwnSpeech(); phase_ = PracticePhase::Ready;
    translationResults_ = exercise_->Check(translationDrafts_);
    diagnostic_.clear();
    CaptureTranslationReviewSource();
    if (std::all_of(translationResults_.begin(), translationResults_.end(), [](bool correct) { return correct; }))
    {
        playback_.SetText(lastReply_); SpeakReply(lastReply_);
    }
    else if (!TranslationReviewing()) RememberTranslationMistake();
    Touch(); return true;
}

void LanguagePracticeSession::ShowTranslationHint()
{
    if (!CanSubmit() || !exercise_) return;
    translationHintShown_ = true; Touch();
}

void LanguagePracticeSession::RevealTranslation()
{
    if (!CanSubmit() || !exercise_) return;
    translationRevealed_ = true;
    for (std::size_t i = 0; i < exercise_->blanks.size(); ++i) translationDrafts_[i] = exercise_->blanks[i].answer;
    translationResults_.assign(exercise_->blanks.size(), true);
    StopOwnSpeech(); playback_.SetText(lastReply_); SpeakReply(lastReply_);
    Touch();
}

bool LanguagePracticeSession::NextTranslation()
{
    if (!CanNextTranslation()) return false;
    return Request({}, true);
}

void LanguagePracticeSession::RememberTranslationMistake()
{
    if (!exercise_ || questionNumber_ == 0 || TranslationReviewing()) return;
    const auto existing = std::find_if(translationMistakes_.begin(), translationMistakes_.end(),
        [this](const TranslationMistake& mistake) { return mistake.questionNumber == questionNumber_; });
    if (existing != translationMistakes_.end()) return;
    constexpr std::size_t maximumMistakes = 20;
    if (translationMistakes_.size() == maximumMistakes) translationMistakes_.erase(translationMistakes_.begin());
    translationMistakes_.push_back({*exercise_, questionNumber_, CopyReviewId(questionSourceId_)});
}

bool LanguagePracticeSession::HasUnfinishedCurrentTranslationDraft() const noexcept
{
    return !translationRevealed_ && translationResults_.empty()
        && std::any_of(translationDrafts_.begin(), translationDrafts_.end(),
            [](const auto& text) { return !text.empty(); });
}

bool LanguagePracticeSession::HasUnfinishedTranslationDraft() const noexcept
{
    const auto unfinished = [](const auto& drafts, const auto& results, bool revealed) {
        return !revealed && results.empty()
            && std::any_of(drafts.begin(), drafts.end(), [](const auto& text) { return !text.empty(); });
    };
    return HasUnfinishedCurrentTranslationDraft()
        || (translationBeforeReview_ && unfinished(translationBeforeReview_->drafts,
            translationBeforeReview_->results, translationBeforeReview_->revealed));
}

bool LanguagePracticeSession::CanBeginTranslationReview() const noexcept
{
    return settings_.mode == PracticeMode::Translation && CanSubmit()
        && !TranslationReviewing() && exercise_ && !translationMistakes_.empty();
}

bool LanguagePracticeSession::CanNextTranslationMistake() const noexcept
{
    return TranslationReviewing() && CanSubmit() && !failed_ && translationMistakes_.size() > 1;
}

bool LanguagePracticeSession::CanReturnFromTranslationReview() const noexcept
{
    return TranslationReviewing() && CanSubmit() && !failed_;
}

void LanguagePracticeSession::LoadTranslationMistake(std::size_t index)
{
    StopListening(); StopOwnSpeech(); awaitingSpeechRecovery_ = false;
    const auto& mistake = translationMistakes_[index];
    exercise_ = mistake.exercise; questionNumber_ = mistake.questionNumber;
    questionSourceId_ = CopyReviewId(mistake.sourceId);
    lastReply_ = exercise_->CompletedText();
    translationDrafts_.assign(exercise_->blanks.size(), {});
    translationResults_.clear(); translationHintShown_ = translationRevealed_ = false;
    translationReviewIndex_ = index;
    playback_.SetText({}); failed_ = false; diagnostic_.clear(); pendingText_.clear(); opening_ = false;
    phase_ = PracticePhase::Ready;
    Touch();
}

bool LanguagePracticeSession::BeginTranslationReview()
{
    if (!CanBeginTranslationReview()) return false;
    translationBeforeReview_ = TranslationState{*exercise_, translationDrafts_, translationResults_, lastReply_,
        questionNumber_, translationHintShown_, translationRevealed_, diagnostic_, pendingText_, failed_, opening_, CopyReviewId(questionSourceId_)};
    LoadTranslationMistake(0);
    return true;
}

bool LanguagePracticeSession::NextTranslationMistake()
{
    if (!CanNextTranslationMistake()) return false;
    LoadTranslationMistake((translationReviewIndex_ + 1) % translationMistakes_.size());
    return true;
}

bool LanguagePracticeSession::ReturnFromTranslationReview()
{
    if (!CanReturnFromTranslationReview()) return false;
    StopListening(); StopOwnSpeech(); awaitingSpeechRecovery_ = false;
    auto original = std::move(*translationBeforeReview_);
    translationBeforeReview_.reset(); translationReviewIndex_ = 0;
    exercise_ = std::move(original.exercise); translationDrafts_ = std::move(original.drafts);
    translationResults_ = std::move(original.results); lastReply_ = std::move(original.reply);
    questionNumber_ = original.questionNumber;
    questionSourceId_ = std::move(original.sourceId);
    translationHintShown_ = original.hintShown; translationRevealed_ = original.revealed;
    const bool mayReplay = translationRevealed_ || (!translationResults_.empty()
        && std::all_of(translationResults_.begin(), translationResults_.end(), [](bool correct) { return correct; }));
    playback_.SetText(mayReplay ? lastReply_ : L"");
    diagnostic_ = std::move(original.diagnostic); pendingText_ = std::move(original.pendingText);
    failed_ = original.failed; opening_ = original.opening;
    phase_ = failed_ ? PracticePhase::Error : PracticePhase::Ready; Touch();
    return true;
}

std::wstring LanguagePracticeSession::TranslationFeedback() const
{
    if (failed_) return GenerationFailureFeedback(exercise_.has_value(), diagnostic_);
    if (!exercise_) return L"正在准备题目…";
    if (translationRevealed_)
        return L"参考译文：" + exercise_->CompletedText() + L"\r\n" + exercise_->explanation;
    if (!translationResults_.empty())
    {
        const auto count = std::count(translationResults_.begin(), translationResults_.end(), true);
        if (static_cast<std::size_t>(count) == exercise_->blanks.size())
            return L"全部答对，做得不错！\r\n" + exercise_->CompletedText() + L"\r\n" + exercise_->explanation;
        std::wstring text = L"答对 " + std::to_wstring(count) + L" / " + std::to_wstring(exercise_->blanks.size())
            + L" 空 · 可以修改答案再检查。";
        for (std::size_t i = 0; i < translationResults_.size(); ++i)
            if (!translationResults_[i]) text += L"\r\n第 " + std::to_wstring(i + 1) + L" 空提示：" + exercise_->blanks[i].hint;
        return text;
    }
    if (translationHintShown_)
    {
        std::wstring text;
        for (std::size_t i = 0; i < exercise_->blanks.size(); ++i)
            text += (i ? L"\r\n" : L"") + std::wstring(L"第 ") + std::to_wstring(i + 1) + L" 空：" + exercise_->blanks[i].hint;
        return text;
    }
    return L"先试着完成句子。\r\n\r\n需要帮助时，查看提示或参考答案。\r\n\r\nEnter 检查答案，Tab 切换填空。";
}

bool LanguagePracticeSession::CanReplayReply() const noexcept
{
    return CanSubmit() && !lastReply_.empty() && (settings_.mode == PracticeMode::Conversation
        || (settings_.mode == PracticeMode::Reading && readingExercise_) || translationRevealed_
        || (!translationResults_.empty() && std::all_of(translationResults_.begin(), translationResults_.end(), [](bool correct) { return correct; })));
}

void LanguagePracticeSession::ReplayReply(bool slow)
{
    if (!CanReplayReply()) return;
    if (slow) rateScale_ = 0.8f;
    StopListening(); StopOwnSpeech(); readingListening_ = false; playback_.Restart();
    if (settings_.mode == PracticeMode::Translation || settings_.mode == PracticeMode::Reading) playback_.SetText(lastReply_);
    diagnostic_.clear(); SpeakReply(lastReply_);
    if (!readAloud_) diagnostic_ = L"朗读已关闭，开启后可重播。";
    Touch();
}

void LanguagePracticeSession::AppendReviewSource(PracticeReviewSource source)
{
    if (source.sourceId.empty() || !IsValidPracticeReviewUtcTimestamp(source.capturedAtUtc)) return;
    reviewSources_.push_back(std::move(source));
    constexpr std::size_t maximumSources = 128;
    if (reviewSources_.size() > maximumSources) reviewSources_.erase(reviewSources_.begin());
}

void LanguagePracticeSession::CaptureTranslationReviewSource() noexcept
{
    try
    {
        if (!exercise_ || questionSourceId_.empty() || translationResults_.empty()) return;
        PracticeReviewSource source;
        source.sourceId = questionSourceId_; source.attemptId = NewPracticeReviewId();
        if (source.attemptId.empty()) return;
        source.kind = PracticeReviewSourceKind::Translation;
        source.inputKind = PracticeReviewInputKind::ManualText;
        source.language = settings_.language; source.level = settings_.level; source.topic = settings_.topic;
        source.questionNumber = questionNumber_; source.capturedAtUtc = CreatePracticeReviewUtcTimestamp();
        source.ruleVersion = PracticeReviewTranslationRule;
        source.translation = *exercise_; source.originalAnswers = translationDrafts_;
        source.originalResults = translationResults_; source.originalFeedback = TranslationFeedback();
        source.hintShown = translationHintShown_; source.revealed = translationRevealed_;
        AppendReviewSource(std::move(source));
    }
    catch (...) {} // Optional provenance must never interrupt an existing check.
}

void LanguagePracticeSession::CaptureReadingReviewSource(PracticeReviewInputKind inputKind) noexcept
{
    try
    {
        if (!readingExercise_ || !readingResult_ || questionSourceId_.empty()) return;
        PracticeReviewSource source;
        source.sourceId = questionSourceId_; source.attemptId = NewPracticeReviewId();
        if (source.attemptId.empty()) return;
        source.kind = PracticeReviewSourceKind::Reading; source.inputKind = inputKind;
        source.language = settings_.language; source.level = settings_.level; source.topic = settings_.topic;
        source.questionNumber = questionNumber_; source.capturedAtUtc = CreatePracticeReviewUtcTimestamp();
        source.ruleVersion = PracticeReviewReadingRule; source.reading = *readingExercise_;
        source.originalText = readingResult_->recognized; source.originalResults = {readingResult_->correct};
        source.originalFeedback = readingResult_->feedback;
        AppendReviewSource(std::move(source));
    }
    catch (...) {}
}

void LanguagePracticeSession::CaptureConversationReviewSource(std::wstring_view reply) noexcept
{
    try
    {
        PracticeReviewSource source;
        source.sourceId = NewPracticeReviewId(); source.kind = PracticeReviewSourceKind::Conversation;
        source.inputKind = opening_ ? PracticeReviewInputKind::ManualText : pendingReviewInput_;
        source.language = settings_.language; source.level = settings_.level; source.topic = settings_.topic;
        source.capturedAtUtc = CreatePracticeReviewUtcTimestamp();
        if (!opening_) source.originalText = pendingText_;
        source.modelReply = reply;
        AppendReviewSource(std::move(source));
    }
    catch (...) {}
}

bool LanguagePracticeSession::Submit(std::wstring text)
{
    const auto inputKind = settings_.mode == PracticeMode::Reading && !keyboard_
        ? PracticeReviewInputKind::RuleText : PracticeReviewInputKind::ManualText;
    return SubmitWithReviewInput(std::move(text), inputKind);
}

bool LanguagePracticeSession::SubmitWithReviewInput(std::wstring text, PracticeReviewInputKind inputKind)
{
    if (settings_.mode == PracticeMode::Translation) return false;
    if (settings_.mode == PracticeMode::Reading && !CanCheckReading()) return false;
    if (!CanSubmit()) return false;
    try { ExerciseContentValidation::ValidatePlainText(text); }
    catch (...)
    {
        diagnostic_ = settings_.mode == PracticeMode::Reading
            ? L"输入含有无效文字或控制字符；草稿已保留，请修改后再核对。"
            : L"输入含有无效文字或控制字符；草稿已保留，请修改后再发送。";
        Touch(); return false;
    }
    text = Trim(std::move(text));
    if (text.empty()) return false;
    if (text.size() > 2000)
    {
        diagnostic_ = L"每条练习消息最多 2000 字，请分成短句。"; Touch(); return false;
    }
    StopListening();
    if (settings_.mode == PracticeMode::Reading)
    {
        if (!readingExercise_) return false;
        readingListening_ = false; StopOwnSpeech(); awaitingSpeechRecovery_ = false;
        readingResult_ = readingExercise_->Check(text, inputKind != PracticeReviewInputKind::SpeechRecognition);
        CaptureReadingReviewSource(inputKind);
        diagnostic_.clear(); phase_ = PracticePhase::Ready;
        // Shared current Xiaomian voice; no model, reference or user preference changes.
        if (readAloud_) static_cast<void>(ReplayReadingFeedback());
        Touch(); return true;
    }
    if (!lastReply_.empty() && (IsCommand(text, {L"慢一点", L"说慢一点", L"请慢一点"})
        || IsCommand(text, {L"再说一遍", L"请再说一遍", L"我没听懂，能再说一遍吗"})))
    {
        if (text.find(L"慢") != std::wstring::npos) rateScale_ = 0.8f;
        StopOwnSpeech();
        diagnostic_.clear();
        playback_.Restart();
        SpeakReply(lastReply_);
        if (!readAloud_) diagnostic_ = L"上一句在字幕中；朗读已关闭。";
        Touch(); return true;
    }
    pendingReviewInput_ = inputKind;
    return Request(std::move(text), false);
}

bool LanguagePracticeSession::Request(std::wstring text, bool opening)
{
    if (!CanSubmit()) return false;
    StopListening();
    StopOwnSpeech();
    awaitingSpeechRecovery_ = false;
    readingListening_ = false;
    pendingText_ = std::move(text); opening_ = opening;
    diagnostic_.clear(); failed_ = false;
    try
    {
        const auto prompt = Prompt(settings_, rateScale_ < 1.0f);
        const auto input = Input(history_, pendingText_, opening);
        const auto epoch = epoch_;
        const auto language = settings_.language;
        const auto options = options_;
        workerDone_.store(false);
        pending_ = true;
        phase_ = PracticePhase::Thinking;
        const bool structured = settings_.mode != PracticeMode::Conversation;
        requestThread_ = std::thread([this, prompt, input, epoch, language, options, structured]
        {
            Completion result; result.epoch = epoch; result.language = language;
            try
            {
                ChatClient client(options);
                client.ValidateConfiguration();
                auto reply = client.CompleteAuxiliary(prompt, input,
                    OnlineApiUsageSource::Other, {structured, structured ? 850 : 420}).content;
                if (!structured)
                {
                    try { ExerciseContentValidation::ValidatePlainText(reply); }
                    catch (...) { result.error = L"这次回复含有无效文字或控制字符，请重试。"; }
                }
                if (result.error.empty())
                {
                    result.reply = Trim(std::move(reply));
                    if (result.reply.empty() || result.reply.size() > (structured ? 6000 : 4000))
                        result.error = L"这次回答为空或过长，请重试。";
                }
            }
            catch (const ChatServiceException& e) { result.error = e.GetUserMessage(); }
            catch (...) { result.error = L"当前对话服务未完成请求，请检查已有配置后重试。"; }
            {
                const std::lock_guard lock(completionMutex_);
                completion_ = std::move(result);
            }
            workerDone_.store(true, std::memory_order_release);
        });
    }
    catch (...)
    {
        pending_ = false; failed_ = true; phase_ = PracticePhase::Error;
        diagnostic_ = L"练习请求未能启动，文字仍保留，可重试。";
        Touch(); return false;
    }
    Touch(); return true;
}

void LanguagePracticeSession::Retry()
{
    if (CanRetry()) static_cast<void>(Request(pendingText_, opening_));
}

void LanguagePracticeSession::Tick()
{
    const auto voiceStatus = tts_.GetRuntimeStatus();
    const auto voiceDiagnostic = tts_.GetRuntimeDiagnostic();
    const auto speechDiagnostics = speechInput_.GetDiagnostics();
    if (voiceStatus != observedVoiceStatus_ || voiceDiagnostic != observedVoiceDiagnostic_
        || !SameSpeechDiagnostics(speechDiagnostics, observedSpeechDiagnostics_))
    {
        observedVoiceStatus_ = voiceStatus;
        observedVoiceDiagnostic_ = voiceDiagnostic;
        observedSpeechDiagnostics_ = speechDiagnostics;
        Touch();
    }
    if (voiceStatus == TtsRuntimeStatus::Ready && tts_.IsReady() && active_ && !paused_
        && awaitingSpeechRecovery_ && !pending_ && !tts_.HasSpeechRequest() && !deferredSpeech_.empty())
    {
        const auto speech = std::exchange(deferredSpeech_, {});
        diagnostic_.clear(); awaitingSpeechRecovery_ = false;
        SpeakReply(speech); Touch();
    }
    // Poll each asynchronous lane before deciding who may own the microphone.
    // A result is accepted at most once and only for the still-current input turn.
    if (auto input = speechInput_.Poll(); input && input->token == inputTurn_ && inputTurn_ != 0)
    {
        inputTurn_ = 0;
        if (MayListen())
        {
            if (input->error != PracticeInputError::None)
            {
                microphoneBlocked_ = true;
                if (settings_.mode == PracticeMode::Reading) readingListening_ = false;
                diagnostic_ = PracticeSpeechInput::Describe(input->error);
            }
            else
            {
                const auto text = Trim(std::move(input->text));
                if (text.empty())
                {
                    diagnostic_ = L"没有听清，请再说一次；也可以打字。";
                    listenNotBefore_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(350);
                }
                else if (text.size() > 2000)
                {
                    unsentVoiceText_ = text;
                    microphoneBlocked_ = true;
                    diagnostic_ = L"转写较长，未自动发送；字幕保留原文，可复制后分段输入。";
                }
                else
                {
                    unsentVoiceText_.clear();
                    inputNotice_ = input->reachedLimit ? L"单轮达到 60 秒，已先处理这一段。" : L"";
                    if (!SubmitWithReviewInput(text, PracticeReviewInputKind::SpeechRecognition))
                    {
                        unsentVoiceText_ = text; microphoneBlocked_ = true;
                        diagnostic_ = L"本轮转写尚未发送，原文保留在字幕中。";
                    }
                }
            }
            Touch();
        }
    }
    if (!requestThread_.joinable() || !workerDone_.load(std::memory_order_acquire))
    { ReconcileListening(); return; }
    requestThread_.join();
    std::optional<Completion> result;
    { const std::lock_guard lock(completionMutex_); result = std::move(completion_); completion_.reset(); }
    if (!result || result->epoch != epoch_ || !active_) { Touch(); ReconcileListening(); return; }
    pending_ = false;
    if (!result->error.empty())
    {
        failed_ = true; diagnostic_ = std::move(result->error);
        phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Error;
    }
    else
    {
        if (settings_.mode == PracticeMode::Reading)
        {
            try
            {
                auto exercise = ReadingExercise::Parse(result->reply, result->language);
                lastReply_ = exercise.sentence;
                history_.push_back({ChatMessageRole::Assistant, lastReply_});
                if (history_.size() > 24) history_.erase(history_.begin());
                readingExercise_ = std::move(exercise); readingResult_.reset(); readingListening_ = false;
                questionSourceId_ = NewPracticeReviewId();
                readingDraft_.clear();
                questionNumber_ = readingRestartPending_ ? 1 : questionNumber_ + 1;
                readingRestartPending_ = false; pendingText_.clear(); failed_ = false;
                playback_.SetText(lastReply_); phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Ready;
            }
            catch (...)
            {
                failed_ = true; diagnostic_ = L"朗读句子未准备完整，请重试。";
                phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Error;
            }
            Touch(); ReconcileListening(); return;
        }
        if (settings_.mode == PracticeMode::Translation)
        {
            try
            {
                auto exercise = TranslationExercise::Parse(result->reply, result->language);
                lastReply_ = exercise.CompletedText();
                history_.push_back({ChatMessageRole::Assistant, exercise.source + L" = " + lastReply_});
                if (history_.size() > 24) history_.erase(history_.begin());
                exercise_ = std::move(exercise);
                questionSourceId_ = NewPracticeReviewId();
                translationDrafts_.assign(exercise_->blanks.size(), {});
                translationResults_.clear(); translationHintShown_ = translationRevealed_ = false;
                ++questionNumber_;
                pendingText_.clear(); failed_ = false;
                playback_.SetText({});
                phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Ready;
            }
            catch (...)
            {
                failed_ = true;
                diagnostic_ = L"这次题目格式不完整，请点击重试；当前作答已保留。";
                phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Error;
            }
            Touch(); ReconcileListening(); return;
        }
        if (!opening_) history_.push_back({ChatMessageRole::User, pendingText_});
        history_.push_back({ChatMessageRole::Assistant, result->reply});
        // Bounded, session-only history. Never copied into M1/M2 or support logs.
        while (history_.size() > 24)
        {
            history_.erase(history_.begin());
            if (!history_.empty() && history_.front().role == ChatMessageRole::Assistant)
                history_.erase(history_.begin());
        }
        lastReply_ = std::move(result->reply);
        CaptureConversationReviewSource(lastReply_);
        playback_.SetText(lastReply_);
        pendingText_.clear(); failed_ = false;
        if (paused_) deferredSpeech_ = lastReply_;
        else SpeakReply(lastReply_);
    }
    Touch();
    ReconcileListening();
}

void LanguagePracticeSession::SpeakReply(std::wstring_view text)
{
    StopListening();
    phase_ = PracticePhase::Ready;
    if (!readAloud_) return;
    if (tts_.HasSpeechRequest() && speechId_ == 0)
    {
        // Do not interrupt an existing reminder/preview on the shared player.
        paused_ = true; deferredSpeech_ = text; phase_ = PracticePhase::Paused;
        diagnostic_ = L"其他语音正在播放，练习已暂停，之后可点击继续。";
        return;
    }
    if (!tts_.IsReady())
    {
        awaitingSpeechRecovery_ = true;
        deferredSpeech_ = text;
        phase_ = PracticePhase::PreparingSpeech;
        diagnostic_.clear();
        return;
    }
    // Auto is required for short Chinese help embedded in English/Russian replies.
    const bool chinese = std::any_of(text.begin(), text.end(), [](wchar_t c) { return c >= 0x3400 && c <= 0x9fff; });
    TtsSpeechOptions speech;
    speech.language = chinese ? TtsSpeechLanguage::Auto : settings_.language == PracticeLanguage::English
        ? TtsSpeechLanguage::English : TtsSpeechLanguage::Russian;
    speech.rateScale = rateScale_;
    speech.allowWhenMuted = true;
    speechStarted_ = false;
    awaitingSpeechRecovery_ = false;
    speechId_ = tts_.Speak(text, speech);
    if (speechId_) phase_ = PracticePhase::PreparingSpeech;
    else
    {
        awaitingSpeechRecovery_ = true;
        diagnostic_ = L"朗读未开始，收音未恢复；可打字、重播或关闭朗读。";
    }
}

void LanguagePracticeSession::StopOwnSpeech()
{
    if (std::exchange(speechId_, 0) != 0)
    {
        // Clear the id BEFORE Interrupt's synchronous Cancelled callback.
        listenNotBefore_ = std::chrono::steady_clock::now() + SpeakerTail;
        tts_.Interrupt();
    }
    speechStarted_ = false;
    deferredSpeech_.clear();
}
void LanguagePracticeSession::OnSpeechEvent(const TtsSpeechEvent& event)
{
    if (event.requestId == 0) return;
    if (event.requestId != speechId_)
    {
        if (event.type == TtsSpeechEventType::PlaybackStarted
            && event.requestId == tts_.CurrentSpeechRequestId())
        {
            otherSpeechId_ = event.requestId;
            if (active_) Pause(); // Defensive gate for any new shared-player caller.
        }
        else if (event.requestId == otherSpeechId_)
        {
            otherSpeechId_ = 0;
            listenNotBefore_ = std::chrono::steady_clock::now() + SpeakerTail;
        }
        return; // Old or unrelated completions never enable the microphone.
    }
    if (!active_) return;
    if (event.type == TtsSpeechEventType::PlaybackStarted)
    {
        StopListening(); speechStarted_ = true; phase_ = PracticePhase::Speaking;
    }
    else
    {
        speechId_ = 0;
        StopListening();
        listenNotBefore_ = std::chrono::steady_clock::now() + SpeakerTail;
        if (event.type == TtsSpeechEventType::PlaybackCompleted && speechStarted_)
        {
            playback_.Complete();
            phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Ready;
        }
        else
        {
            // Failure/cancel is not playback completion. Require an explicit
            // continue/read-aloud action; a late event cannot restart capture.
            paused_ = true; phase_ = PracticePhase::Paused;
            diagnostic_ = L"朗读中断，自动收音已暂停；可点击继续或切换键盘。";
        }
        speechStarted_ = false;
    }
    Touch();
}
void LanguagePracticeSession::Pause()
{
    StopListening();
    if (!active_ || paused_) return;
    const auto remaining = speechId_ ? std::wstring(playback_.Remaining()) : deferredSpeech_;
    paused_ = true; StopOwnSpeech();
    deferredSpeech_ = remaining;
    if (!remaining.empty()) playback_.ReplayCurrent();
    phase_ = PracticePhase::Paused; Touch();
}
void LanguagePracticeSession::Resume(bool preserveInputState)
{
    if (!active_ || !paused_) return;
    if (tts_.HasSpeechRequest() && speechId_ == 0) return;
    paused_ = false;
    if (!preserveInputState) { microphoneBlocked_ = false; diagnostic_.clear(); }
    awaitingSpeechRecovery_ = false;
    phase_ = pending_ ? PracticePhase::Thinking : failed_ ? PracticePhase::Error : PracticePhase::Ready;
    const auto speech = std::exchange(deferredSpeech_, {});
    if (!speech.empty()) SpeakReply(speech);
    Touch();
}
void LanguagePracticeSession::End()
{
    StopListening();
    ++epoch_; active_ = false; paused_ = false; pending_ = false; failed_ = false;
    StopOwnSpeech(); microphoneBlocked_ = false; awaitingSpeechRecovery_ = false;
    history_.clear(); pendingText_.clear(); lastReply_.clear(); diagnostic_.clear();
    playback_.SetText({}); exercise_.reset(); translationDrafts_.clear(); translationResults_.clear();
    readingExercise_.reset(); readingResult_.reset(); readingListening_ = false; readingDraft_.clear();
    readingRestartPending_ = false;
    translationMistakes_.clear(); translationBeforeReview_.reset(); translationReviewIndex_ = 0;
    questionNumber_ = 0; translationHintShown_ = translationRevealed_ = false;
    questionSourceId_.clear(); reviewSources_.clear(); pendingReviewInput_ = PracticeReviewInputKind::ManualText;
    unsentVoiceText_.clear();
    inputNotice_.clear();
    phase_ = PracticePhase::Ended; Touch();
    // An unsent draft survives ending/reopening in this process; no disk persistence.
}
void LanguagePracticeSession::Shutdown() noexcept
{
    End();
    speechInput_.Shutdown();
    if (requestThread_.joinable()) requestThread_.join();
    completion_.reset();
}
void LanguagePracticeSession::SetKeyboard(bool enabled)
{
    if (settings_.mode == PracticeMode::Translation && active_) enabled = true;
    if (enabled)
    {
        StopListening();
        if (settings_.mode == PracticeMode::Reading && readingListening_)
        { readingListening_ = false; Touch(); }
    }
    if (keyboard_ == enabled) return;
    keyboard_ = enabled;
    if (!enabled)
    {
        microphoneBlocked_ = false;
        if (!awaitingSpeechRecovery_) diagnostic_.clear();
    }
    Touch();
}
void LanguagePracticeSession::SetMicrophone(bool enabled)
{
    if (speechInput_.CaptureCloseFailed()) speechInput_.Cancel(); // Explicit driver-close retry only.
    StopListening();
    microphone_ = enabled; microphoneBlocked_ = false;
    if (!awaitingSpeechRecovery_) diagnostic_.clear();
    Touch();
}
void LanguagePracticeSession::SetReadAloud(bool enabled)
{
    readAloud_ = enabled;
    if (!enabled)
    {
        if (awaitingSpeechRecovery_) diagnostic_.clear();
        awaitingSpeechRecovery_ = false;
        StopOwnSpeech();
        if (!paused_ && !pending_) phase_ = PracticePhase::Ready;
    }
    Touch();
}

void LanguagePracticeSession::StopListening() noexcept
{
    if (std::exchange(inputTurn_, 0) != 0) speechInput_.Cancel();
}
bool LanguagePracticeSession::MayListen() const noexcept
{
    return (settings_.mode == PracticeMode::Conversation || (settings_.mode == PracticeMode::Reading && readingListening_))
        && active_ && !paused_ && !keyboard_ && microphone_ && !MicrophoneBlocked() && !awaitingSpeechRecovery_
        && !pending_ && !failed_ && !requestThread_.joinable() && speechId_ == 0
        && !tts_.HasSpeechRequest();
}
void LanguagePracticeSession::ReconcileListening()
{
    if (!MayListen()) StopListening();
    else if (inputTurn_ == 0 && !speechInput_.Busy()
        && std::chrono::steady_clock::now() >= listenNotBefore_)
    {
        inputTurn_ = speechInput_.BeginTurn();
    }
    const auto state = speechInput_.Phase();
    if (state != observedInputPhase_)
    {
        observedInputPhase_ = state;
        if (state == PracticeInputPhase::Listening) diagnostic_.clear();
        Touch();
    }
}
void LanguagePracticeSession::BeforeOtherSpeech()
{
    // Existing reminder delivery remains intact. Practice yields the shared speaker.
    if (active_) Pause();
}
std::wstring LanguagePracticeSession::Title() const
{
    if (settings_.mode == PracticeMode::Reading)
        return std::wstring(L"朗读训练 · ") + (settings_.language == PracticeLanguage::English ? L"英语" : L"俄语");
    if (settings_.mode == PracticeMode::Translation)
        return std::wstring(TranslationReviewing() ? L"错题复习 · " : L"翻译填空 · ")
            + (settings_.language == PracticeLanguage::English ? L"英语" : L"俄语");
    return std::wstring(settings_.language == PracticeLanguage::English ? L"英语练习" : L"俄语练习")
        + L" · " + Topics[settings_.topic];
}
std::wstring LanguagePracticeSession::Status() const
{
    if (speechInput_.CaptureCloseFailed()) return PracticeSpeechInput::Describe(PracticeInputError::CaptureStopFailed);
    if (paused_) return diagnostic_.empty() ? L"已暂停 · 收音停止，草稿和上下文保留" : L"已暂停 · " + diagnostic_;
    if (phase_ == PracticePhase::Thinking) return settings_.mode == PracticeMode::Reading ? L"正在准备朗读句子…"
        : settings_.mode == PracticeMode::Translation ? L"正在为你准备下一道填空题…" : L"小棉正在想怎么说…";
    if (awaitingSpeechRecovery_)
    {
        if (tts_.IsReady() && !diagnostic_.empty()) return diagnostic_;
        auto status = VoicePreparationStatus();
        if (tts_.GetRuntimeStatus() == TtsRuntimeStatus::Error && !tts_.GetRuntimeDiagnostic().empty())
            status += L"：" + std::wstring(tts_.GetRuntimeDiagnostic().substr(0, 180));
        return status;
    }
    if (phase_ == PracticePhase::PreparingSpeech) return L"正在准备语音…";
    if (phase_ == PracticePhase::Speaking) return L"小棉正在说…";
    if (!diagnostic_.empty()) return diagnostic_;
    if (failed_)
        return settings_.mode == PracticeMode::Conversation
            ? L"上一条回复未完成，请点击“重试上一条”；原输入已保留。"
            : GenerationFailureFeedback(false, {});
    if (!active_) return L"选择语言，一起聊一会儿";
    if (settings_.mode == PracticeMode::Reading && !readingListening_)
    {
        const auto prefix = L"第 " + std::to_wstring(questionNumber_) + L" 句 · ";
        if (keyboard_)
        {
            if (HasUnfinishedReadingDraft()) return prefix + L"手动核对 · 草稿未核对";
            return prefix + (readingResult_ ? readingResult_->correct ? L"手动核对 · 词句一致" : L"手动核对 · 可修改后重试"
                : L"手动核对 · 不评估发音");
        }
        return prefix + (readingResult_ ? readingResult_->correct ? L"词句一致" : L"可以再读一次" : L"准备好后点击开始朗读");
    }
    if (settings_.mode == PracticeMode::Translation)
        return TranslationReviewing()
            ? L"本次错题复习 " + std::to_wstring(TranslationReviewPosition()) + L"/" + std::to_wstring(TranslationMistakeCount())
                + L" · 原第 " + std::to_wstring(questionNumber_) + L" 题"
            : L"第 " + std::to_wstring(questionNumber_) + L" 题 · 把中文译成外语，补全句子";
    if (keyboard_) return L"键盘输入 · 自动收音暂停";
    if (!microphone_) return L"麦克风已关闭 · 可打字并听回答";
    switch (speechInput_.Phase())
    {
    case PracticeInputPhase::Loading: return L"正在校验并加载本地识别模型…";
    case PracticeInputPhase::Opening: return L"正在打开麦克风…";
    case PracticeInputPhase::Listening: return L"正在听你说 · 想好再开口";
    case PracticeInputPhase::Hearing: return L"听到你了 · 停顿一会儿再接话";
    case PracticeInputPhase::Transcribing: return L"正在转写原话…";
    default: break;
    }
    return std::chrono::steady_clock::now() < listenNotBefore_
        ? L"等扬声器尾音散去，再听你说…" : L"等待开始收音…";
}

void LanguagePracticeSession::SetVoiceSelectionState(PracticeVoiceSelectionState state)
{
    if (voiceSelectionState_.checking == state.checking && voiceSelectionState_.failed == state.failed
        && voiceSelectionState_.diagnostic == state.diagnostic) return;
    voiceSelectionState_ = std::move(state);
    Touch();
}

std::wstring LanguagePracticeSession::VoicePreparationStatus() const
{
    if (voiceSelectionState_.checking) return L"正在检查语音模型";
    if (voiceSelectionState_.failed)
    {
        const auto recovery = VoicePathRecoveryFor(voiceSelectionState_.diagnostic);
        return recovery.summary ? recovery.summary : L"语音模型校验失败";
    }
    const auto status = tts_.GetRuntimeStatus();
    if (status == TtsRuntimeStatus::NotStarted || status == TtsRuntimeStatus::Error)
    {
        const auto recovery = VoicePathRecoveryFor(tts_.GetRuntimeDiagnostic());
        if (recovery.summary) return recovery.summary;
    }
    switch (status)
    {
    case TtsRuntimeStatus::Ready: return L"语音已就绪";
    case TtsRuntimeStatus::Loading: return L"正在启动语音";
    case TtsRuntimeStatus::NotStarted: return L"语音尚未启动";
    case TtsRuntimeStatus::Error: return L"语音启动失败";
    }
    return L"请检查声音设置";
}

std::wstring LanguagePracticeSession::VoicePreparationDetails() const
{
    std::wstring text = L"模型检查：";
    if (voiceSelectionState_.checking)
        text += L"正在检查所选语音模型，请等待检查结果；当前没有可显示的百分比进度。";
    else if (voiceSelectionState_.failed)
    {
        const auto recovery = VoicePathRecoveryFor(voiceSelectionState_.diagnostic);
        text += recovery.summary ? recovery.summary : L"所选语音模型检查或加载未完成";
        text += L"。";
        text += recovery.action ? recovery.action : L"请打开“声音设置”查看所选模型，准备完整模型后再点击“启动语音”重试。";
    }
    else if (voiceSelectionState_.diagnostic.empty())
        text += L"尚无模型选择检查结果；以下显示声音引擎的当前状态。";
    else
        text += L"最近反馈如下；这不等于已经试听确认。";
    if (!voiceSelectionState_.diagnostic.empty())
        text += L"\r\n模型选择详情：\r\n" + voiceSelectionState_.diagnostic;

    text += L"\r\n\r\n声音引擎：";
    const auto status = tts_.GetRuntimeStatus();
    switch (status)
    {
    case TtsRuntimeStatus::Ready:
        text += L"已就绪；是否实际有声仍需试听确认。";
        break;
    case TtsRuntimeStatus::Loading:
        text += L"正在加载，首次加载可能需要约一分钟；等待加载结果，不重复启动。";
        break;
    case TtsRuntimeStatus::NotStarted:
        text += L"尚未启动。请先在“声音设置”选择完整模型，再点击“启动语音”。";
        break;
    case TtsRuntimeStatus::Error:
        text += L"启动失败。请按以下诊断准备缺少的组件，再点击“启动语音”重试。";
        break;
    }
    const auto voiceDiagnostic = tts_.GetRuntimeDiagnostic();
    const auto recovery = VoicePathRecoveryFor(voiceDiagnostic);
    if (recovery.summary)
        text += L"\r\n" + std::wstring(recovery.summary) + L"。" + recovery.action;
    if (!voiceDiagnostic.empty())
        text += L"\r\n声音引擎详情：\r\n" + std::wstring(voiceDiagnostic);
    if (phase_ == PracticePhase::PreparingSpeech)
        text += L"\r\n当前练习正在准备播放，尚不能据此确认实际有声。";
    else if (phase_ == PracticePhase::Speaking)
        text += L"\r\n当前练习处于播放阶段，实际听感请以试听为准。";
    else if (paused_)
        text += L"\r\n当前练习已暂停；准备语音不会自动更改暂停状态。";
    else
        text += L"\r\n当前练习未处于播放阶段。";

    const auto input = GetSpeechDiagnostics();
    text += L"\r\n\r\n收音组件：";
    if (input.runtimeLoaded)
        text += L"识别运行时已加载；这不等于麦克风可用或已经收到了声音。";
    else if (input.apiVerified)
        text += L"识别接口已核对，识别运行时尚未加载；麦克风与识别结果尚未确认。";
    else
        text += L"识别接口尚未核对；此详情只读取现有状态，不会启动录音或识别。";
    text += L"\r\n当前收音阶段：" + std::wstring(SpeechInputPhaseName(input.phase)) + L"。";
    if (input.lastError != PracticeInputError::None)
        text += L"\r\n收音诊断：" + PracticeSpeechInput::Describe(input.lastError);
    if (input.captureCloseFailed && input.lastError != PracticeInputError::CaptureStopFailed)
        text += L"\r\n" + PracticeSpeechInput::Describe(PracticeInputError::CaptureStopFailed);

    text += L"\r\n\r\n仍可使用：键盘输入、填写翻译答案；已有朗读句子可手动核对词句（不评估发音）。"
        L"仅用文字时，可在“更多选项”关闭朗读，再选择键盘输入或手动核对；返回练习后按需手动继续。"
        L"各项仍按当前练习的暂停、题目和请求状态决定是否可用。新题和新回复仍依赖原有对话服务。";
    return text;
}
std::wstring LanguagePracticeSession::Transcript() const
{
    std::wstring text;
    for (const auto& turn : history_)
        text += std::wstring(turn.role == ChatMessageRole::User ? L"你：" : L"小棉：") + turn.content + L"\r\n\r\n";
    if ((pending_ || failed_) && !opening_ && !pendingText_.empty())
        text += L"你：" + pendingText_ + (failed_ ? L" 〔未完成，可重试〕" : L" 〔等待回答〕");
    if (!unsentVoiceText_.empty()) text += L"\r\n语音转写（未发送）：" + unsentVoiceText_;
    if (!inputNotice_.empty()) text += L"\r\n〔" + inputNotice_ + L"〕";
    if (text.empty()) text = L"开始后，小棉会先和你打个招呼。\r\n也可以用中文说“这句话什么意思”。";
    return text;
}
std::wstring LanguagePracticeSession::ProviderNotice() const
{
    return options_.provider == ChatProvider::DeepSeek
        ? L"使用当前 DeepSeek 配置 · 会发送本次练习文本并产生原有 API 用量"
        : L"使用当前 Ollama 配置 · 练习记录仅在本次会话内保留";
}
float LanguagePracticeSession::SpeechLevel() const noexcept
{
    if (inputTurn_ != 0 && (speechInput_.Phase() == PracticeInputPhase::Listening
        || speechInput_.Phase() == PracticeInputPhase::Hearing)) return speechInput_.Level();
    return phase_ == PracticePhase::Speaking && speechId_ ? tts_.GetSpeechLevel() : 0.0f;
}
