#include "character/DesktopLifeController.h"

#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <thread>

namespace
{
using Controller = DesktopLifeController;
using Clock = Controller::Clock;
using namespace std::chrono_literals;

struct Results final
{
    int checks = 0, failures = 0;
    void Expect(bool value, std::string_view message)
    {
        ++checks;
        if (!value) { ++failures; std::cerr << "FAILED: " << message << '\n'; }
    }
};

// Copies of one MP4 exercise decoder lifetime and route selection only. These
// private fixtures never become authored assets or prove visual continuity.
class Fixture final
{
public:
    explicit Fixture(const std::filesystem::path& poster, bool includePoster = true)
    {
        static unsigned sequence = 0;
        temporary_ = std::filesystem::absolute(std::filesystem::temp_directory_path()).lexically_normal();
        root_ = temporary_ / (L"AIFriendsDesktopLifeControllerTests-" + std::to_wstring(GetCurrentProcessId())
            + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence));
        if (!std::filesystem::create_directory(root_)) throw std::runtime_error("Fixture directory already exists.");
        for (const auto scene : {L"realistic_reading_v1", L"realistic_sofa_v1", L"realistic_sofa_close_v2",
            L"realistic_xiaomian_sofa_v3", L"cartoon_xiaomian_sofa_v1"})
        {
            std::filesystem::create_directories(DesktopLifeFolder(root_, scene) / L"clips");
            if (includePoster) std::filesystem::copy_file(poster, DesktopLifeFolder(root_, scene) / L"poster.png");
        }
    }
    ~Fixture()
    {
        std::error_code error;
        if (root_.parent_path() == temporary_
            && root_.filename().wstring().starts_with(L"AIFriendsDesktopLifeControllerTests-"))
            std::filesystem::remove_all(root_, error);
    }
    void Copy(const std::filesystem::path& source, std::wstring_view file,
        std::wstring_view scene = L"realistic_reading_v1")
    {
        std::filesystem::copy_file(source, Path(file, scene), std::filesystem::copy_options::overwrite_existing);
    }
    void Corrupt(std::wstring_view file, std::wstring_view scene = L"realistic_reading_v1")
    {
        std::ofstream stream(Path(file, scene), std::ios::binary | std::ios::trunc);
        stream << "Private invalid video fixture.";
        if (!stream) throw std::runtime_error("Cannot write corrupt fixture.");
    }
    void Sofa(const std::filesystem::path& source, std::wstring_view omit = {},
        std::wstring_view scene = L"realistic_sofa_v1")
    {
        for (const auto& segment : SofaSegments)
            if (segment.file != omit) Copy(source, segment.file, scene);
    }
    void Speech(std::string_view json, std::wstring_view file = L"greet.speech.json",
        std::wstring_view scene = L"realistic_sofa_close_v2")
    {
        std::ofstream stream(Path(file, scene), std::ios::binary);
        stream << json;
        if (!stream) throw std::runtime_error("Cannot write speech fixture.");
    }
    const std::filesystem::path& Root() const noexcept { return root_; }
private:
    std::filesystem::path Path(std::wstring_view file, std::wstring_view scene) const
    {
        const std::filesystem::path relative(file);
        if (relative.empty() || relative != relative.filename()) throw std::invalid_argument("Fixture filename must be local.");
        return DesktopLifeFolder(root_, scene) / L"clips" / relative;
    }
    std::filesystem::path temporary_, root_;
};

struct Driver final
{
    Controller controller;
    Clock::time_point now = Clock::now();
    Controller::Presentation Sample() { return controller.Sample(now); }
    template<typename Predicate>
    Controller::Presentation Wait(Predicate predicate, std::chrono::milliseconds step = 0ms)
    {
        const auto deadline = Clock::now() + 15s;
        Controller::Presentation value;
        while (Clock::now() < deadline)
        {
            value = Sample();
            if (predicate(value)) return value;
            now += step;
            std::this_thread::sleep_for(3ms);
        }
        std::wcerr << L"Last status: " << value.status << L'\n';
        throw std::runtime_error("Timed out waiting for a desktop life transition.");
    }
    Controller::Presentation Frame()
    {
        return Wait([](const auto& value) { return value.frame != nullptr; });
    }
    Controller::Presentation NewFrame(std::uint64_t generation)
    {
        return Wait([&](const auto& value) { return value.frame && value.frame->generation != generation; }, 40ms);
    }
    Controller::Presentation Finish()
    {
        return Wait([&](const auto&) { return controller.CurrentAction().empty(); }, 40ms);
    }
    void Configure(const Fixture& fixture, bool autoplay = false, std::wstring_view scene = L"realistic_reading_v1")
    {
        controller.Configure(fixture.Root(), true, autoplay, scene);
        controller.SetActive(true);
    }
};

bool Has(const Controller& controller, std::string_view action)
{
    const auto& actions = controller.AvailableActions();
    return std::find(actions.begin(), actions.end(), action) != actions.end();
}

void ActivationAndNoCarousel(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    for (const auto& action : DesktopLifeActions)
        if (action.sceneId == L"realistic_reading_v1") fixture.Copy(video, action.file);
    Driver driver;
    driver.controller.Configure(fixture.Root(), false, true);
    driver.controller.SetActive(true);
    results.Expect(!driver.Sample().enabled && !driver.controller.RequestAction("desktop.read", driver.now),
        "static configuration cannot start installed videos");
    driver.controller.Configure(fixture.Root(), true, true);
    driver.controller.SetActive(false);
    results.Expect(!driver.Sample().enabled && !driver.controller.RequestAction("desktop.read", driver.now),
        "a configured scene cannot play outside desktop mode");
    driver.controller.SetActive(true);
    const auto first = driver.Frame();
    results.Expect(first.enabled && first.opacity == 1 && driver.controller.CurrentAction() == "desktop.read",
        "entering the scene starts fully opaque reading when autoplay is enabled");
    const auto held = driver.Finish();
    driver.now += 1min;
    driver.controller.SetAmbientAllowed(false);
    (void)driver.Sample();
    driver.controller.SetAmbientAllowed(true);
    results.Expect(held.frame && driver.Sample().frame == held.frame && driver.Sample().opacity == 1
        && driver.controller.CurrentAction().empty(),
        "unmatched original clips hold their endpoint instead of an automatic carousel or poster reset");
    driver.controller.SetActive(false);
    driver.now += 1min;
    results.Expect(!driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty()
        && driver.controller.PendingAction().empty(), "leaving desktop cancels displayed and queued clips");
}

