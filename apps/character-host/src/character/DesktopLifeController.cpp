#include "character/DesktopLifeController.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <queue>
#include <system_error>
#include <utility>

namespace
{
bool FileExists(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) && !error;
}
bool Cream(SofaPose pose)
{
    return pose == SofaPose::SeatedCream || pose == SofaPose::StandingCream || pose == SofaPose::AwayCream;
}
}

void DesktopLifeController::Configure(const std::filesystem::path& installRoot, bool enabled, bool autoplay,
    std::wstring_view sceneId)
{
    const std::wstring normalized(IsDesktopVideoScene(sceneId) ? sceneId : L"realistic_reading_v1");
    if (root_ == installRoot && enabled_ == enabled && autoplay_ == autoplay && sceneId_ == normalized) return;
    const bool reload = root_ != installRoot || enabled_ != enabled || sceneId_ != normalized;
    const bool enableAutoplay = !autoplay_ && autoplay;
    root_ = installRoot;
    sceneId_ = normalized;
    enabled_ = enabled;
    autoplay_ = autoplay;
    if (reload)
    {
        Stop();
        const auto folder = DesktopLifeFolder(root_, sceneId_);
        poster_ = folder / L"poster.png";
        posterAvailable_ = FileExists(poster_);
        installedActions_.clear();
        stabilizedActions_.clear();
        sofaSegments_.clear();
        blueGreetingAvailable_ = UsesSeatedSofaGreeting(sceneId_)
            && FileExists(folder / L"clips/greet_blue.mp4");
        idleLoopAvailable_ = sceneId_ == L"realistic_reading_v1" && FileExists(folder / L"clips/reading_loop.mp4");
        for (const auto& action : DesktopLifeActions)
        {
            if (action.sceneId != sceneId_ || action.file.empty()) continue;
            const auto original = folder / L"clips" / action.file;
            const bool stable = FileExists(original.parent_path() / (original.stem().wstring() + L"_stable.mp4"));
            if (stable) stabilizedActions_.emplace_back(action.id);
            if (stable || FileExists(original))
                installedActions_.emplace_back(action.id);
        }
        if (IsDesktopSofaGraphScene(sceneId_))
            for (std::size_t index = 0; index < SofaSegments.size(); ++index)
                if (FileExists(folder / L"clips" / SofaSegments[index].file)) sofaSegments_.push_back(index);
        RefreshAvailable();
        if (enabled_ && !posterAvailable_) status_ = L"这个视频场景尚未安装，暂时显示静态陪伴。";
    }
    else if (enableAutoplay && phase_ != Phase::Playing) initialAmbientPending_ = true;
}

void DesktopLifeController::SetActive(bool active)
{
    if (active_ == active) return;
    active_ = active;
    Stop();
    if (enabled_ && !posterAvailable_) status_ = L"这个视频场景尚未安装，暂时显示静态陪伴。";
}

SofaPose DesktopLifeController::ProjectedPose() const noexcept
{
    return phase_ == Phase::Playing && currentClip_.destination ? *currentClip_.destination : sofaPose_;
}

