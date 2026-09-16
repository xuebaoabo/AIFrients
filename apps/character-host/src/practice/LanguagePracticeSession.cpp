#include "practice/LanguagePracticeSession.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace
{
constexpr const wchar_t* Levels[]{L"入门 A0", L"初级 A1–A2", L"中级 B1–B2", L"高级 C1"};
constexpr const wchar_t* Topics[]{L"日常生活", L"自我介绍", L"餐厅点餐", L"购物", L"旅行"};
constexpr auto SpeakerTail = std::chrono::milliseconds(1200);
std::wstring Trim(std::wstring text)
{
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return {};
    return text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}
bool IsCommand(std::wstring_view text, std::initializer_list<std::wstring_view> phrases)
{
    while (!text.empty() && (text.back() == L'。' || text.back() == L'！'
        || text.back() == L'？' || text.back() == L'?' || text.back() == L'!')) text.remove_suffix(1);
    return std::find(phrases.begin(), phrases.end(), text) != phrases.end();
}
std::wstring Prompt(const PracticeSettings& s, bool slow)
{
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
    settings_ = settings;
    options_ = std::move(options);
    history_.clear(); lastReply_.clear(); pendingText_.clear();
    active_ = true; paused_ = false; failed_ = false; rateScale_ = 1.0f;
    microphoneBlocked_ = false;
    keyboard_ = false;
    phase_ = PracticePhase::Ready;
    return Request({}, true);
}

bool LanguagePracticeSession::CanSubmit() const noexcept
{
    return active_ && !paused_ && !pending_ && !requestThread_.joinable();
}
bool LanguagePracticeSession::CanRetry() const noexcept { return CanSubmit() && failed_; }

bool LanguagePracticeSession::Submit(std::wstring text)
{
    text = Trim(std::move(text));
    if (!CanSubmit() || text.empty()) return false;
    if (text.size() > 2000)
    {
        diagnostic_ = L"每条练习消息最多 2000 字，请分成短句。"; Touch(); return false;
    }
    StopListening();
    if (!lastReply_.empty() && (IsCommand(text, {L"慢一点", L"说慢一点", L"请慢一点"})
        || IsCommand(text, {L"再说一遍", L"请再说一遍", L"我没听懂，能再说一遍吗"})))
    {
        if (text.find(L"慢") != std::wstring::npos) rateScale_ = 0.8f;
        StopOwnSpeech();
        diagnostic_.clear();
        SpeakReply(lastReply_);
        if (!readAloud_) diagnostic_ = L"上一句在字幕中；朗读已关闭。";
        Touch(); return true;
    }
    return Request(std::move(text), false);
}

bool LanguagePracticeSession::Request(std::wstring text, bool opening)
{
    if (!CanSubmit()) return false;
    StopListening();
    StopOwnSpeech();
    pendingText_ = std::move(text); opening_ = opening;
    diagnostic_.clear(); failed_ = false;
    try
    {
        const auto prompt = Prompt(settings_, rateScale_ < 1.0f);
        const auto input = Input(history_, pendingText_, opening);
        const auto epoch = epoch_;
        const auto options = options_;
        workerDone_.store(false);
        pending_ = true;
        phase_ = PracticePhase::Thinking;
        requestThread_ = std::thread([this, prompt, input, epoch, options]
        {
            Completion result; result.epoch = epoch;
            try
            {
                ChatClient client(options);
                client.ValidateConfiguration();
                result.reply = Trim(client.CompleteAuxiliary(prompt, input,
                    OnlineApiUsageSource::Other, {false, 420}).content);
                if (result.reply.empty() || result.reply.size() > 4000)
                    result.error = L"这次回答为空或过长，请重试。";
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
                    if (!Submit(text))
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
        diagnostic_ = L"朗读尚未就绪，收音未恢复；可打字，或关闭朗读继续语音输入。"; return;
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
            phase_ = paused_ ? PracticePhase::Paused : PracticePhase::Ready;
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
    paused_ = true; StopOwnSpeech(); phase_ = PracticePhase::Paused; Touch();
}
void LanguagePracticeSession::Resume()
{
    if (!active_ || !paused_) return;
    if (tts_.HasSpeechRequest() && speechId_ == 0) return;
    paused_ = false;
    microphoneBlocked_ = false; diagnostic_.clear();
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
    if (enabled) StopListening();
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
    return active_ && !paused_ && !keyboard_ && microphone_ && !MicrophoneBlocked() && !awaitingSpeechRecovery_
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
    return std::wstring(settings_.language == PracticeLanguage::English ? L"英语练习" : L"俄语练习")
        + L" · " + Topics[settings_.topic];
}
std::wstring LanguagePracticeSession::Status() const
{
    if (speechInput_.CaptureCloseFailed()) return PracticeSpeechInput::Describe(PracticeInputError::CaptureStopFailed);
    if (paused_) return diagnostic_.empty() ? L"已暂停 · 收音停止，草稿和上下文保留" : L"已暂停 · " + diagnostic_;
    if (phase_ == PracticePhase::Thinking) return L"小棉正在想怎么说…";
    if (phase_ == PracticePhase::PreparingSpeech) return L"正在准备语音…";
    if (phase_ == PracticePhase::Speaking) return L"小棉正在说…";
    if (!diagnostic_.empty()) return diagnostic_;
    if (!active_) return L"选择语言，一起聊一会儿";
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