void ManualPauseAndHold(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(video, L"reading.mp4"); fixture.Copy(video, L"greet.mp4");
    Driver driver; driver.Configure(fixture);
    driver.now += 1min;
    results.Expect(driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty(),
        "autoplay off preserves the poster until a manual request");
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "manual greeting works with autoplay off");
    const auto first = driver.Frame();
    driver.Wait([&](const auto& value) { return value.frame && value.frame->index > first.frame->index; }, 40ms);
    driver.controller.Pause(driver.now);
    const auto paused = driver.Sample();
    driver.now += 10s;
    results.Expect(driver.Sample().paused && driver.Sample().frame == paused.frame && driver.Sample().opacity == 1,
        "pause freezes the fully opaque frame across elapsed time");
    driver.controller.Resume(driver.now);
    results.Expect(!driver.Sample().paused && driver.Sample().frame == paused.frame,
        "resume preserves position without consuming the paused interval");
    bool opaque = true, uninterrupted = true;
    const auto held = driver.Wait([&](const auto& value)
    {
        opaque = opaque && value.opacity == 1;
        uninterrupted = uninterrupted && value.frame != nullptr;
        return driver.controller.CurrentAction().empty();
    }, 40ms);
    results.Expect(held.frame && opaque && uninterrupted,
        "completion retains the endpoint without fading, transparent frames or poster flashes");
    driver.controller.Pause(driver.now); driver.now += 1min;
    results.Expect(driver.Sample().paused && driver.Sample().frame == held.frame, "pause also retains a completed endpoint");
    driver.controller.Resume(driver.now);
    results.Expect(!driver.Sample().paused && driver.Sample().frame == held.frame && driver.controller.CurrentAction().empty(),
        "resuming a held endpoint does not silently start another gesture");
    driver.controller.Resume(driver.now);
    results.Expect(driver.Sample().frame == held.frame && driver.controller.CurrentAction() == "desktop.read",
        "an explicit restart retains the outgoing frame while its decoder loads");
    results.Expect(driver.NewFrame(held.frame->generation).opacity == 1,
        "a successor replaces the held frame only after its own decoded generation is available");
}

void AmbientAndLoop(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(video, L"reading.mp4"); fixture.Copy(video, L"reading_loop.mp4"); fixture.Copy(video, L"greet.mp4");
    Driver driver; driver.Configure(fixture, true);
    driver.controller.SetAmbientAllowed(false); driver.now += 1min;
    results.Expect(!driver.Sample().frame && driver.controller.CurrentAction().empty(), "ambient suppression prevents initial autoplay");
    driver.controller.SetAmbientAllowed(true);
    (void)driver.Frame();
    bool uninterrupted = true, opaque = true;
    std::set<std::uint64_t> generations;
    driver.Wait([&](const auto& value)
    {
        uninterrupted = uninterrupted && value.frame != nullptr; opaque = opaque && value.opacity == 1;
        if (value.frame) generations.insert(value.frame->generation);
        return generations.size() == 3;
    }, 40ms);
    results.Expect(generations.size() == 3 && uninterrupted && opaque && driver.controller.CurrentAction() == "desktop.read",
        "an explicitly installed loop repeats using distinct preloaded decoder generations without empty or blended frames");
    driver.controller.SetAmbientAllowed(false);
    const auto held = driver.Finish(); driver.now += 1min;
    results.Expect(driver.Sample().frame == held.frame && driver.controller.CurrentAction().empty(),
        "ambient suppression finishes the current loop and holds its endpoint");
    driver.controller.SetAmbientAllowed(true);
    results.Expect(driver.Sample().frame == held.frame && driver.controller.CurrentAction() == "desktop.read",
        "lifting ambient suppression resumes the authored loop while retaining its held endpoint during loading");
    (void)driver.NewFrame(held.frame->generation);
    driver.controller.SetAmbientAllowed(false);
    const auto heldAgain = driver.Finish();
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "manual actions remain available during suppression");
    (void)driver.NewFrame(heldAgain.frame->generation);
    const auto end = driver.Finish(); driver.now += 1min;
    results.Expect(driver.Sample().frame == end.frame && driver.controller.CurrentAction().empty(),
        "manual playback during suppression ends without an automatic successor");
}

void StabilizedSelectionAndFallback(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    for (const bool originalPresent : {false, true})
    {
        Fixture fixture(poster);
        fixture.Copy(video, L"greet_stable.mp4");
        if (originalPresent) fixture.Corrupt(L"greet.mp4");
        Driver driver; driver.Configure(fixture);
        results.Expect(Has(driver.controller, "desktop.greet") && driver.controller.RequestAction("desktop.greet", driver.now)
            && driver.Frame().frame && driver.controller.CurrentAction() == "desktop.greet",
            "an installed stable clip is selected even when its original is absent or corrupt");
    }
    Fixture stableFailure(poster);
    stableFailure.Corrupt(L"greet_stable.mp4"); stableFailure.Copy(video, L"greet.mp4");
    Driver fallback; fallback.Configure(stableFailure);
    fallback.controller.RequestAction("desktop.greet", fallback.now);
    const auto failed = fallback.Finish();
    results.Expect(!failed.frame && Has(fallback.controller, "desktop.greet") && !failed.status.empty(),
        "a failed stable variant retains the available original as an explicit manual fallback");
    results.Expect(fallback.controller.RequestAction("desktop.greet", fallback.now) && fallback.Frame().frame,
        "the next manual request decodes the original instead of retrying the failed stable variant");

    Fixture noFallback(poster); noFallback.Corrupt(L"greet_stable.mp4");
    Driver unavailable; unavailable.Configure(noFallback);
    unavailable.controller.RequestAction("desktop.greet", unavailable.now);
    unavailable.Wait([&](const auto&) { return !Has(unavailable.controller, "desktop.greet"); });
    results.Expect(unavailable.controller.CurrentAction().empty()
        && !unavailable.controller.RequestAction("desktop.greet", unavailable.now),
        "a failed stable-only action is removed when there is no original fallback");

    Fixture loopFailure(poster);
    loopFailure.Corrupt(L"reading_loop.mp4"); loopFailure.Corrupt(L"reading.mp4");
    loopFailure.Copy(video, L"reading_stable.mp4");
    Driver reading; reading.Configure(loopFailure, true);
    const auto loopFailed = reading.Finish();
    results.Expect(!loopFailed.frame && Has(reading.controller, "desktop.read") && !loopFailed.status.empty(),
        "a corrupt optional reading loop preserves the non-loop reading action");
    results.Expect(reading.controller.RequestAction("desktop.read", reading.now) && reading.Frame().frame,
        "manual reading falls back from the failed loop to its installed stable variant");
    const auto held = reading.Finish(); reading.now += 1min;
    results.Expect(reading.Sample().frame == held.frame && reading.controller.CurrentAction().empty(),
        "the fallback reading clip holds its endpoint and does not retry the broken loop automatically");
}