std::vector<DesktopLifeController::Clip> DesktopLifeController::Plan(std::string_view action, SofaPose from) const
{
    const auto* definition = FindDesktopLifeAction(action, sceneId_);
    if (!definition || definition->sceneId != sceneId_ || !posterAvailable_) return {};
    const auto folder = DesktopLifeFolder(root_, sceneId_) / L"clips";
    const bool greeting = UsesSeatedSofaGreeting(sceneId_) && action == "desktop.greet";
    std::optional<Clip> greetingClip;
    if (greeting && !Cream(from))
    {
        if (!blueGreetingAvailable_) return {};
        greetingClip = Clip{folder / L"greet_blue.mp4", SofaPose::SeatedBlue};
    }
    else if (!IsDesktopSofaGraphScene(sceneId_) || greeting)
    {
        if (std::find(installedActions_.begin(), installedActions_.end(), action) == installedActions_.end()) return {};
        std::filesystem::path file = definition->file;
        if (action == "desktop.read" && idleLoopAvailable_) file = L"reading_loop.mp4";
        else if (std::find(stabilizedActions_.begin(), stabilizedActions_.end(), action) != stabilizedActions_.end())
            file = file.stem().wstring() + L"_stable.mp4";
        if (!greeting) return {{folder / file, {}}};
        // Each outfit has its own authored greeting and seated endpoint.
        // Ordinary requests never change clothes to reach another greeting.
        greetingClip = Clip{folder / file, SofaPose::SeatedCream};
    }
    SofaPose target;
    const bool cream = Cream(from);
    if (greeting) target = cream ? SofaPose::SeatedCream : SofaPose::SeatedBlue;
    else if (action == "desktop.sofaStand") target = cream ? SofaPose::StandingCream : SofaPose::StandingBlue;
    else if (action == "desktop.sofaSit") target = cream ? SofaPose::SeatedCream : SofaPose::SeatedBlue;
    else if (action == "desktop.sofaLeave") target = cream ? SofaPose::AwayCream : SofaPose::AwayBlue;
    else if (action == "desktop.sofaChange") target = cream ? SofaPose::SeatedBlue : SofaPose::SeatedCream;
    else if (action == "desktop.sofaReturn")
    {
        if (from != SofaPose::AwayCream && from != SofaPose::AwayBlue) return {};
        target = cream ? SofaPose::SeatedCream : SofaPose::SeatedBlue;
    }
    else return {};
    if (from == target) return greetingClip ? std::vector<Clip>{*greetingClip} : std::vector<Clip>{};
    std::array<bool, 6> visited{};
    std::queue<std::pair<SofaPose, std::vector<Clip>>> frontier;
    frontier.push({from, {}});
    visited[static_cast<std::size_t>(from)] = true;
    while (!frontier.empty())
    {
        auto [pose, route] = std::move(frontier.front());
        frontier.pop();
        for (const auto index : sofaSegments_)
        {
            const auto& segment = SofaSegments[index];
            if (segment.from != pose || visited[static_cast<std::size_t>(segment.to)]) continue;
            if (action != "desktop.sofaChange" && Cream(segment.from) != Cream(segment.to)) continue;
            auto next = route;
            next.push_back({folder / segment.file, segment.to});
            if (segment.to == target)
            {
                if (greetingClip) next.push_back(*greetingClip);
                return next;
            }
            visited[static_cast<std::size_t>(segment.to)] = true;
            frontier.push({segment.to, std::move(next)});
        }
    }
    return {};
}

void DesktopLifeController::RefreshAvailable()
{
    available_.clear();
    for (const auto& action : DesktopLifeActions)
        if (action.sceneId == sceneId_ && !Plan(action.id, ProjectedPose()).empty()) available_.emplace_back(action.id);
}

void DesktopLifeController::SetAudioOptions(bool enabled, float volume)
{
    player_->SetAudioOptions(enabled, volume);
    standby_->SetAudioOptions(enabled, volume);
}

void DesktopLifeController::LoadSpeechMetadata()
{
    clipCaption_.clear();
    clipLevels_.clear();
    try
    {
        auto path = currentClip_.path;
        path.replace_extension(L"speech.json");
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (error || size > 65536) return;
        std::ifstream input(path, std::ios::binary);
        std::string text(65537, '\0');
        input.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(input.gcount()));
        if (text.size() > 65536 || input.bad()) return;
        const auto data = MemoryJson::Parse(text);
        const auto* caption = data.FindMember("caption");
        const auto* fps = data.FindMember("fps");
        const auto* levels = data.FindMember("levels");
        if (!caption || caption->type != MemoryJson::ValueType::String || caption->stringValue.size() > 2048
            || !fps || fps->type != MemoryJson::ValueType::Integer || fps->integerValue < 1 || fps->integerValue > 120
            || !levels || levels->type != MemoryJson::ValueType::Array || levels->values.size() > 7200) return;
        std::vector<float> validated;
        for (const auto& level : levels->values)
        {
            if (level.type != MemoryJson::ValueType::Integer || level.integerValue < 0 || level.integerValue > 1000) return;
            validated.push_back(static_cast<float>(level.integerValue) / 1000.0f);
        }
        clipCaption_ = MemoryJson::Utf8ToWide(caption->stringValue);
        clipLevelFps_ = static_cast<int>(fps->integerValue);
        clipLevels_ = std::move(validated);
    }
    catch (...) { clipCaption_.clear(); clipLevels_.clear(); }
}

