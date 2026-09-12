#include "character/CharacterRoamController.h"

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <string_view>

namespace
{
using Direction = CharacterWalkDirection;
using Kind = CharacterAnimationKind;
using Clock = CharacterRoamController::Clock;
using namespace std::chrono_literals;
const Clock::time_point Start{10s};

struct Results final
{
    int checks = 0;
    int failures = 0;

    void Expect(bool condition, std::string_view message)
    {
        ++checks;
        if (!condition)
        {
            ++failures;
            std::cerr << "FAILED: " << message << '\n';
        }
    }
};

bool Near(double actual, double expected)
{
    return std::abs(actual - expected) < 0.00001;
}

bool IsInside(CharacterRootPosition position, CharacterRootSize size,
    CharacterRootWorkArea area)
{
    return position.xPx >= area.leftPx && position.yPx >= area.topPx
        && position.xPx + size.widthPx <= area.rightPx
        && position.yPx + size.heightPx <= area.bottomPx;
}

void VerifyDirectionContractAndSpeed(Results& results)
{
    struct Expected final
    {
        Direction direction;
        Kind kind;
        std::wstring_view token;
        int xSign;
        int ySign;
    };
    constexpr std::array expected{
        Expected{Direction::Front, Kind::WalkFront, L"front", 0, 1},
        Expected{Direction::FrontLeft, Kind::WalkFrontLeft, L"front_left", -1, 1},
        Expected{Direction::Left, Kind::WalkLeft, L"left", -1, 0},
        Expected{Direction::BackLeft, Kind::WalkBackLeft, L"back_left", -1, -1},
        Expected{Direction::Back, Kind::WalkBack, L"back", 0, -1},
        Expected{Direction::BackRight, Kind::WalkBackRight, L"back_right", 1, -1},
        Expected{Direction::Right, Kind::WalkRight, L"right", 1, 0},
        Expected{Direction::FrontRight, Kind::WalkFrontRight, L"front_right", 1, 1}};
    const CharacterRootPosition origin{1200.0, 1200.0};
    const CharacterRootSize size{100.0, 100.0};
    const CharacterRootWorkArea area{0.0, 0.0, 2600.0, 2600.0};
    std::set<Kind> kinds;
    std::set<std::wstring_view> tokens;
    CharacterRoamController roam;

    for (const auto& entry : expected)
    {
        results.Expect(GetCharacterWalkAnimationKind(entry.direction) == entry.kind
            && GetCharacterWalkFileToken(entry.direction) == entry.token,
            "each screen direction has its own animation and filename contract");
        kinds.insert(GetCharacterWalkAnimationKind(entry.direction));
        tokens.insert(GetCharacterWalkFileToken(entry.direction));
        const auto unit = GetCharacterWalkUnitVector(entry.direction);
        results.Expect(Near(std::hypot(unit.x, unit.y), 1.0),
            "each heading has a normalized unit vector");
        const double expectedLength = std::hypot(entry.xSign, entry.ySign);
        const std::array available{entry.direction};
        for (int iteration = 0; iteration < 12; ++iteration)
        {
            const auto plan = roam.TryCreateAutoRoamPlan(origin, size, area, 144, 40.0, 40.0, available);
            results.Expect(plan.has_value(), "a supplied heading with enough room produces a plan");
            if (!plan) continue;
            const double dx = plan->targetPosition.xPx - origin.xPx;
            const double dy = plan->targetPosition.yPx - origin.yPx;
            const double distance = std::hypot(dx, dy);
            results.Expect(plan->direction == entry.direction
                && Near(dx / distance, entry.xSign / expectedLength)
                && Near(dy / distance, entry.ySign / expectedLength),
                "the chosen clip direction agrees with the complete movement ray");
            results.Expect(distance >= 220.0 * 1.5 - 0.00001
                && distance <= 520.0 * 1.5 + 0.00001
                && Near(plan->pixelsPerSecond, 60.0),
                "distance and speed use DIP-to-pixel conversion in every direction");
            results.Expect(roam.BeginMove(origin, plan->targetPosition, size, area,
                plan->pixelsPerSecond, Start), "a directional plan starts root movement");
            const auto sample = roam.Sample(Start + 250ms);
            results.Expect(sample && !sample->completed
                && Near(std::hypot(sample->position.xPx - origin.xPx,
                    sample->position.yPx - origin.yPx), 15.0),
                "diagonal movement has the same physical speed as cardinal movement");
            const auto complete = roam.Sample(Start + 1h);
            results.Expect(complete && complete->completed && !roam.IsMoving()
                && complete->position.xPx == plan->targetPosition.xPx
                && complete->position.yPx == plan->targetPosition.yPx
                && !roam.Sample(Start + 2h),
                "arrival reports the exact destination once and stops moving");
        }
    }
    results.Expect(kinds.size() == 8 && tokens.size() == 8,
        "all eight directions remain distinct asset identities");
}

void VerifyUnavailableAndInvalidInputs(Results& results)
{
    CharacterRoamController roam;
    const CharacterRootPosition origin{300.0, 300.0};
    const CharacterRootSize size{100.0, 100.0};
    const CharacterRootWorkArea area{0.0, 0.0, 1000.0, 1000.0};
    results.Expect(!roam.TryCreateAutoRoamPlan(origin, size, area, 96, 40, 60, {})
        && !roam.IsMoving(), "missing direction assets never produce a movement plan");
    const std::array invalid{static_cast<Direction>(999)};
    results.Expect(!roam.TryCreateAutoRoamPlan(origin, size, area, 96, 40, 60, invalid),
        "an unknown direction cannot become a fallback rightward walk");
    results.Expect(!roam.TryCreateAutoRoamPlan(origin, size, area, 0, 40, 60, CharacterWalkDirections)
        && !roam.TryCreateAutoRoamPlan(origin, size, area, 96, 60, 40, CharacterWalkDirections)
        && !roam.TryCreateAutoRoamPlan(origin, size, area, 96, 0, 40, CharacterWalkDirections)
        && !roam.TryCreateAutoRoamPlan(origin, size, area, 96,
            std::numeric_limits<double>::quiet_NaN(), 40, CharacterWalkDirections),
        "invalid DPI and speed settings do not produce plans");
    results.Expect(!roam.TryCreateAutoRoamPlan({-1.0, 300.0}, size, area, 96, 40, 60, CharacterWalkDirections)
        && !roam.TryCreateAutoRoamPlan(origin, {1100.0, 100.0}, area, 96, 40, 60, CharacterWalkDirections),
        "a character outside or larger than its work area cannot start autonomous movement");
}

void VerifyBoundsAndDirectionFiltering(Results& results)
{
    CharacterRoamController roam;
    const CharacterRootSize size{100.0, 100.0};
    const CharacterRootWorkArea area{0.0, 0.0, 1000.0, 1000.0};
    constexpr std::array origins{
        CharacterRootPosition{0.0, 0.0}, CharacterRootPosition{900.0, 0.0},
        CharacterRootPosition{0.0, 900.0}, CharacterRootPosition{900.0, 900.0}};
    for (const auto origin : origins)
    {
        for (int iteration = 0; iteration < 40; ++iteration)
        {
            const auto plan = roam.TryCreateAutoRoamPlan(origin, size, area, 96, 40, 60, CharacterWalkDirections);
            results.Expect(plan && IsInside(plan->targetPosition, size, area),
                "edge planning selects an inward direction with a fully visible destination");
            if (!plan) continue;
            const auto unit = GetCharacterWalkUnitVector(plan->direction);
            const double dx = plan->targetPosition.xPx - origin.xPx;
            const double dy = plan->targetPosition.yPx - origin.yPx;
            const double distance = std::hypot(dx, dy);
            results.Expect(Near(dx, unit.x * distance) && Near(dy, unit.y * distance),
                "screen-edge limits never distort a diagonal into another heading");
            results.Expect(roam.BeginMove(origin, plan->targetPosition, size, area,
                plan->pixelsPerSecond, Start), "edge movement starts with a valid plan");
            for (const auto elapsed : {0s, 1s, 3s, 300s})
            {
                const auto sample = roam.Sample(Start + elapsed);
                results.Expect(!sample || IsInside(sample->position, size, area),
                    "all sampled root positions stay inside the work area");
            }
        }
    }

    const std::array outward{Direction::Left, Direction::Back, Direction::BackLeft};
    results.Expect(!roam.TryCreateAutoRoamPlan({0.0, 0.0}, size, area, 96, 40, 60, outward),
        "outward-only available assets do not permit sliding in a different direction");
    const std::array diagonal{Direction::FrontRight};
    const auto limited = roam.TryCreateAutoRoamPlan({780.0, 100.0}, size, area, 96, 40, 60, diagonal);
    results.Expect(limited && limited->direction == Direction::FrontRight
        && Near(limited->targetPosition.xPx - 780.0, limited->targetPosition.yPx - 100.0)
        && IsInside(limited->targetPosition, size, area),
        "the first edge reached limits diagonal distance without clipping its other axis");

    const CharacterRootWorkArea narrow{0.0, 0.0, 100.0, 1000.0};
    for (int iteration = 0; iteration < 24; ++iteration)
    {
        const auto plan = roam.TryCreateAutoRoamPlan({0.0, 400.0}, size, narrow,
            96, 40, 60, CharacterWalkDirections);
        results.Expect(plan && (plan->direction == Direction::Front || plan->direction == Direction::Back)
            && plan->targetPosition.xPx == 0.0 && IsInside(plan->targetPosition, size, narrow),
            "a work area exactly one character wide still supports vertical walking");
    }
    results.Expect(!roam.TryCreateAutoRoamPlan({0.0, 0.0}, size,
        {0.0, 0.0, 130.0, 130.0}, 96, 40, 60, CharacterWalkDirections),
        "a cramped work area without 64 DIP of useful travel produces no plan");

    const CharacterRootWorkArea negative{-1200.0, -1000.0, -100.0, 100.0};
    const auto negativePlan = roam.TryCreateAutoRoamPlan({-700.0, -500.0}, size,
        negative, 96, 40, 60, CharacterWalkDirections);
    results.Expect(negativePlan && IsInside(negativePlan->targetPosition, size, negative),
        "negative monitor coordinates retain correct bounds");
}

void VerifyCancellationAndHorizontalCompatibility(Results& results)
{
    CharacterRoamController roam;
    const CharacterRootSize size{100.0, 100.0};
    const CharacterRootWorkArea area{0.0, 0.0, 1000.0, 1000.0};
    results.Expect(roam.BeginMove({100.0, 100.0}, {500.0, 500.0}, size, area, 80.0, Start),
        "a diagonal root movement can start");
    const auto last = roam.Sample(Start + 1s);
    roam.Cancel();
    const auto stopped = roam.GetRootPosition();
    results.Expect(last && stopped && !roam.IsMoving() && !roam.Sample(Start + 2s)
        && stopped->xPx == last->position.xPx && stopped->yPx == last->position.yPx,
        "cancelling movement freezes its last sampled position without moving to the destination");

    results.Expect(roam.BeginMove({100.0, 100.0}, {500.0, 500.0}, size, area, 80.0, Start),
        "walking can restart after cancellation");
    roam.SyncRootPosition({225.0, 325.0});
    results.Expect(!roam.IsMoving() && roam.GetRootPosition()
        && roam.GetRootPosition()->xPx == 225.0 && roam.GetRootPosition()->yPx == 325.0,
        "manual placement cancels walking and becomes the new root position");
    for (int iteration = 0; iteration < 24; ++iteration)
    {
        const auto plan = roam.TryCreateHorizontalAutoRoamPlan({400.0, 300.0}, size, area, 96, 40, 60);
        results.Expect(plan && (plan->direction == Direction::Left || plan->direction == Direction::Right)
            && plan->targetPosition.yPx == 300.0,
            "the compatibility wrapper remains strictly horizontal");
    }
}
}

int main()
{
    Results results;
    VerifyDirectionContractAndSpeed(results);
    VerifyUnavailableAndInvalidInputs(results);
    VerifyBoundsAndDirectionFiltering(results);
    VerifyCancellationAndHorizontalCompatibility(results);
    std::cout << "Character directional walk: " << results.checks << " checks, "
        << results.failures << " failures\n";
    return results.failures == 0 ? 0 : 1;
}