void LatestQueueAndPreload(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    for (const auto file : {L"reading.mp4", L"greet.mp4", L"tea.mp4", L"blink.mp4"}) fixture.Copy(video, file);
    Driver driver; driver.Configure(fixture, true);
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "immediate manual input supersedes initial autoplay");
    const auto greeting = driver.Frame();
    results.Expect(driver.controller.RequestAction("desktop.read", driver.now)
        && driver.controller.RequestAction("desktop.tea", driver.now) && driver.controller.RequestAction("desktop.blink", driver.now)
        && driver.controller.CurrentAction() == "desktop.greet" && driver.controller.PendingAction() == "desktop.blink"
        && driver.Sample().frame == greeting.frame, "rapid requests retain the current motion and coalesce to the last pending action");
    results.Expect(!driver.controller.RequestAction("desktop.unknown", driver.now) && driver.controller.PendingAction() == "desktop.blink",
        "invalid requests do not displace a valid pending action");
    bool opaque = true, uninterrupted = true, boundaryHold = false;
    std::set<std::string> actions;
    std::set<std::uint64_t> generations;
    const auto blink = driver.Wait([&](const auto& value)
    {
        opaque = opaque && value.opacity == 1; uninterrupted = uninterrupted && value.frame != nullptr;
        if (!driver.controller.CurrentAction().empty()) actions.insert(driver.controller.CurrentAction());
        if (value.frame) generations.insert(value.frame->generation);
        if (value.frame && driver.controller.CurrentAction() == "desktop.blink"
            && value.frame->generation == greeting.frame->generation) boundaryHold = true;
        return value.frame && value.frame->generation != greeting.frame->generation;
    }, 40ms);
    results.Expect(opaque && uninterrupted && boundaryHold && generations.size() == 2
        && actions == std::set<std::string>{"desktop.greet", "desktop.blink"} && driver.controller.PendingAction().empty(),
        "the latest preloaded action follows a fully completed gesture with an opaque held frame at the boundary");
    results.Expect(blink.frame->generation != greeting.frame->generation,
        "alternating decoder instances have distinct generations so renderer uploads cannot alias");
    const auto held = driver.Finish(); driver.now += 1min;
    results.Expect(driver.Sample().frame == held.frame && driver.controller.CurrentAction().empty(),
        "the queued gesture finishes in a stable hold rather than returning to unmatched reading");
    driver.controller.RequestAction("desktop.greet", driver.now); driver.controller.RequestAction("desktop.tea", driver.now);
    driver.controller.SetActive(false);
    results.Expect(!driver.Sample().frame && driver.controller.CurrentAction().empty() && driver.controller.PendingAction().empty(),
        "mode exit cancels the current decode and prepared successor");
}

void MissingAndCorruptSuccessor(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture noPoster(poster, false); noPoster.Copy(video, L"reading.mp4");
    Driver absent; absent.Configure(noPoster, true);
    results.Expect(!absent.Sample().enabled && !absent.Sample().frame && absent.controller.AvailableActions().empty()
        && !absent.Sample().status.empty(), "missing poster disables its scene and actions with a diagnostic");
    Fixture missing(poster); missing.Copy(video, L"greet.mp4");
    Driver missingDriver; missingDriver.Configure(missing, true);
    results.Expect(missingDriver.Sample().enabled && !missingDriver.Sample().frame && !Has(missingDriver.controller, "desktop.read"),
        "missing reading preserves the poster and other available actions");
    missing.Copy(video, L"reading.mp4"); missingDriver.now += 1min;
    results.Expect(!missingDriver.Sample().frame && !Has(missingDriver.controller, "desktop.read"),
        "sampling does not rescan or spontaneously activate newly copied clips");
    Fixture corrupt(poster); corrupt.Copy(video, L"greet.mp4"); corrupt.Corrupt(L"tea.mp4");
    Driver driver; driver.Configure(corrupt);
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto greeting = driver.Frame();
    results.Expect(driver.controller.RequestAction("desktop.tea", driver.now), "a successor queues before its decoder failure is known");
    auto lastOutgoing = greeting.frame;
    bool uninterrupted = true;
    const auto failed = driver.Wait([&](const auto& value)
    {
        uninterrupted = uninterrupted && value.frame != nullptr && value.opacity == 1;
        if (value.frame && value.frame->generation == greeting.frame->generation) lastOutgoing = value.frame;
        return !Has(driver.controller, "desktop.tea");
    }, 40ms);
    results.Expect(uninterrupted && failed.frame == lastOutgoing && failed.frame->generation == greeting.frame->generation
        && driver.controller.CurrentAction().empty() && driver.controller.PendingAction().empty() && !failed.status.empty(),
        "a corrupt preloaded successor preserves the outgoing endpoint and clears its action without flashing");
    corrupt.Copy(video, L"tea.mp4"); driver.now += 1min;
    results.Expect(driver.Sample().frame == failed.frame && !Has(driver.controller, "desktop.tea")
        && !driver.controller.RequestAction("desktop.tea", driver.now), "failed clips remain suppressed until explicit configuration reload");
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now)
        && driver.NewFrame(failed.frame->generation).frame, "valid interactions remain usable after a failed successor");
}

struct Route final
{
    std::vector<SofaPose> poses;
    std::set<std::uint64_t> generations;
    bool opaque = true, uninterrupted = true;
    Controller::Presentation endpoint;
};
Route ObserveRoute(Driver& driver, std::uint64_t outgoing = 0)
{
    Route result;
    result.poses.push_back(driver.controller.CurrentSofaPose());
    bool hasFrame = outgoing != 0;
    result.endpoint = driver.Wait([&](const auto& value)
    {
        result.opaque = result.opaque && value.opacity == 1;
        result.uninterrupted = result.uninterrupted && (!hasFrame || value.frame != nullptr);
        if (value.frame)
        {
            hasFrame = true;
            if (value.frame->generation != outgoing) result.generations.insert(value.frame->generation);
        }
        if (result.poses.back() != driver.controller.CurrentSofaPose()) result.poses.push_back(driver.controller.CurrentSofaPose());
        return driver.controller.CurrentAction().empty();
    }, 40ms);
    return result;
}

void CloseSceneSelection(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(video, L"greet.mp4", L"realistic_sofa_close_v2");
    fixture.Copy(video, L"reading.mp4");
    Driver driver;
    driver.Configure(fixture, true, L"realistic_sofa_close_v2");
    driver.now += 1min;
    results.Expect(driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty(),
        "close greeting is manual even when the shared reading autoplay setting is enabled");
    results.Expect(driver.controller.AvailableActions() == std::vector<std::string>{"desktop.greet"}
        && !driver.controller.RequestAction("desktop.read"),
        "close scene selects its own greet once and excludes reading and wide-sofa actions");
    results.Expect(FindDesktopLifeAction("desktop.greet", L"realistic_sofa_close_v2")->sceneId == L"realistic_sofa_close_v2",
        "duplicate action ids resolve through their explicit scene");
    driver.controller.Resume(driver.now);
    const auto first = driver.Frame();
    results.Expect(first.frame && driver.controller.CurrentAction() == "desktop.greet", "manual resume starts the close greeting");
    const auto final = driver.Finish();
    driver.now += 1min;
    results.Expect(final.frame && driver.Sample().frame == final.frame && driver.controller.CurrentAction().empty(),
        "a completed close greeting holds its final frame without repeating its spoken line");
}