bool DesktopLifeController::Available(std::string_view action) const
{
    return std::find(available_.begin(), available_.end(), action) != available_.end();
}

void DesktopLifeController::Prepare(const Clip& clip)
{
    if (preparedPath_ == clip.path) return;
    standby_->Load(clip.path, false);
    preparedPath_ = clip.path;
}

void DesktopLifeController::StartNext(Clock::time_point now)
{
    currentClip_ = std::move(sequence_.front());
    sequence_.pop_front();
    LoadSpeechMetadata();
    if (preparedPath_ == currentClip_.path)
    {
        player_.swap(standby_);
        standby_->Stop();
        preparedPath_.clear();
        player_->Play(now);
    }
    else player_->Load(currentClip_.path);
    // Retain the outgoing frame until a decoded successor exists. No poster
    // flashes or blending between differently posed people at clip boundaries.
    phase_ = Phase::Playing;
    if (!sequence_.empty()) Prepare(sequence_.front());
    else if (repeatIdle_) Prepare(currentClip_);
    RefreshAvailable();
}

bool DesktopLifeController::Start(std::string_view action, Clock::time_point now)
{
    auto plan = Plan(action, sofaPose_);
    if (plan.empty())
    {
        status_ = L"当前姿势还没有这段衔接素材，可以选择已亮起的互动。";
        return false;
    }
    sequence_.assign(plan.begin(), plan.end());
    currentAction_ = action;
    repeatIdle_ = action == "desktop.read" && idleLoopAvailable_;
    initialAmbientPending_ = false;
    StartNext(now);
    status_ = L"正在：" + std::wstring(FindDesktopLifeAction(action, sceneId_)->label);
    return true;
}

bool DesktopLifeController::RequestAction(std::string_view action, Clock::time_point now)
{
    if (!enabled_ || !active_ || !posterAvailable_ || !Available(action)) return false;
    if (paused_)
    {
        paused_ = false;
        if (phase_ == Phase::Playing) player_->Resume(now);
    }
    if (phase_ == Phase::Playing)
    {
        pendingAction_ = action;
        const auto plan = Plan(action, ProjectedPose());
        if (!plan.empty()) Prepare(plan.front());
        status_ = L"接下来：" + std::wstring(FindDesktopLifeAction(action, sceneId_)->label);
        return true;
    }
    pendingAction_.clear();
    return Start(action, now);
}

void DesktopLifeController::Pause(Clock::time_point now)
{
    if (paused_) return;
    player_->Pause(now);
    paused_ = true;
    status_ = L"已暂停，可以继续播放或选择互动。";
}

void DesktopLifeController::Resume(Clock::time_point now)
{
    if (!enabled_ || !active_ || !posterAvailable_) return;
    if (paused_)
    {
        paused_ = false;
        if (phase_ == Phase::Playing) player_->Resume(now);
        const auto* action = FindDesktopLifeAction(currentAction_, sceneId_);
        status_ = action ? L"正在：" + std::wstring(action->label) : L"安静陪伴中，可以选择下一个互动。";
    }
    else if (phase_ != Phase::Playing && sceneId_ == L"realistic_reading_v1") Start("desktop.read", now);
    else if (phase_ != Phase::Playing && (sceneId_ == L"realistic_sofa_close_v2"
        || UsesSeatedSofaGreeting(sceneId_))) Start("desktop.greet", now);
}

void DesktopLifeController::Stop()
{
    player_->Stop();
    standby_->Stop();
    preparedPath_.clear();
    sequence_.clear();
    currentClip_ = {};
    currentAction_.clear();
    pendingAction_.clear();
    lastFrame_.reset();
    clipCaption_.clear();
    clipLevels_.clear();
    paused_ = false;
    phase_ = Phase::Dormant;
    initialAmbientPending_ = true;
    repeatIdle_ = false;
    sofaPose_ = SofaPose::SeatedCream;
    RefreshAvailable();
    status_ = L"选择一个互动，或者安静陪伴。";
}