void CloseSpeechMetadata(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(video, L"greet.mp4", L"realistic_sofa_close_v2");
    fixture.Speech(R"({"caption":"Native fixed greeting","fps":1,"levels":[500,500,500,500,500]})");
    Driver driver;
    driver.Configure(fixture, false, L"realistic_sofa_close_v2");
    driver.controller.SetAudioOptions(false, 0);
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto speaking = driver.Wait([](const auto& v) { return v.audioPlaying; });
    results.Expect(speaking.caption == L"Native fixed greeting" && speaking.mediaGeneration == speaking.frame->generation
        && speaking.speechLevel == .5f, "fixed captions and measured envelope follow the actual audio generation even when muted");
    driver.controller.Pause(driver.now);
    results.Expect(!driver.Sample().audioPlaying && driver.Sample().speechLevel == 0, "paused media stops its waveform");
    driver.controller.Stop();
    results.Expect(driver.Sample().caption.empty() && driver.Sample().speechLevel == 0, "Stop clears clip speech metadata");
    fixture.Speech(R"({"caption":"Must not appear","fps":1,"levels":[-1]})");
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto malformed = driver.Wait([](const auto& v) { return v.audioPlaying; });
    results.Expect(malformed.frame && malformed.caption.empty() && malformed.speechLevel == 0,
        "malformed envelope suppresses its caption and level without stopping the video");
}

constexpr std::wstring_view XiaomianScene = L"realistic_xiaomian_sofa_v3";
constexpr std::wstring_view CartoonScene = L"cartoon_xiaomian_sofa_v1";

void CartoonSceneIsolationAndRoutes(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture absent(poster, false); absent.Copy(video, L"greet.mp4", XiaomianScene); absent.Sofa(video, {}, XiaomianScene);
    Driver missing; missing.Configure(absent, true, CartoonScene);
    results.Expect(!missing.Sample().enabled && missing.controller.AvailableActions().empty()
        && !missing.controller.RequestAction("desktop.greet"),
        "a cartoon scene without installed poster/media cannot expose realistic resources or available actions");
    Fixture posterOnly(poster); posterOnly.Copy(video, L"greet.mp4", XiaomianScene);
    Driver empty; empty.Configure(posterOnly, true, CartoonScene); empty.now += 1min;
    results.Expect(!empty.Sample().frame && empty.controller.AvailableActions().empty()
        && empty.controller.CurrentAction().empty(), "a cartoon poster alone never enables uninstalled videos or autoplay");
    results.Expect(IsDesktopVideoScene(CartoonScene) && IsDesktopSofaGraphScene(CartoonScene)
        && UsesSeatedSofaGreeting(CartoonScene) && DesktopLifeFolder(posterOnly.Root(), CartoonScene).filename() == CartoonScene
        && FindDesktopLifeAction("desktop.greet", CartoonScene)->sceneId == CartoonScene,
        "the cartoon scene uses a distinct folder and the common sofa capabilities");

    Fixture fixture(poster); fixture.Sofa(video, {}, CartoonScene);
    fixture.Copy(video, L"greet.mp4", CartoonScene); fixture.Copy(video, L"greet_blue.mp4", CartoonScene);
    Driver driver; driver.Configure(fixture, true, CartoonScene); driver.now += 1min;
    results.Expect(!driver.Sample().frame && driver.controller.CurrentAction().empty(),
        "cartoon entry remains manual even when reading autoplay is enabled");
    driver.controller.Resume(driver.now); auto route = ObserveRoute(driver);
    results.Expect(route.generations.size() == 1 && route.poses == std::vector<SofaPose>{SofaPose::SeatedCream},
        "explicit cartoon resume plays its own seated greeting");
    const auto run = [&](std::string_view action, std::vector<SofaPose> poses, std::size_t clips)
    {
        const auto outgoing = route.endpoint.frame->generation;
        results.Expect(driver.controller.RequestAction(action, driver.now), "installed cartoon route is available");
        route = ObserveRoute(driver, outgoing);
        results.Expect(route.poses == poses && route.generations.size() == clips && route.opaque && route.uninterrupted,
            "cartoon route uses complete same-scene segments and holds opaque frames at each boundary");
    };
    run("desktop.sofaStand", {SofaPose::SeatedCream, SofaPose::StandingCream}, 1);
    run("desktop.greet", {SofaPose::StandingCream, SofaPose::SeatedCream}, 2);
    run("desktop.sofaLeave", {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream}, 2);
    run("desktop.sofaReturn", {SofaPose::AwayCream, SofaPose::StandingCream, SofaPose::SeatedCream}, 2);
    run("desktop.sofaChange", {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream,
        SofaPose::StandingBlue, SofaPose::SeatedBlue}, 4);
    run("desktop.greet", {SofaPose::SeatedBlue}, 1);
    run("desktop.sofaChange", {SofaPose::SeatedBlue, SofaPose::StandingBlue, SofaPose::AwayBlue,
        SofaPose::StandingCream, SofaPose::SeatedCream}, 4);
    driver.controller.Configure(fixture.Root(), true, false, XiaomianScene);
    results.Expect(!driver.Sample().frame && driver.controller.AvailableActions().empty(),
        "returning to an uninstalled realistic scene never reuses cartoon frames or available actions");
}

void CartoonSpeechIsolation(const std::filesystem::path& audio, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(audio, L"greet.mp4", CartoonScene); fixture.Copy(audio, L"greet.mp4", XiaomianScene);
    fixture.Speech(R"({"caption":"Cartoon greeting","fps":1,"levels":[700,700,700,700,700]})", L"greet.speech.json", CartoonScene);
    fixture.Speech(R"({"caption":"Realistic greeting","fps":1,"levels":[200,200,200,200,200]})", L"greet.speech.json", XiaomianScene);
    Driver driver; driver.Configure(fixture, false, CartoonScene); driver.controller.SetAudioOptions(false, 0);
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto sample = driver.Wait([](const auto& value) { return value.audioPlaying; });
    results.Expect(sample.caption == L"Cartoon greeting" && sample.speechLevel == .7f
        && sample.mediaGeneration == sample.frame->generation, "cartoon caption/envelope come from its actual video generation and own folder");
    driver.controller.Stop();
}

void XiaomianPoseRoutes(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(video, L"greet.mp4", XiaomianScene);
    fixture.Copy(video, L"greet.mp4", L"realistic_sofa_close_v2");
    for (const auto file : {L"stand_cream.mp4", L"sit_cream.mp4", L"leave_cream.mp4", L"return_cream.mp4"})
        fixture.Copy(video, file, XiaomianScene);
    Driver driver; driver.Configure(fixture, true, XiaomianScene); driver.now += 1min;
    results.Expect(driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty()
        && driver.controller.CurrentSofaPose() == SofaPose::SeatedCream,
        "Xiaomian starts in seated cream pose and never inherits reading autoplay");
    results.Expect(driver.controller.AvailableActions() == std::vector<std::string>{
        "desktop.greet", "desktop.sofaStand", "desktop.sofaLeave"},
        "Xiaomian exposes only installed routes, in greeting-then-posture catalog order");
    results.Expect(FindDesktopLifeAction("desktop.greet", XiaomianScene)->sceneId == XiaomianScene
        && DesktopLifeFolder(fixture.Root(), XiaomianScene).filename() == XiaomianScene,
        "Xiaomian has an independent catalog entry and resource folder");
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "seated Xiaomian greeting is available");
    auto route = ObserveRoute(driver);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream} && route.generations.size() == 1
        && route.opaque && route.uninterrupted, "a closed seated greeting preserves its pose after one clip");
    const auto greeting = route.endpoint.frame;
    driver.now += 1min;
    results.Expect(driver.Sample().frame == greeting && driver.controller.CurrentAction().empty(),
        "Xiaomian holds the opaque greeting endpoint instead of repeating speech");
    driver.controller.RequestAction("desktop.sofaStand", driver.now);
    route = ObserveRoute(driver, greeting->generation);
    results.Expect(route.poses.back() == SofaPose::StandingCream && Has(driver.controller, "desktop.greet"),
        "standing enables greeting only through its installed sitting route");
    auto outgoing = route.endpoint.frame->generation;
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "standing greeting route is accepted");
    route = ObserveRoute(driver, outgoing);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::StandingCream, SofaPose::SeatedCream}
        && route.generations.size() == 2 && route.opaque && route.uninterrupted,
        "standing greeting plays sit then greet without a direct pose cut or empty frame");
    outgoing = route.endpoint.frame->generation;
    driver.controller.RequestAction("desktop.sofaLeave", driver.now);
    route = ObserveRoute(driver, outgoing);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream}
        && route.generations.size() == 2, "Xiaomian exit completes standing before leaving");
    outgoing = route.endpoint.frame->generation;
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "away greeting route is accepted");
    route = ObserveRoute(driver, outgoing);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::AwayCream, SofaPose::StandingCream, SofaPose::SeatedCream}
        && route.generations.size() == 3 && route.opaque && route.uninterrupted,
        "away greeting follows return, sit and greet in the current outfit");

    outgoing = route.endpoint.frame->generation;
    driver.controller.RequestAction("desktop.sofaLeave", driver.now);
    const auto stand = driver.NewFrame(outgoing);
    results.Expect(driver.controller.RequestAction("desktop.greet", driver.now)
        && driver.controller.RequestAction("desktop.sofaSit", driver.now)
        && driver.controller.RequestAction("desktop.greet", driver.now)
        && driver.controller.PendingAction() == "desktop.greet" && driver.Sample().frame == stand.frame,
        "rapid v3 requests coalesce without interrupting the running stand clip");
    route = ObserveRoute(driver, outgoing);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::SeatedCream}
        && route.generations.size() == 3 && route.opaque && route.uninterrupted,
        "the latest queued greeting supersedes departure only after standing finishes");
}

void XiaomianMissingAndFailedRoutes(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture empty(poster);
    empty.Copy(video, L"greet.mp4", L"realistic_sofa_close_v2"); empty.Sofa(video);
    Driver noAssets; noAssets.Configure(empty, false, XiaomianScene);
    results.Expect(noAssets.controller.AvailableActions().empty() && !noAssets.controller.RequestAction("desktop.greet"),
        "missing v3 assets never fall back to old close or wide-sofa clips");

    Fixture missing(poster); missing.Sofa(video, L"return_cream.mp4", XiaomianScene);
    missing.Copy(video, L"greet.mp4", XiaomianScene);
    Driver away; away.Configure(missing, false, XiaomianScene);
    away.controller.RequestAction("desktop.sofaLeave", away.now);
    auto route = ObserveRoute(away);
    results.Expect(route.poses.back() == SofaPose::AwayCream && !Has(away.controller, "desktop.greet")
        && !Has(away.controller, "desktop.sofaReturn") && Has(away.controller, "desktop.sofaChange"),
        "missing v3 return disables greeting and ordinary return despite an available outfit-change detour");

    Fixture blue(poster); blue.Sofa(video, {}, XiaomianScene); blue.Copy(video, L"greet.mp4", XiaomianScene);
    Driver changing; changing.Configure(blue, false, XiaomianScene);
    changing.controller.RequestAction("desktop.sofaChange", changing.now);
    route = ObserveRoute(changing);
    results.Expect(route.poses.back() == SofaPose::SeatedBlue && route.generations.size() == 4
        && !Has(changing.controller, "desktop.greet") && !changing.controller.RequestAction("desktop.greet"),
        "future blue outfit routes cannot reuse the cream greeting or implicitly change back");
    changing.controller.RequestAction("desktop.sofaChange", changing.now);
    route = ObserveRoute(changing, route.endpoint.frame->generation);
    results.Expect(route.poses.back() == SofaPose::SeatedCream && Has(changing.controller, "desktop.greet"),
        "explicitly returning to cream restores its authored greeting");

    Fixture brokenGreeting(poster); brokenGreeting.Sofa(video, {}, XiaomianScene);
    brokenGreeting.Corrupt(L"greet.mp4", XiaomianScene);
    Driver failing; failing.Configure(brokenGreeting, false, XiaomianScene);
    failing.controller.RequestAction("desktop.sofaStand", failing.now);
    route = ObserveRoute(failing);
    failing.controller.RequestAction("desktop.greet", failing.now);
    route = ObserveRoute(failing, route.endpoint.frame->generation);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::StandingCream, SofaPose::SeatedCream}
        && route.generations.size() == 1 && route.endpoint.frame && route.opaque && route.uninterrupted
        && !Has(failing.controller, "desktop.greet") && Has(failing.controller, "desktop.sofaStand"),
        "failed greeting is disabled while the completed sit endpoint and posture actions survive");

    Fixture brokenSit(poster); brokenSit.Sofa(video, {}, XiaomianScene);
    brokenSit.Copy(video, L"greet.mp4", XiaomianScene); brokenSit.Corrupt(L"sit_cream.mp4", XiaomianScene);
    Driver broken; broken.Configure(brokenSit, false, XiaomianScene);
    broken.controller.RequestAction("desktop.sofaStand", broken.now); route = ObserveRoute(broken);
    const auto standingFrame = route.endpoint.frame;
    broken.controller.RequestAction("desktop.greet", broken.now); route = ObserveRoute(broken, standingFrame->generation);
    results.Expect(route.endpoint.frame == standingFrame && broken.controller.CurrentSofaPose() == SofaPose::StandingCream
        && !Has(broken.controller, "desktop.greet") && !Has(broken.controller, "desktop.sofaSit")
        && Has(broken.controller, "desktop.sofaLeave"),
        "failed sitting edge suppresses dependent greeting without falsely committing seated pose");
}