DesktopLifeController::Presentation DesktopLifeController::Sample(Clock::time_point now)
{
    Presentation result;
    result.enabled = enabled_ && active_ && posterAvailable_;
    result.paused = paused_;
    result.status = status_;
    if (!result.enabled) return result;
    if (phase_ == Phase::Dormant) phase_ = Phase::Holding;
    if (!paused_ && phase_ == Phase::Holding && autoplay_ && ambientAllowed_
        && (initialAmbientPending_ || repeatIdle_) && sceneId_ == L"realistic_reading_v1")
    {
        initialAmbientPending_ = false;
        Start("desktop.read", now);
    }
    if (!preparedPath_.empty()) (void)standby_->Sample(now);
    if (phase_ == Phase::Playing)
    {
        const auto sample = player_->Sample(now);
        if (sample.frame) lastFrame_ = sample.frame;
        result.mediaGeneration = sample.generation;
        result.mediaPlaying = sample.state == DesktopVideoPlayer::State::Playing && !paused_;
        result.audioPlaying = sample.audioPlaying && !paused_;
        if (sample.hasAudio && sample.frame && sample.state != DesktopVideoPlayer::State::Loading)
            result.caption = clipCaption_;
        if (result.audioPlaying && sample.positionSeconds >= 0)
        {
            const auto index = static_cast<std::size_t>(sample.positionSeconds * clipLevelFps_);
            if (index < clipLevels_.size()) result.speechLevel = clipLevels_[index];
        }
        if (sample.state == DesktopVideoPlayer::State::Failed)
        {
            player_->Stop();
            standby_->Stop();
            preparedPath_.clear();
            const bool failedEdge = IsDesktopSofaGraphScene(sceneId_) && std::erase_if(sofaSegments_, [&](auto index)
                { return SofaSegments[index].file == currentClip_.path.filename().wstring(); }) != 0;
            if (failedEdge) { /* Dependent routes are disabled by the remaining graph. */ }
            else if (UsesSeatedSofaGreeting(sceneId_)
                && currentClip_.path.filename() == L"greet_blue.mp4") blueGreetingAvailable_ = false;
            else if (currentClip_.path.filename() == L"reading_loop.mp4") idleLoopAvailable_ = false;
            else
            {
                const auto* definition = FindDesktopLifeAction(currentAction_, sceneId_);
                if (std::erase(stabilizedActions_, currentAction_) == 0 || !definition
                    || !FileExists(DesktopLifeFolder(root_, sceneId_) / L"clips" / definition->file))
                    std::erase(installedActions_, currentAction_);
            }
            currentAction_.clear();
            pendingAction_.clear();
            sequence_.clear();
            currentClip_ = {};
            phase_ = Phase::Holding;
            repeatIdle_ = false;
            RefreshAvailable();
            status_ = L"这段视频暂时无法播放，已保留当前画面。可以选择其他互动。";
        }
        else if (sample.completed && !paused_)
        {
            if (currentClip_.destination) sofaPose_ = *currentClip_.destination;
            phase_ = Phase::Holding;
            if (!pendingAction_.empty())
            {
                const auto next = std::exchange(pendingAction_, {});
                sequence_.clear();
                currentAction_.clear();
                Start(next, now);
            }
            else if (!sequence_.empty()) StartNext(now);
            else if (repeatIdle_ && autoplay_ && ambientAllowed_)
            {
                sequence_.push_back(currentClip_);
                StartNext(now);
            }
            else
            {
                currentAction_.clear();
                currentClip_ = {};
                standby_->Stop();
                preparedPath_.clear();
                status_ = L"安静陪伴中，可以选择下一个互动。";
            }
            RefreshAvailable();
        }
        if (!sample.audioError.empty()) status_ = L"这段视频的声音暂时不可用，画面继续播放。";
    }
    result.frame = lastFrame_;
    result.status = status_;
    return result;
}