void XiaomianSpeechPerClip(const std::filesystem::path& silent, const std::filesystem::path& audio,
    const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster);
    fixture.Copy(audio, L"greet.mp4", XiaomianScene); fixture.Copy(audio, L"stand_cream.mp4", XiaomianScene);
    fixture.Copy(silent, L"sit_cream.mp4", XiaomianScene);
    fixture.Speech(R"({"caption":"Standing line","fps":1,"levels":[200,200,200,200,200]})",
        L"stand_cream.speech.json", XiaomianScene);
    fixture.Speech(R"({"caption":"Seated greeting","fps":1,"levels":[800,800,800,800,800]})",
        L"greet.speech.json", XiaomianScene);
    Driver driver; driver.Configure(fixture, false, XiaomianScene);
    driver.controller.SetAudioOptions(false, 0);
    driver.controller.RequestAction("desktop.sofaStand", driver.now);
    const auto stand = driver.Wait([](const auto& value) { return value.audioPlaying; });
    results.Expect(stand.caption == L"Standing line" && stand.speechLevel == .2f,
        "v3 standing reads its own caption and measured levels");
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto queued = driver.Sample();
    results.Expect(queued.frame->generation == stand.frame->generation && queued.caption == L"Standing line"
        && queued.speechLevel == .2f, "preloading a queued route cannot replace the active caption or envelope");
    const auto sitting = driver.NewFrame(stand.frame->generation);
    results.Expect(!sitting.audioPlaying && sitting.caption.empty() && sitting.speechLevel == 0,
        "a silent sitting segment clears speech metadata from the preceding action");
    const auto greet = driver.Wait([&](const auto& value)
        { return value.frame && value.frame->generation != sitting.frame->generation && value.audioPlaying; }, 40ms);
    results.Expect(greet.caption == L"Seated greeting" && greet.speechLevel == .8f
        && greet.mediaGeneration == greet.frame->generation,
        "greeting caption and level start only on the actual greeting generation after sitting");
    driver.controller.Stop();
    results.Expect(driver.Sample().caption.empty() && driver.Sample().speechLevel == 0,
        "stopping a v3 route clears speech metadata and pending preload");
}

void XiaomianBlueGreetingRoutes(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster); fixture.Sofa(video, {}, XiaomianScene);
    fixture.Copy(video, L"greet.mp4", XiaomianScene); fixture.Copy(video, L"greet_blue.mp4", XiaomianScene);
    Driver driver; driver.Configure(fixture, false, XiaomianScene);
    results.Expect(std::count(driver.controller.AvailableActions().begin(), driver.controller.AvailableActions().end(),
        "desktop.greet") == 1, "outfit variants share one public greeting action");
    driver.controller.RequestAction("desktop.sofaChange", driver.now);
    auto route = ObserveRoute(driver);
    results.Expect(route.poses.back() == SofaPose::SeatedBlue && Has(driver.controller, "desktop.greet"),
        "the installed blue greeting becomes available after an explicit outfit change");
    const auto runGreeting = [&](std::vector<SofaPose> poses, std::size_t count)
    {
        const auto outgoing = route.endpoint.frame->generation;
        results.Expect(driver.controller.RequestAction("desktop.greet", driver.now), "blue greeting route is accepted");
        route = ObserveRoute(driver, outgoing);
        results.Expect(route.poses == poses && route.generations.size() == count && route.opaque && route.uninterrupted,
            "blue greeting reaches its seated blue endpoint through only same-outfit segments");
    };
    runGreeting({SofaPose::SeatedBlue}, 1);
    auto outgoing = route.endpoint.frame->generation;
    driver.controller.RequestAction("desktop.sofaStand", driver.now); route = ObserveRoute(driver, outgoing);
    runGreeting({SofaPose::StandingBlue, SofaPose::SeatedBlue}, 2);
    outgoing = route.endpoint.frame->generation;
    driver.controller.RequestAction("desktop.sofaLeave", driver.now); route = ObserveRoute(driver, outgoing);
    runGreeting({SofaPose::AwayBlue, SofaPose::StandingBlue, SofaPose::SeatedBlue}, 3);

    Fixture missingReturn(poster); missingReturn.Sofa(video, L"return_blue.mp4", XiaomianScene);
    missingReturn.Copy(video, L"greet.mp4", XiaomianScene); missingReturn.Copy(video, L"greet_blue.mp4", XiaomianScene);
    Driver away; away.Configure(missingReturn, false, XiaomianScene);
    away.controller.RequestAction("desktop.sofaChange", away.now); route = ObserveRoute(away);
    away.controller.RequestAction("desktop.sofaLeave", away.now); route = ObserveRoute(away, route.endpoint.frame->generation);
    results.Expect(route.poses.back() == SofaPose::AwayBlue && !Has(away.controller, "desktop.greet")
        && !away.controller.RequestAction("desktop.greet", away.now) && Has(away.controller, "desktop.sofaChange"),
        "missing blue return disables greeting instead of using the available change-to-cream detour");

    Fixture blueOnly(poster); blueOnly.Sofa(video, {}, XiaomianScene); blueOnly.Copy(video, L"greet_blue.mp4", XiaomianScene);
    Driver independent; independent.Configure(blueOnly, false, XiaomianScene);
    results.Expect(!Has(independent.controller, "desktop.greet"), "blue-only media cannot stand in for a cream greeting");
    independent.controller.RequestAction("desktop.sofaChange", independent.now); route = ObserveRoute(independent);
    results.Expect(Has(independent.controller, "desktop.greet")
        && independent.controller.RequestAction("desktop.greet", independent.now),
        "a blue greeting works independently of an absent cream greeting file");
    route = ObserveRoute(independent, route.endpoint.frame->generation);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedBlue} && route.generations.size() == 1,
        "blue-only greeting decodes one blue segment without changing clothes");
}

void XiaomianGreetingFailureIsolation(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture blueBroken(poster); blueBroken.Sofa(video, {}, XiaomianScene);
    blueBroken.Copy(video, L"greet.mp4", XiaomianScene); blueBroken.Corrupt(L"greet_blue.mp4", XiaomianScene);
    Driver driver; driver.Configure(blueBroken, false, XiaomianScene);
    driver.controller.RequestAction("desktop.sofaChange", driver.now); auto route = ObserveRoute(driver);
    const auto seatedBlue = route.endpoint.frame;
    driver.controller.RequestAction("desktop.greet", driver.now); route = ObserveRoute(driver, seatedBlue->generation);
    results.Expect(route.endpoint.frame == seatedBlue && route.generations.empty()
        && driver.controller.CurrentSofaPose() == SofaPose::SeatedBlue && !Has(driver.controller, "desktop.greet"),
        "a corrupt blue greeting is disabled and preserves its seated blue endpoint");
    driver.controller.RequestAction("desktop.sofaChange", driver.now); route = ObserveRoute(driver, seatedBlue->generation);
    results.Expect(Has(driver.controller, "desktop.greet") && driver.controller.RequestAction("desktop.greet", driver.now),
        "failing blue greeting does not remove the cream greeting action");
    route = ObserveRoute(driver, route.endpoint.frame->generation);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream} && route.generations.size() == 1,
        "cream greeting still decodes after the blue variant failed");
    driver.controller.RequestAction("desktop.sofaChange", driver.now); route = ObserveRoute(driver, route.endpoint.frame->generation);
    results.Expect(!Has(driver.controller, "desktop.greet"), "a failed blue variant remains disabled on returning to blue");

    Fixture creamBroken(poster); creamBroken.Sofa(video, {}, XiaomianScene);
    creamBroken.Corrupt(L"greet.mp4", XiaomianScene); creamBroken.Copy(video, L"greet_blue.mp4", XiaomianScene);
    Driver inverse; inverse.Configure(creamBroken, false, XiaomianScene);
    inverse.controller.RequestAction("desktop.greet", inverse.now); route = ObserveRoute(inverse);
    results.Expect(!Has(inverse.controller, "desktop.greet"), "the corrupt cream greeting is disabled in cream pose");
    inverse.controller.RequestAction("desktop.sofaChange", inverse.now); route = ObserveRoute(inverse);
    results.Expect(Has(inverse.controller, "desktop.greet") && inverse.controller.RequestAction("desktop.greet", inverse.now),
        "failing cream greeting does not disable the blue variant");
    route = ObserveRoute(inverse, route.endpoint.frame->generation);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedBlue} && route.generations.size() == 1,
        "blue greeting still decodes after the cream variant failed");
}

void XiaomianBlueSpeechMetadata(const std::filesystem::path& silent, const std::filesystem::path& audio,
    const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster); fixture.Sofa(silent, {}, XiaomianScene);
    fixture.Copy(audio, L"greet.mp4", XiaomianScene); fixture.Copy(audio, L"greet_blue.mp4", XiaomianScene);
    fixture.Speech(R"({"caption":"Cream greeting","fps":1,"levels":[300,300,300,300,300]})",
        L"greet.speech.json", XiaomianScene);
    fixture.Speech(R"({"caption":"Blue greeting","fps":1,"levels":[900,900,900,900,900]})",
        L"greet_blue.speech.json", XiaomianScene);
    Driver driver; driver.Configure(fixture, false, XiaomianScene); driver.controller.SetAudioOptions(false, 0);
    driver.controller.RequestAction("desktop.greet", driver.now);
    auto speaking = driver.Wait([](const auto& value) { return value.audioPlaying; });
    results.Expect(speaking.caption == L"Cream greeting" && speaking.speechLevel == .3f,
        "cream pose reads the original greeting speech file");
    driver.controller.Stop();
    driver.controller.RequestAction("desktop.sofaChange", driver.now); auto route = ObserveRoute(driver);
    driver.controller.RequestAction("desktop.greet", driver.now);
    speaking = driver.Wait([](const auto& value) { return value.audioPlaying; });
    results.Expect(speaking.caption == L"Blue greeting" && speaking.speechLevel == .9f
        && speaking.frame->generation == speaking.mediaGeneration,
        "blue pose reads greet_blue caption and envelope on the actual blue generation");
    driver.controller.RequestAction("desktop.sofaChange", driver.now);
    results.Expect(driver.Sample().caption == L"Blue greeting", "preloading the next outfit change retains active blue speech");
    const auto transition = driver.NewFrame(speaking.frame->generation);
    results.Expect(transition.caption.empty() && transition.speechLevel == 0 && !transition.audioPlaying,
        "silent outfit-change segments clear blue greeting speech metadata");
    route = ObserveRoute(driver, speaking.frame->generation);
    driver.controller.RequestAction("desktop.greet", driver.now);
    speaking = driver.Wait([](const auto& value) { return value.audioPlaying; });
    results.Expect(route.poses.back() == SofaPose::SeatedCream && speaking.caption == L"Cream greeting"
        && speaking.speechLevel == .3f, "returning to cream restores its own speech instead of a stale blue caption");
    driver.controller.Stop();
}

void SofaRoutes(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster); fixture.Sofa(video);
    Driver driver; driver.Configure(fixture, true, L"realistic_sofa_v1"); driver.now += 1min;
    results.Expect(driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty()
        && driver.controller.CurrentSofaPose() == SofaPose::SeatedCream, "sofa starts seated and never autoplays desk clips");
    results.Expect(Has(driver.controller, "desktop.sofaStand") && Has(driver.controller, "desktop.sofaLeave")
        && Has(driver.controller, "desktop.sofaChange") && !Has(driver.controller, "desktop.sofaSit")
        && !Has(driver.controller, "desktop.sofaReturn") && !Has(driver.controller, "desktop.greet"),
        "initial sofa actions reflect reachable seated routes and exclude other scenes");
    results.Expect(driver.controller.RequestAction("desktop.sofaStand", driver.now)
        && driver.controller.CurrentSofaPose() == SofaPose::SeatedCream && Has(driver.controller, "desktop.sofaSit")
        && !Has(driver.controller, "desktop.sofaStand"), "in-flight availability uses the projected pose without committing it early");
    auto route = ObserveRoute(driver);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream, SofaPose::StandingCream}
        && route.generations.size() == 1 && route.opaque && route.uninterrupted, "stand commits after one complete directed segment");
    const auto run = [&](std::string_view action, std::vector<SofaPose> expected, std::size_t clips, const char* message)
    {
        const auto outgoing = route.endpoint.frame->generation;
        results.Expect(driver.controller.RequestAction(action, driver.now), "the requested sofa route is available");
        route = ObserveRoute(driver, outgoing);
        results.Expect(route.poses == expected && route.generations.size() == clips && route.opaque && route.uninterrupted, message);
    };
    run("desktop.sofaSit", {SofaPose::StandingCream, SofaPose::SeatedCream}, 1, "sit uses the standing-to-seated segment");
    run("desktop.sofaLeave", {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream}, 2,
        "leave completes standing before the exit segment without empty frames");
    results.Expect(Has(driver.controller, "desktop.sofaReturn"), "return becomes available after leaving");
    run("desktop.sofaReturn", {SofaPose::AwayCream, SofaPose::StandingCream, SofaPose::SeatedCream}, 2,
        "return enters before sitting");
    run("desktop.sofaChange", {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream,
        SofaPose::StandingBlue, SofaPose::SeatedBlue}, 4, "outfit change stands, exits, returns in blue and sits in order");
    run("desktop.sofaChange", {SofaPose::SeatedBlue, SofaPose::StandingBlue, SofaPose::AwayBlue,
        SofaPose::StandingCream, SofaPose::SeatedCream}, 4, "changing back follows the opposite directed route");
}

void SofaMissingAndFailure(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture missing(poster); missing.Sofa(video, L"return_cream.mp4");
    Driver driver; driver.Configure(missing, false, L"realistic_sofa_v1");
    driver.controller.RequestAction("desktop.sofaLeave", driver.now);
    const auto away = ObserveRoute(driver);
    results.Expect(away.poses.back() == SofaPose::AwayCream && !Has(driver.controller, "desktop.sofaReturn")
        && !driver.controller.RequestAction("desktop.sofaReturn", driver.now),
        "missing ordinary return disables that action rather than silently detouring through outfit changes");
    results.Expect(Has(driver.controller, "desktop.sofaChange"), "explicit outfit change remains available when ordinary return is missing");
    Fixture corrupt(poster); corrupt.Sofa(video); corrupt.Corrupt(L"leave_cream.mp4", L"realistic_sofa_v1");
    Driver failing; failing.Configure(corrupt, false, L"realistic_sofa_v1");
    failing.controller.RequestAction("desktop.sofaLeave", failing.now);
    const auto stopped = ObserveRoute(failing);
    results.Expect(stopped.poses == std::vector<SofaPose>{SofaPose::SeatedCream, SofaPose::StandingCream}
        && stopped.generations.size() == 1 && stopped.endpoint.frame && stopped.uninterrupted
        && failing.controller.CurrentSofaPose() == SofaPose::StandingCream,
        "failed sofa successor retains the last committed standing endpoint and never commits the failed exit");
    results.Expect(!Has(failing.controller, "desktop.sofaLeave") && !Has(failing.controller, "desktop.sofaChange")
        && Has(failing.controller, "desktop.sofaSit"), "failed edges disable dependent routes while preserving reachable actions");
    failing.controller.RequestAction("desktop.sofaSit", failing.now);
    const auto recovered = ObserveRoute(failing, stopped.endpoint.frame->generation);
    results.Expect(recovered.poses.back() == SofaPose::SeatedCream && recovered.generations.size() == 1,
        "a reachable action works after a corrupt graph segment");
}

void SofaQueueAndCancellation(const std::filesystem::path& video, const std::filesystem::path& poster, Results& results)
{
    Fixture fixture(poster); fixture.Sofa(video);
    fixture.Copy(video, L"reading.mp4"); fixture.Copy(video, L"greet.mp4");
    Driver driver; driver.Configure(fixture, false, L"realistic_sofa_v1");
    driver.controller.RequestAction("desktop.sofaLeave", driver.now);
    const auto first = driver.Frame();
    results.Expect(driver.controller.RequestAction("desktop.sofaChange", driver.now)
        && driver.controller.RequestAction("desktop.sofaSit", driver.now)
        && driver.controller.PendingAction() == "desktop.sofaSit" && driver.Sample().frame == first.frame,
        "sofa requests coalesce against the current segment endpoint without interrupting it");
    const auto route = ObserveRoute(driver);
    results.Expect(route.poses == std::vector<SofaPose>{SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::SeatedCream}
        && route.generations.size() == 2 && route.uninterrupted && route.opaque,
        "the latest sofa request finishes standing then sits and discards superseded exit and change routes");
    driver.controller.RequestAction("desktop.sofaLeave", driver.now); driver.controller.RequestAction("desktop.sofaChange", driver.now);
    driver.controller.Configure(fixture.Root(), true, false, L"realistic_reading_v1");
    results.Expect(driver.Sample().enabled && !driver.Sample().frame && driver.controller.CurrentAction().empty()
        && driver.controller.PendingAction().empty() && !Has(driver.controller, "desktop.sofaStand") && Has(driver.controller, "desktop.read"),
        "scene switching cancels the sofa decode and prepared action before selecting the new poster");
    driver.controller.RequestAction("desktop.greet", driver.now);
    const auto reading = driver.Frame();
    driver.controller.RequestAction("desktop.read", driver.now);
    driver.controller.Configure(fixture.Root(), true, true, L"realistic_sofa_v1"); driver.now += 1min;
    results.Expect(!driver.Sample().frame && driver.controller.CurrentAction().empty() && driver.controller.PendingAction().empty()
        && driver.controller.CurrentSofaPose() == SofaPose::SeatedCream, "returning to sofa drops stale desk frames and resets its pose");
    driver.controller.RequestAction("desktop.sofaStand", driver.now);
    results.Expect(driver.Frame().frame->generation != reading.frame->generation, "fresh sofa frames cannot alias an old desk generation");
}
}

int wmain(int argc, wchar_t** argv)
{
    const auto video = std::filesystem::absolute(argc > 1 ? std::filesystem::path(argv[1])
        : std::filesystem::path(L"output/character-resources/desktop_life_pilot_v1/realistic/video_v1/sample.mp4"));
    const auto poster = std::filesystem::absolute(argc > 2 ? std::filesystem::path(argv[2])
        : std::filesystem::path(L"output/character-resources/desktop_life_pilot_v1/realistic/poster_v1/poster.png"));
    Results results;
    try
    {
        if (!std::filesystem::is_regular_file(video) || !std::filesystem::is_regular_file(poster))
            throw std::runtime_error("Pass an existing MP4 and poster for isolated controller fixtures.");
        const bool deliveryOptionsOnly = argc > 3 && std::wstring_view(argv[3]) == L"--delivery-options-only";
        if (!deliveryOptionsOnly)
        {
            ActivationAndNoCarousel(video, poster, results);
            ManualPauseAndHold(video, poster, results);
        }
        AmbientAndLoop(video, poster, results);
        StabilizedSelectionAndFallback(video, poster, results);
        if (!deliveryOptionsOnly)
        {
            LatestQueueAndPreload(video, poster, results);
            MissingAndCorruptSuccessor(video, poster, results);
            CloseSceneSelection(video, poster, results);
            SofaRoutes(video, poster, results);
            SofaMissingAndFailure(video, poster, results);
            SofaQueueAndCancellation(video, poster, results);
            XiaomianPoseRoutes(video, poster, results);
            XiaomianMissingAndFailedRoutes(video, poster, results);
            XiaomianBlueGreetingRoutes(video, poster, results);
            XiaomianGreetingFailureIsolation(video, poster, results);
            CartoonSceneIsolationAndRoutes(video, poster, results);
            if (argc > 4) CloseSpeechMetadata(std::filesystem::absolute(argv[4]), poster, results);
            if (argc > 4) XiaomianSpeechPerClip(video, std::filesystem::absolute(argv[4]), poster, results);
            if (argc > 4) XiaomianBlueSpeechMetadata(video, std::filesystem::absolute(argv[4]), poster, results);
            if (argc > 4) CartoonSpeechIsolation(std::filesystem::absolute(argv[4]), poster, results);
        }
    }
    catch (const std::exception& error)
    {
        ++results.failures;
        std::cerr << "Test stopped: " << error.what() << '\n';
    }
    std::cout << "Desktop life controller: " << results.checks << " checks, " << results.failures << " failures.\n";
    return results.failures == 0 ? 0 : 1;
}
