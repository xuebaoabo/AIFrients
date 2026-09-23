#include "character/CharacterAppearanceCatalog.h"
#include "character/CharacterDefinition.h"
#include "character/CharacterWalkDirection.h"
#include "renderer/CharacterRenderer.h"
#include "renderer/DesktopVideoLayout.h"
#include "renderer/SceneRenderer.h"

#include <Windows.h>
#include <d2d1helper.h>
#include <dwrite.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct SceneRendererTestAccess final
{
    static void DrawDialogue(SceneRenderer& scene, ID2D1RenderTarget& target, float width, float height)
    {
        scene.DrawDesktopDialogue(target, width, height);
    }
    static Microsoft::WRL::ComPtr<IDWriteTextLayout> Layout(const SceneRenderer& scene)
    {
        return scene.desktopDialogueLayout_;
    }
};

struct CharacterRendererTestAccess final
{
    static std::vector<BYTE> Capture(CharacterRenderer& renderer)
    {
        using Microsoft::WRL::ComPtr;
        constexpr UINT width = 256, height = 384;
        const auto check = [](HRESULT result)
        {
            if (FAILED(result)) throw std::runtime_error("Could not capture the isolated atlas render target.");
        };
        auto& context = *renderer.d2dDeviceContext_.Get();
        ComPtr<ID2D1Image> previousTarget;
        context.GetTarget(previousTarget.GetAddressOf());
        D2D1_MATRIX_3X2_F previousTransform{};
        context.GetTransform(&previousTransform);
        float previousDpiX = 0.0f, previousDpiY = 0.0f;
        context.GetDpi(&previousDpiX, &previousDpiY);
        const auto pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        ComPtr<ID2D1Bitmap1> target;
        check(context.CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, pixelFormat, 96.0f, 96.0f), target.GetAddressOf()));
        context.SetTarget(target.Get());
        context.SetDpi(96.0f, 96.0f);
        context.SetTransform(D2D1::Matrix3x2F::Identity());
        context.BeginDraw();
        context.Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        renderer.DrawCharacter(context, {128.0f, 370.0f, 0.25f}, {});
        const auto drawResult = context.EndDraw();
        context.SetTarget(previousTarget.Get());
        context.SetTransform(previousTransform);
        context.SetDpi(previousDpiX, previousDpiY);
        check(drawResult);
        ComPtr<ID2D1Bitmap1> readable;
        check(context.CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                pixelFormat, 96.0f, 96.0f), readable.GetAddressOf()));
        check(readable->CopyFromBitmap(nullptr, target.Get(), nullptr));
        D2D1_MAPPED_RECT mapped{};
        check(readable->Map(D2D1_MAP_OPTIONS_READ, &mapped));
        std::vector<BYTE> result(static_cast<std::size_t>(width) * height * 4);
        for (UINT row = 0; row < height; ++row)
            std::copy_n(mapped.bits + row * mapped.pitch, width * 4, result.data() + row * width * 4);
        check(readable->Unmap());
        return result;
    }

    static bool SharesAtlasBitmap(const CharacterRenderer& renderer, CharacterAnimationKind kind)
    {
        for (const auto& clip : renderer.animationClips_)
        {
            if (clip.kind != kind || clip.frames.size() != 8) continue;
            return std::all_of(clip.frames.begin(), clip.frames.end(), [&](const auto& frame)
                { return frame.bitmap.Get() == clip.frames.front().bitmap.Get(); });
        }
        return false;
    }

    static bool HasAuthoredExpression(const CharacterRenderer& renderer, CharacterExpression expression)
    {
        const auto selected = renderer.characterBitmaps_.find(expression);
        const auto idle = renderer.characterBitmaps_.find(CharacterExpression::Idle);
        return selected != renderer.characterBitmaps_.end() && selected->second != nullptr
            && idle != renderer.characterBitmaps_.end()
            && (expression == CharacterExpression::Idle || selected->second.Get() != idle->second.Get());
    }

    static bool IsOwnIdleWithoutAnimation(const CharacterRenderer& renderer)
    {
        const auto idle = renderer.characterBitmaps_.find(CharacterExpression::Idle);
        return idle != renderer.characterBitmaps_.end()
            && renderer.currentCharacterBitmap_.Get() == idle->second.Get()
            && renderer.currentAnimationBitmap_ == nullptr
            && !renderer.currentAnimationSourceRectangle_ && !renderer.currentAnimationDestinationRegion_;
    }
};

namespace
{
using Microsoft::WRL::ComPtr;
constexpr unsigned int WindowWidth = 480;
constexpr unsigned int WindowHeight = 720;
constexpr auto Expressions = []
{
    std::array<CharacterExpression, CharacterExpressions.size()> expressions{};
    for (std::size_t index = 0; index < expressions.size(); ++index)
        expressions[index] = CharacterExpressions[index].expression;
    return expressions;
}();

struct TestResults final
{
    unsigned int assertions = 0;
    unsigned int failures = 0;
    unsigned int appearances = 0;
    unsigned int combinations = 0;
    unsigned int animationFrames = 0;
    unsigned int sceneAppearances = 0;
    unsigned int sceneRenders = 0;
    unsigned int renders = 0;

    void Expect(bool condition, std::string_view description)
    {
        ++assertions;
        if (!condition)
        {
            ++failures;
            std::cerr << "FAILED: " << description << '\n';
        }
    }
};

void CheckResult(HRESULT result, const char* operation)
{
    if (FAILED(result))
    {
        std::ostringstream message;
        message << operation << " failed: HRESULT 0x" << std::hex << static_cast<unsigned long>(result);
        throw std::runtime_error(message.str());
    }
}

class ComApartment final
{
public:
    ComApartment() { CheckResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), "CoInitializeEx"); }
    ~ComApartment() { CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
};

class HiddenTestWindow final
{
public:
    HiddenTestWindow()
    {
        instance_ = GetModuleHandleW(nullptr);
        className_ = L"AIFriendsCharacterPackRenderTests-" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.hInstance = instance_;
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.lpszClassName = className_.c_str();
        if (!RegisterClassExW(&windowClass))
        {
            throw std::runtime_error("Could not register the hidden test window class.");
        }
        window_ = CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            className_.c_str(), L"AIFriends isolated renderer test", WS_POPUP,
            0, 0, WindowWidth, WindowHeight, nullptr, nullptr, instance_, nullptr);
        if (!window_)
        {
            UnregisterClassW(className_.c_str(), instance_);
            throw std::runtime_error("Could not create the hidden test window.");
        }
        // Deliberately never show or activate this window.
    }

    ~HiddenTestWindow()
    {
        if (window_) DestroyWindow(window_);
        UnregisterClassW(className_.c_str(), instance_);
    }

    HiddenTestWindow(const HiddenTestWindow&) = delete;
    HiddenTestWindow& operator=(const HiddenTestWindow&) = delete;
    [[nodiscard]] HWND Get() const noexcept { return window_; }

private:
    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    std::wstring className_;
};

std::filesystem::path ExecutableDirectory()
{
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size())
    {
        throw std::runtime_error("Could not resolve the test executable directory.");
    }
    return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
}

std::filesystem::path ResolveAssetRoot(int argc, wchar_t** argv, const std::filesystem::path& executableDirectory)
{
    auto root = std::filesystem::absolute(argc > 1 ? std::filesystem::path(argv[1]) : executableDirectory).lexically_normal();
    if (root.filename() == L"assets" && std::filesystem::is_directory(root / L"characters"))
    {
        root = root.parent_path();
    }
    if (!std::filesystem::is_directory(root / L"assets" / L"characters"))
    {
        throw std::runtime_error("Pass the installation/repository root or its assets directory; assets/characters was not found.");
    }
    return root;
}

std::filesystem::path FixturePath(const std::filesystem::path& root, const std::filesystem::path& relative)
{
    if (relative.empty() || relative.is_absolute())
    {
        throw std::runtime_error("Test fixtures require a nonempty relative asset path.");
    }
    for (const auto& part : relative)
    {
        if (part == L"..") throw std::runtime_error("A fixture cannot leave its dedicated output directory.");
    }
    const auto path = (root / relative).lexically_normal();
    std::filesystem::create_directories(path.parent_path());
    return path;
}

void CopyFixture(const std::filesystem::path& source, const std::filesystem::path& destination)
{
    std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing);
}

void WriteCorruptImage(const std::filesystem::path& destination)
{
    std::ofstream output(destination, std::ios::binary | std::ios::trunc);
    output << "This is an intentionally invalid PNG test fixture.\n";
    output.close();
    if (!output) throw std::runtime_error("Could not write the invalid image fixture.");
}

void WriteSolidPng(const std::filesystem::path& destination, UINT width, UINT height,
    std::vector<BYTE> pixels = {}, double dpi = 96.0)
{
    ComPtr<IWICImagingFactory> factory;
    CheckResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())), "Create fixture WIC factory");
    ComPtr<IWICStream> stream;
    CheckResult(factory->CreateStream(stream.GetAddressOf()), "Create fixture stream");
    CheckResult(stream->InitializeFromFilename(destination.c_str(), GENERIC_WRITE), "Open fixture PNG");
    ComPtr<IWICBitmapEncoder> encoder;
    CheckResult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()), "Create fixture PNG encoder");
    CheckResult(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize fixture encoder");
    ComPtr<IWICBitmapFrameEncode> frame;
    CheckResult(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr), "Create fixture frame");
    CheckResult(frame->Initialize(nullptr), "Initialize fixture frame");
    CheckResult(frame->SetSize(width, height), "Set fixture dimensions");
    CheckResult(frame->SetResolution(dpi, dpi), "Set fixture resolution");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    CheckResult(frame->SetPixelFormat(&format), "Set fixture pixel format");
    if (!IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA))
    {
        throw std::runtime_error("Fixture encoder did not accept BGRA pixels.");
    }
    if (pixels.empty()) pixels.assign(static_cast<std::size_t>(width) * height * 4, 255);
    if (pixels.size() != static_cast<std::size_t>(width) * height * 4)
        throw std::invalid_argument("Fixture pixels must match the PNG dimensions.");
    CheckResult(frame->WritePixels(height, width * 4, static_cast<UINT>(pixels.size()), pixels.data()), "Write fixture pixels");
    CheckResult(frame->Commit(), "Commit fixture frame");
    CheckResult(encoder->Commit(), "Commit fixture PNG");
}

void WriteOnePixelPng(const std::filesystem::path& destination)
{
    WriteSolidPng(destination, 1, 1);
}

bool SameRectangle(const RECT& left, const RECT& right) noexcept
{
    return left.left == right.left && left.top == right.top
        && left.right == right.right && left.bottom == right.bottom;
}

void Render(CharacterRenderer& renderer, TestResults& results)
{
    renderer.Render();
    ++results.renders;
    const RECT bounds = renderer.GetCharacterClientRectangle();
    results.Expect(renderer.IsPresentationReady() && bounds.right > bounds.left && bounds.bottom > bounds.top,
        "a rendered character retains a ready surface and nonempty body bounds");
}

void VerifyCatalogMatrix(CharacterRenderer& renderer, const std::filesystem::path& root, TestResults& results)
{
    for (const auto& appearance : GetCharacterAppearances())
    {
        const auto definition = CharacterDefinition::CreateXiaomian(appearance.id);
        for (const auto& expression : definition.GetExpressionAssets())
        {
            results.Expect(std::filesystem::is_regular_file(root / expression.relativePath),
                "the packaged expression image exists");
        }
        renderer.LoadCharacterAssets(definition, root);
        std::vector<CharacterPose> poses{CharacterPose::None};
        for (const auto& pose : definition.GetPoseAssets())
        {
            results.Expect(renderer.IsPoseAvailable(pose.pose), "registered packaged pose exists");
            poses.push_back(pose.pose);
        }
        std::vector<CharacterEffect> effects{CharacterEffect::None};
        for (const auto& effect : definition.GetEffectAssets())
        {
            results.Expect(renderer.IsEffectAvailable(effect.effect), "packaged effect decodes successfully");
            effects.push_back(effect.effect);
        }

        // Pose stays outside the other loops to avoid re-decoding the large pose
        // images for every expression/effect combination.
        for (const auto pose : poses)
        {
            for (const auto effect : effects)
            {
                renderer.SetVisualState(CharacterVisualState{pose, effect, 0.8f, -8.0f, 1.08f});
                if (pose != CharacterPose::None)
                {
                    results.Expect(renderer.IsPoseAvailable(pose), "selected packaged pose decodes with the configured canvas");
                }
                for (const auto expression : Expressions)
                {
                    renderer.SetExpression(expression);
                    Render(renderer, results);
                    ++results.combinations;
                }
            }
        }
        if (poses.size() > 7)
        {
            renderer.SetVisualState(CharacterVisualState{poses[1]});
            Render(renderer, results);
            results.Expect(renderer.IsPoseAvailable(poses[1]), "an evicted pose can be selected and decoded again");
        }

        renderer.SetVisualState({});
        for (const auto& clip : definition.GetAnimationClips())
        {
            results.Expect(renderer.IsAnimationClipAvailable(clip.GetKind(), clip.GetBaseExpression()),
                "existing packaged animation remains available");
            renderer.SetExpression(clip.GetBaseExpression());
            for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
            {
                results.Expect(renderer.SetAnimationFrame(clip.GetKind(), clip.GetBaseExpression(), index),
                    "existing animation frame can be selected");
                Render(renderer, results);
                ++results.animationFrames;
            }
        }
        ++results.appearances;
        std::wcout << L"Rendered appearance: " << appearance.id << L"\n";
    }
}

void VerifyBoundsAndFailedSwitch(CharacterRenderer& renderer, const std::filesystem::path& assetRoot,
    const std::filesystem::path& outputRoot, TestResults& results)
{
    const auto definition = CharacterDefinition::CreateXiaomian(L"cream_knit_v1");
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetExpression(CharacterExpression::Smile);
    renderer.SetVisualState(CharacterVisualState{CharacterPose::Welcome});
    Render(renderer, results);
    const RECT bodyBounds = renderer.GetCharacterClientRectangle();
    renderer.SetVisualState(CharacterVisualState{CharacterPose::Welcome, CharacterEffect::Sparkle, 1.0f, -200.0f, 4.0f});
    Render(renderer, results);
    results.Expect(SameRectangle(bodyBounds, renderer.GetCharacterClientRectangle()), "large decorative effect never enlarges body hit bounds");
    results.Expect(!renderer.IsPointInCharacterBounds(POINT{bodyBounds.left - 1, bodyBounds.top}),
        "decoration does not turn the area outside the body into an interaction target");
    results.Expect(renderer.IsPointInCharacterBounds(POINT{
        bodyBounds.left + (bodyBounds.right - bodyBounds.left) / 2,
        bodyBounds.top + (bodyBounds.bottom - bodyBounds.top) / 2}), "body remains interactive");

    const auto emptyRoot = outputRoot / L"empty-theme";
    std::filesystem::create_directories(emptyRoot);
    bool rejectedMissingDefault = false;
    try
    {
        renderer.LoadCharacterAssets(CharacterDefinition::CreateXiaomian(L"winter_v1"), emptyRoot);
    }
    catch (const std::exception&)
    {
        rejectedMissingDefault = true;
    }
    results.Expect(rejectedMissingDefault, "missing default image rejects the theme switch");
    results.Expect(renderer.IsPresentationReady() && renderer.IsPoseAvailable(CharacterPose::Welcome)
        && renderer.IsEffectAvailable(CharacterEffect::Sparkle), "failed theme switch retains the old character and optional assets");
    results.Expect(SameRectangle(bodyBounds, renderer.GetCharacterClientRectangle()), "failed theme switch preserves old body geometry");
    Render(renderer, results); // No SetExpression: the old active bitmap must survive.

    const auto wrongRoot = outputRoot / L"wrong-default-size";
    WriteOnePixelPng(FixturePath(wrongRoot, definition.GetAssetRelativePath(CharacterExpression::Idle)));
    bool rejectedWrongDefault = false;
    try
    {
        renderer.LoadCharacterAssets(definition, wrongRoot);
    }
    catch (const std::invalid_argument&)
    {
        rejectedWrongDefault = true;
    }
    results.Expect(rejectedWrongDefault, "wrong-sized default image rejects the theme switch");
    Render(renderer, results);
    results.Expect(renderer.IsPoseAvailable(CharacterPose::Welcome), "wrong-sized default retains old pose registrations");

    renderer.SetVisualState(CharacterVisualState{CharacterPose::Welcome, CharacterEffect::Hearts,
        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity()});
    Render(renderer, results);
    results.Expect(SameRectangle(bodyBounds, renderer.GetCharacterClientRectangle()), "invalid effect parameters do not corrupt body placement");
}

void VerifyOptionalFailuresAndCache(CharacterRenderer& renderer, const std::filesystem::path& assetRoot,
    const std::filesystem::path& outputRoot, TestResults& results)
{
    const auto definition = CharacterDefinition::CreateXiaomian(L"cream_knit_v1");
    const auto& poses = definition.GetPoseAssets();
    if (poses.size() < 7) throw std::runtime_error("The cache test needs at least seven registered poses.");
    const auto fixtureRoot = outputRoot / L"optional-fixtures";
    const auto defaultRelative = definition.GetAssetRelativePath(CharacterExpression::Idle);
    const auto sourceDefault = assetRoot / defaultRelative;
    CopyFixture(sourceDefault, FixturePath(fixtureRoot, defaultRelative));
    const auto corruptPath = FixturePath(fixtureRoot, poses[0].relativePath);
    const auto wrongSizePath = FixturePath(fixtureRoot, poses[1].relativePath);
    WriteCorruptImage(corruptPath);
    WriteOnePixelPng(wrongSizePath);
    WriteCorruptImage(FixturePath(fixtureRoot, definition.GetAssetRelativePath(CharacterExpression::Laughing)));
    WriteOnePixelPng(FixturePath(fixtureRoot, definition.GetAssetRelativePath(CharacterExpression::Excited)));
    renderer.LoadCharacterAssets(definition, fixtureRoot);
    results.Expect(renderer.IsPoseAvailable(poses[0].pose), "existing pose files are registered before lazy decode");
    results.Expect(!renderer.IsEffectAvailable(CharacterEffect::Hearts), "missing optional effect disables only that effect");
    for (const auto expression : Expressions)
    {
        renderer.SetExpression(expression);
        Render(renderer, results);
    }
    renderer.SetVisualState(CharacterVisualState{poses[0].pose});
    results.Expect(!renderer.IsPoseAvailable(poses[0].pose), "corrupt optional pose is disabled after lazy decode");
    Render(renderer, results);
    renderer.SetVisualState(CharacterVisualState{poses[1].pose});
    results.Expect(!renderer.IsPoseAvailable(poses[1].pose), "wrong-sized optional pose falls back without breaking the theme");
    Render(renderer, results);

    // Repair the source file. The current theme must still suppress retries;
    // only an explicit resource reload re-enables a previously failed pose.
    CopyFixture(sourceDefault, corruptPath);
    renderer.SetVisualState(CharacterVisualState{poses[0].pose});
    Render(renderer, results);
    results.Expect(!renderer.IsPoseAvailable(poses[0].pose), "a failed pose is not retried on every selection");
    renderer.LoadCharacterAssets(definition, fixtureRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    renderer.SetVisualState(CharacterVisualState{poses[0].pose});
    Render(renderer, results);
    results.Expect(renderer.IsPoseAvailable(poses[0].pose), "explicit theme reload permits a repaired pose to load");

    // Pose zero was already repaired. Its decoded bitmap may retain a WIC file
    // handle, so do not overwrite a file that is currently in the renderer cache.
    for (std::size_t index = 1; index < 7; ++index)
    {
        CopyFixture(sourceDefault, FixturePath(fixtureRoot, poses[index].relativePath));
    }
    renderer.LoadCharacterAssets(definition, fixtureRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    for (std::size_t index = 0; index < 7; ++index)
    {
        renderer.SetVisualState(CharacterVisualState{poses[index].pose});
        Render(renderer, results);
        results.Expect(renderer.IsPoseAvailable(poses[index].pose), "seven sequential valid poses render successfully");
    }
    // Corrupt only private test fixtures. A cache miss now becomes observable
    // without a production-only cache inspection API.
    WriteCorruptImage(corruptPath);
    renderer.SetVisualState(CharacterVisualState{poses[0].pose});
    Render(renderer, results);
    results.Expect(!renderer.IsPoseAvailable(poses[0].pose), "oldest pose was evicted after selecting a seventh image");
    renderer.SetVisualState({});
    renderer.SetVisualState(CharacterVisualState{poses[6].pose});
    Render(renderer, results);
    results.Expect(renderer.IsPoseAvailable(poses[6].pose), "recently used pose remains available after the oldest cache entry fails");
}

void VerifyDirectionalWalkingAssets(CharacterRenderer& renderer, const std::filesystem::path& assetRoot,
    const std::filesystem::path& outputRoot, TestResults& results, std::wstring_view appearanceId)
{
    const auto definition = CharacterDefinition::CreateXiaomian(appearanceId, false, true);
    const auto appearanceRoot = std::filesystem::path(L"assets/characters/xiaomian/character_pack_v03") / appearanceId;
    const auto newWalkRoot = appearanceRoot / L"walk_8dir_v1";
    results.Expect(definition.GetAnimationClips().size() == CharacterWalkDirections.size(),
        "the runtime factory registers only eight directional walk clips");
    results.Expect(!definition.FindAnimationClip(CharacterAnimationKind::Blink, CharacterExpression::Idle)
        && !definition.FindAnimationClip(CharacterAnimationKind::Speaking, CharacterExpression::Idle)
        && !definition.FindAnimationClip(CharacterAnimationKind::TurnClockwise, CharacterExpression::Idle)
        && !definition.FindAnimationClip(CharacterAnimationKind::TurnToLeft, CharacterExpression::Idle),
        "enabling directional walking does not enable discarded blink, mouth or turn sequences");

    const auto clipFor = [&](CharacterWalkDirection direction) -> const CharacterAnimationClip&
    {
        const auto* clip = definition.FindAnimationClip(
            GetCharacterWalkAnimationKind(direction), CharacterExpression::Idle);
        if (!clip || clip->GetFrames().size() != 8)
            throw std::runtime_error("The directional renderer test needs eight frames in each walk clip.");
        return *clip;
    };
    for (const auto direction : CharacterWalkDirections)
    {
        const auto& clip = clipFor(direction);
        results.Expect(clip.GetTotalDuration() == std::chrono::milliseconds(1420),
            "each PNG direction preserves its authored 1420-millisecond landing cycle");
        for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
        {
            const auto& frame = clip.GetFrames()[index];
            const auto expectedPath = newWalkRoot / (L"walk_"
                + std::wstring(GetCharacterWalkFileToken(direction)) + L"_0"
                + std::to_wstring(index + 1) + L".png");
            results.Expect(frame.relativePath && *frame.relativePath == expectedPath,
                "directional frames use their new package and explicit playback-order filename");
        }
    }

    results.Expect(!definition.GetWalkingProfile(),
        "generated PNGs do not inherit the mannequin's calibrated stride");
    results.Expect(definition.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::AuthoredFrameDurations,
        "generated PNGs keep the same landing rhythm in preview and automatic roaming");
    std::size_t packagedPngCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(assetRoot / newWalkRoot))
        if (entry.is_regular_file() && entry.path().extension() == L".png") ++packagedPngCount;
    results.Expect(packagedPngCount == 64,
        "the installed walking package contains exactly 64 PNG files");
    for (const auto& clip : definition.GetAnimationClips())
        for (const auto& frame : clip.GetFrames())
            results.Expect(frame.relativePath
                && std::filesystem::is_regular_file(assetRoot / *frame.relativePath),
                "each required walking PNG exists in the actual asset root");
    std::set<std::filesystem::path> expressionPaths;
    for (const auto& asset : definition.GetExpressionAssets())
    {
        expressionPaths.insert(asset.relativePath);
        results.Expect(std::filesystem::is_regular_file(assetRoot / asset.relativePath),
            "each required expression exists in the actual asset root");
    }
    results.Expect(expressionPaths.size() == 28, "the outfit provides 28 distinct expression paths");

    // Exercise the shipped artwork before constructing any failure fixtures.
    // These 64 selections use the same WIC/Direct2D loader as the desktop pet.
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetVisualState({});
    renderer.SetExpression(CharacterExpression::Idle);
    // Loading clears the last rendered bounds; establish the idle baseline
    // with a real draw before comparing it against any walking frame.
    Render(renderer, results);
    const auto initialBounds = renderer.GetCharacterClientRectangle();
    const auto initialScale = renderer.GetFloatingImageScale();
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        results.Expect(renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle),
            "each complete direction passes WIC decoding and becomes available");
        for (std::size_t index = 0; index < clipFor(direction).GetFrames().size(); ++index)
        {
            results.Expect(renderer.SetAnimationFrame(kind, CharacterExpression::Idle, index),
                "each of the 64 actual PNG frames is selectable in the production renderer");
            Render(renderer, results);
            ++results.animationFrames;
            results.Expect(SameRectangle(initialBounds, renderer.GetCharacterClientRectangle())
                && renderer.GetFloatingImageScale() == initialScale,
                "walking frames preserve the fixed canvas anchor and rendering scale");
        }
        results.Expect(!renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 8),
            "a complete direction rejects a ninth frame");
    }
    renderer.ClearAnimationFrame();
    for (const auto expression : Expressions)
    {
        renderer.SetExpression(expression);
        Render(renderer, results);
    }
    ++results.appearances;

    const auto copyExpressions = [&](const std::filesystem::path& fixtureRoot)
    {
        for (const auto& asset : definition.GetExpressionAssets())
            CopyFixture(assetRoot / asset.relativePath, FixturePath(fixtureRoot, asset.relativePath));
    };
    const auto expectNoDirection = [&]()
    {
        for (const auto direction : CharacterWalkDirections)
        {
            const auto kind = GetCharacterWalkAnimationKind(direction);
            results.Expect(!renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle)
                && !renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 0),
                "a missing or rejected direction never exposes a selectable partial animation");
        }
    };

    // These private build fixtures exercise WIC decoding, not walking artwork.
    // Existing PNGs are copied only below the unique test output directory.
    const auto missingRoot = outputRoot / L"walk-missing";
    copyExpressions(missingRoot);
    if (appearanceId != L"cream_knit_v1")
    {
        const auto cream = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", false, true);
        for (const auto& clip : cream.GetAnimationClips())
            for (const auto& frame : clip.GetFrames())
                CopyFixture(assetRoot / *frame.relativePath, FixturePath(missingRoot, *frame.relativePath));
    }
    const auto oldDefinition = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", true);
    for (const auto kind : {CharacterAnimationKind::WalkLeft, CharacterAnimationKind::WalkRight})
    {
        const auto* oldClip = oldDefinition.FindAnimationClip(kind, CharacterExpression::Idle);
        if (!oldClip) throw std::runtime_error("The test needs the retained B01-B06 walk definitions.");
        for (const auto& frame : oldClip->GetFrames())
        {
            if (!frame.relativePath) throw std::runtime_error("A retained walking frame must have an image path.");
            CopyFixture(assetRoot / *frame.relativePath, FixturePath(missingRoot, *frame.relativePath));
        }
    }
    renderer.LoadCharacterAssets(definition, missingRoot);
    renderer.SetVisualState({});
    expectNoDirection();
    for (const auto expression : Expressions)
    {
        renderer.SetExpression(expression);
        renderer.ClearAnimationFrame();
        Render(renderer, results);
    }
    results.Expect(!renderer.IsAnimationClipAvailable(CharacterAnimationKind::WalkLeft, CharacterExpression::Idle)
        && !renderer.IsAnimationClipAvailable(CharacterAnimationKind::WalkRight, CharacterExpression::Idle),
        "retained B01-B06 left/right files cannot substitute for a missing new directional package");

    const auto mixedRoot = outputRoot / L"walk-mixed";
    copyExpressions(mixedRoot);
    const auto sourceImage = assetRoot / definition.GetAssetRelativePath(CharacterExpression::Idle);
    for (const auto direction : {CharacterWalkDirection::FrontRight,
        CharacterWalkDirection::Left, CharacterWalkDirection::Back})
    {
        const auto& frames = clipFor(direction).GetFrames();
        for (std::size_t index = 0; index < frames.size(); ++index)
        {
            // Leave a middle frame missing, so the decoder must discard frames
            // already loaded for this direction instead of exposing a prefix.
            if (direction == CharacterWalkDirection::Left && index == 4) continue;
            const auto path = FixturePath(mixedRoot, *frames[index].relativePath);
            if (direction == CharacterWalkDirection::Back && index == 4)
                WriteCorruptImage(path);
            else
                CopyFixture(sourceImage, path);
        }
    }
    renderer.LoadCharacterAssets(definition, mixedRoot);
    renderer.SetVisualState({});
    renderer.SetExpression(CharacterExpression::Idle);
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        results.Expect(renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle)
            == (direction == CharacterWalkDirection::FrontRight),
            "only the complete decodable direction becomes available to the runtime planner");
    }
    for (const auto direction : {CharacterWalkDirection::Left, CharacterWalkDirection::Back})
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        results.Expect(!renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 0)
            && !renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 7),
            "one missing or corrupt middle frame disables its entire direction");
    }
    const auto loadedKind = CharacterAnimationKind::WalkFrontRight;
    for (std::size_t index = 0; index < 8; ++index)
    {
        results.Expect(renderer.SetAnimationFrame(loadedKind, CharacterExpression::Idle, index),
            "every frame of the complete diagonal direction loads through the real renderer");
        Render(renderer, results);
        ++results.animationFrames;
    }
    renderer.ClearAnimationFrame();
    renderer.SetExpression(CharacterExpression::Smile);
    Render(renderer, results);
    results.Expect(!renderer.SetAnimationFrame(loadedKind, CharacterExpression::Idle, 8),
        "a complete direction still rejects an out-of-range frame");
    Render(renderer, results);

    // A subsequent load must remove previously available directional frames.
    renderer.LoadCharacterAssets(definition, missingRoot);
    expectNoDirection();
    renderer.SetVisualState({});
    renderer.SetExpression(CharacterExpression::Sad);
    Render(renderer, results);
}

void VerifyThreeDimensionalWalkingAssets(CharacterRenderer& renderer,
    const std::filesystem::path& assetRoot, const std::filesystem::path& outputRoot, TestResults& results)
{
    const auto definition = CharacterDefinition::CreateXiaomian(L"walk_3d_trial_v1", false, true);
    const std::filesystem::path relativeRoot = L"assets/characters/xiaomian/walk_3d_trial_v1";
    results.Expect(definition.GetAppearanceId() == L"walk_3d_trial_v1"
        && definition.GetAnimationClips().size() == 8,
        "the 3D renderer test selects the independent eight-direction appearance");
    const auto& profile = definition.GetWalkingProfile();
    if (!profile) throw std::runtime_error("The real 3D resource test requires its calibrated walking profile.");
    std::set<std::filesystem::path> expectedPaths{relativeRoot / L"idle.png"};
    for (const auto& clip : definition.GetAnimationClips())
        for (const auto& frame : clip.GetFrames())
            if (frame.relativePath) expectedPaths.insert(*frame.relativePath);
    results.Expect(expectedPaths.size() == 65,
        "the packaged 3D appearance resolves 64 real walk images and one idle image");
    std::size_t packagedPngCount = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(assetRoot / relativeRoot))
        if (entry.is_regular_file() && entry.path().extension() == L".png") ++packagedPngCount;
    results.Expect(packagedPngCount == 65, "the installed 3D package contains exactly 65 PNG files");
    for (const auto& path : expectedPaths)
        results.Expect(std::filesystem::is_regular_file(assetRoot / path),
            "each required 3D PNG exists in the actual asset root");

    // Load the actual shipped art through the normal WIC/Direct2D pipeline.
    // No stand-in image is supplied for this 64-frame coverage pass.
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetVisualState({});
    for (const auto expression : Expressions)
    {
        results.Expect(definition.GetAssetRelativePath(expression) == relativeRoot / L"idle.png",
            "3D expression fallback never resolves to a cream image");
        renderer.SetExpression(expression);
        Render(renderer, results);
    }
    renderer.SetExpression(CharacterExpression::Idle);
    const auto originalScale = renderer.GetFloatingImageScale();
    const auto originalSpeed = profile->CalculatePixelsPerSecond(originalScale, std::chrono::milliseconds(1333));
    results.Expect(originalScale > 0.0f && originalSpeed.has_value(),
        "the actual floating renderer supplies a usable scale for calibrated movement");
    const auto initialBounds = renderer.GetCharacterClientRectangle();
    results.Expect(std::abs((initialBounds.right - initialBounds.left) - 1024.0 * originalScale) <= 2.0,
        "the exposed image scale agrees with the canvas width actually rendered");
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        const auto* clip = definition.FindAnimationClip(kind, CharacterExpression::Idle);
        if (!clip || clip->GetFrames().size() != 8)
            throw std::runtime_error("The real 3D resource test requires eight frames in every direction.");
        results.Expect(renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle),
            "each complete real 3D direction passes WIC decoding and becomes available");
        for (std::size_t index = 0; index < 8; ++index)
        {
            const auto expectedPath = relativeRoot / L"walk" / (L"walk_"
                + std::wstring(GetCharacterWalkFileToken(direction)) + L"_0"
                + std::to_wstring(index + 1) + L".png");
            results.Expect(clip->GetFrames()[index].relativePath == expectedPath,
                "the rendered direction and frame select the expected 3D source image");
            results.Expect(renderer.SetAnimationFrame(kind, CharacterExpression::Idle, index),
                "each of the 64 actual 3D frames can be selected in the production renderer");
            Render(renderer, results);
            ++results.animationFrames;
            results.Expect(SameRectangle(initialBounds, renderer.GetCharacterClientRectangle())
                && renderer.GetFloatingImageScale() == originalScale,
                "walking preserves the fixed canvas anchor and scale across every frame and direction");
        }
        results.Expect(!renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 8),
            "a real 3D direction rejects a ninth frame");
    }
    renderer.ClearAnimationFrame();
    renderer.Resize(WindowWidth * 2, WindowHeight * 2);
    Render(renderer, results);
    const auto largerScale = renderer.GetFloatingImageScale();
    const auto largerSpeed = profile->CalculatePixelsPerSecond(largerScale, std::chrono::milliseconds(1333));
    results.Expect(std::abs(largerScale - originalScale * 2.0f) < 0.000001f
        && originalSpeed && largerSpeed && std::abs(*largerSpeed - *originalSpeed * 2.0) < 0.000001,
        "resizing the actual floating surface doubles rendered scale and calibrated movement speed together");
    renderer.Resize(WindowWidth, WindowHeight);
    Render(renderer, results);

    // Copy genuine 3D frames into a private test root, omitting a middle frame.
    // Never remove or rename the user's runtime assets to exercise a failure.
    const auto missingRoot = outputRoot / L"3d-walk-missing-middle";
    const auto omitted = relativeRoot / L"walk/walk_left_05.png";
    for (const auto& relative : expectedPaths)
        if (relative != omitted) CopyFixture(assetRoot / relative, FixturePath(missingRoot, relative));
    renderer.LoadCharacterAssets(definition, missingRoot);
    renderer.SetVisualState({});
    renderer.SetExpression(CharacterExpression::Idle);
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        const bool expectedAvailable = direction != CharacterWalkDirection::Left;
        results.Expect(renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle) == expectedAvailable,
            "one missing middle PNG disables only its whole 3D direction");
        for (const auto index : {std::size_t{0}, std::size_t{7}})
            results.Expect(renderer.SetAnimationFrame(kind, CharacterExpression::Idle, index) == expectedAvailable,
                "a missing middle frame never exposes a partial prefix or suffix of its 3D direction");
    }
    renderer.ClearAnimationFrame();
    renderer.SetExpression(CharacterExpression::Sad);
    Render(renderer, results);
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    results.Expect(renderer.IsAnimationClipAvailable(CharacterAnimationKind::WalkLeft, CharacterExpression::Idle)
        && renderer.SetAnimationFrame(CharacterAnimationKind::WalkLeft, CharacterExpression::Idle, 4),
        "reloading the complete real package restores the previously missing direction");
    Render(renderer, results);

    const auto cream = CharacterDefinition::CreateXiaomian(L"cream_knit_v1");
    renderer.LoadCharacterAssets(cream, assetRoot);
    renderer.SetVisualState({});
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        results.Expect(!renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle)
            && !renderer.SetAnimationFrame(kind, CharacterExpression::Idle, 0),
            "switching back to ordinary cream releases all previously loaded 3D directions");
    }
    for (const auto expression : Expressions)
    {
        renderer.SetExpression(expression);
        Render(renderer, results);
    }
    results.Expect(renderer.IsPoseAvailable(CharacterPose::Welcome)
        && renderer.IsEffectAvailable(CharacterEffect::Hearts),
        "switching back to cream restores its own optional artwork");
    ++results.appearances;
}

void VerifyDesktopScene(CharacterRenderer& renderer, const std::filesystem::path& assetRoot, TestResults& results)
{
    AIFriendsRuntimeConfig config = AIFriendsRuntimeConfig::BuiltInDefaults();
    SceneRenderer scene(renderer, config);
    scene.LoadAssets(assetRoot);
    results.Expect(scene.IsBackgroundLoaded(), "desktop scene background loads for the shared renderer test");
    const auto draw = [&](const CharacterMotionTransform& motion)
    {
        scene.Render(motion);
        ++results.sceneRenders;
        ++results.renders;
        const RECT bounds = renderer.GetCharacterClientRectangle();
        results.Expect(renderer.IsPresentationReady() && bounds.right > bounds.left && bounds.bottom > bounds.top,
            "desktop scene draws a ready character with nonempty bounds");
    };
    for (const auto& appearance : GetCharacterAppearances())
    {
        const auto definition = CharacterDefinition::CreateXiaomian(appearance.id);
        renderer.LoadCharacterAssets(definition, assetRoot);
        renderer.SetVisualState({});
        for (const auto expression : Expressions)
        {
            renderer.SetExpression(expression);
            draw({});
        }
        renderer.SetExpression(CharacterExpression::Idle);
        const auto pose = definition.GetPoseAssets().empty()
            ? CharacterPose::None : definition.GetPoseAssets().front().pose;
        renderer.SetVisualState(CharacterVisualState{pose});
        const CharacterMotionTransform motion{0.01f, -0.004f, 1.015f};
        draw(motion);
        const RECT poseBounds = renderer.GetCharacterClientRectangle();
        renderer.SetVisualState(CharacterVisualState{pose, CharacterEffect::Hearts, 0.9f, -12.0f, 1.2f});
        draw(motion);
        const bool hasHearts = std::any_of(definition.GetEffectAssets().begin(),
            definition.GetEffectAssets().end(), [](const auto& effect)
            { return effect.effect == CharacterEffect::Hearts; });
        results.Expect(renderer.IsEffectAvailable(CharacterEffect::Hearts) == hasHearts,
            "desktop effects match the current appearance without borrowing another appearance's overlay");
        results.Expect(SameRectangle(poseBounds, renderer.GetCharacterClientRectangle()),
            "desktop effects preserve the same animated body bounds");
        ++results.sceneAppearances;
    }
}

void VerifyPixelAtlasRendering(CharacterRenderer& renderer, const std::filesystem::path& outputRoot, TestResults& results)
{
    using Kind = CharacterAnimationKind;
    for (const auto id : {L"cafe_pixel_detailed_v1", L"cafe_pixel_simple_v1"})
    {
        const auto definition = CharacterDefinition::CreateXiaomian(id, false, true);
        const auto fixtureRoot = outputRoot / id;
        WriteSolidPng(FixturePath(fixtureRoot, definition.GetAssetRelativePath(CharacterExpression::Idle)), 1024, 1536);
        const auto* clip = definition.FindAnimationClip(Kind::WalkRight, CharacterExpression::Idle);
        if (!clip || clip->GetFrames().size() != 8)
            throw std::runtime_error("The pixel rendering fixture requires the reviewed right atlas layout.");
        UINT atlasWidth = 0, atlasHeight = 0;
        for (const auto& frame : clip->GetFrames())
        {
            const auto& source = frame.sourceRegion.value();
            atlasWidth = std::max(atlasWidth, source.x + source.width);
            atlasHeight = std::max(atlasHeight, source.y + source.height);
        }
        std::vector<BYTE> pixels(static_cast<std::size_t>(atlasWidth) * atlasHeight * 4, 0);
        for (std::size_t index = 0; index < clip->GetFrames().size(); ++index)
        {
            const auto& source = *clip->GetFrames()[index].sourceRegion;
            for (UINT y = source.y; y < source.y + source.height; ++y)
            {
                for (UINT x = source.x; x < source.x + source.width; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * atlasWidth + x) * 4;
                    pixels[offset] = static_cast<BYTE>(24 + index * 24);
                    pixels[offset + 1] = x - source.x < source.width / 2 ? 20 : 230;
                    pixels[offset + 2] = 80;
                    pixels[offset + 3] = 255;
                }
            }
        }
        const auto atlasPath = FixturePath(fixtureRoot, *clip->GetFrames().front().relativePath);
        // Nonstandard PNG DPI exercises pixel-to-DIP source rectangle conversion.
        WriteSolidPng(atlasPath, atlasWidth, atlasHeight, std::move(pixels), 144.0);
        renderer.LoadCharacterAssets(definition, fixtureRoot);
        renderer.SetExpression(CharacterExpression::Idle);
        results.Expect(CharacterRendererTestAccess::SharesAtlasBitmap(renderer, Kind::WalkRight),
            "eight cropped frames share one decoded texture");
        const auto pixelAt = [](const std::vector<BYTE>& image, UINT x, UINT y)
        {
            const auto offset = (static_cast<std::size_t>(y) * 256 + x) * 4;
            return std::array<BYTE, 4>{image[offset], image[offset + 1], image[offset + 2], image[offset + 3]};
        };
        for (std::size_t index = 0; index < clip->GetFrames().size(); ++index)
        {
            results.Expect(renderer.SetAnimationFrame(Kind::WalkRight, CharacterExpression::Idle, index),
                "an atlas frame is selectable despite differing source and logical dimensions");
            const auto capture = CharacterRendererTestAccess::Capture(renderer);
            const auto& destination = *clip->GetFrames()[index].destinationRegion;
            for (const float fraction : {0.25f, 0.75f})
            {
                const UINT x = static_cast<UINT>((destination.left + destination.width * fraction) * 0.25f);
                const UINT y = static_cast<UINT>((destination.top + destination.height * 0.5f) * 0.25f);
                const std::array<BYTE, 4> expected{static_cast<BYTE>(24 + index * 24),
                    static_cast<BYTE>(fraction < 0.5f ? 20 : 230), 80, 255};
                results.Expect(pixelAt(capture, x, y) == expected,
                    "rendered pixels come from the selected atlas cell and destination placement at nonstandard DPI");
            }
            const auto y = static_cast<UINT>((destination.top + destination.height * 0.5f) * 0.25f);
            const auto left = static_cast<UINT>(std::ceil(destination.left * 0.25f)) + 2;
            const auto right = static_cast<UINT>((destination.left + destination.width) * 0.25f) - 2;
            bool crisp = true;
            for (UINT x = left; x < right; ++x)
            {
                const auto pixel = pixelAt(capture, x, y);
                crisp = crisp && pixel[0] == static_cast<BYTE>(24 + index * 24)
                    && (pixel[1] == 20 || pixel[1] == 230) && pixel[2] == 80 && pixel[3] == 255;
            }
            results.Expect(crisp, "nearest-neighbor rendering creates no interpolated colors between atlas pixels");
            if (destination.top > 8.0f)
                results.Expect(pixelAt(capture, 128, 0)[3] == 0, "the destination inset preserves transparent logical-canvas margins");
            ++results.animationFrames;
        }
        renderer.SetExpression(CharacterExpression::Happy);
        results.Expect(pixelAt(CharacterRendererTestAccess::Capture(renderer), 128, 192)
            == std::array<BYTE, 4>{255, 255, 255, 255}, "missing expressions fall back within the appearance and clear atlas cropping");
        const auto invalidRoot = fixtureRoot / L"out-of-bounds";
        WriteSolidPng(FixturePath(invalidRoot, definition.GetAssetRelativePath(CharacterExpression::Idle)), 1024, 1536);
        WriteSolidPng(FixturePath(invalidRoot, *clip->GetFrames().front().relativePath), atlasWidth - 1, atlasHeight);
        renderer.LoadCharacterAssets(definition, invalidRoot);
        renderer.SetExpression(CharacterExpression::Idle);
        results.Expect(!renderer.IsAnimationClipAvailable(Kind::WalkRight, CharacterExpression::Idle)
            && !renderer.SetAnimationFrame(Kind::WalkRight, CharacterExpression::Idle, 0),
            "an out-of-bounds later cell rejects the whole direction even when earlier cells cached the atlas");
        Render(renderer, results);
    }
}

void VerifyCafePixelAssets(CharacterRenderer& renderer, const std::filesystem::path& assetRoot, TestResults& results,
    bool includeAllPixelThemes = false)
{
    std::optional<RECT> commonBounds;
    std::vector<BYTE> firstIdle;
    for (const auto& appearance : GetCharacterAppearances())
    {
        const auto id = appearance.id;
        if (!(includeAllPixelThemes ? IsPixelAppearance(id) : IsCafePixelAppearance(id))) continue;
        const auto definition = CharacterDefinition::CreateXiaomian(id, false, true);
        const auto root = std::filesystem::path(L"assets/characters/xiaomian") / id;
        results.Expect(definition.GetAnimationClips().size() == 8,
            "the complete cafe pixel package registers all eight walking directions");
        for (const auto& asset : definition.GetExpressionAssets())
            results.Expect(asset.relativePath.parent_path() == root,
                "all cafe expression paths and internal fallbacks belong to this appearance");
        for (const auto& info : CharacterExpressions)
        {
            if (info.expression > CharacterExpression::Curious) break;
            const auto expected = root / (std::string(info.id) + ".png");
            results.Expect(definition.GetAssetRelativePath(info.expression) == expected
                && std::filesystem::is_regular_file(assetRoot / expected),
                "each of eleven cafe expressions has its own packaged PNG");
        }
        renderer.LoadCharacterAssets(definition, assetRoot);
        renderer.SetVisualState({});
        renderer.SetExpression(CharacterExpression::Idle);
        Render(renderer, results);
        if (!commonBounds) commonBounds = renderer.GetCharacterClientRectangle();
        const auto idlePixels = CharacterRendererTestAccess::Capture(renderer);
        if (firstIdle.empty()) firstIdle = idlePixels;
        else results.Expect(firstIdle != idlePixels, "switching cafe styles loads distinct idle artwork");
        results.Expect(definition.GetPoseAssets().empty() && definition.GetEffectAssets().empty()
            && !renderer.IsPoseAvailable(CharacterPose::Welcome)
            && !renderer.IsEffectAvailable(CharacterEffect::Hearts),
            "switching cafe styles cannot retain legacy poses or overlays");
        for (const auto& info : CharacterExpressions)
        {
            if (info.expression > CharacterExpression::Curious) break;
            results.Expect(CharacterRendererTestAccess::HasAuthoredExpression(renderer, info.expression),
                "a required cafe expression decoded successfully instead of silently falling back to idle");
            renderer.SetExpression(info.expression);
            Render(renderer, results);
            results.Expect(SameRectangle(*commonBounds, renderer.GetCharacterClientRectangle()),
                "cafe expressions preserve stable logical bounds across styles");
            ++results.combinations;
        }
        renderer.SetExpression(CharacterExpression::Idle);
        for (const auto direction : CharacterWalkDirections)
        {
            const auto kind = GetCharacterWalkAnimationKind(direction);
            const auto* clip = definition.FindAnimationClip(kind, CharacterExpression::Idle);
            if (!clip || clip->GetFrames().size() != 8)
                throw std::runtime_error("The cafe pixel package is missing a required eight-frame direction.");
            const auto expectedPath = root / L"walk"
                / (L"walk_" + std::wstring(GetCharacterWalkFileToken(direction)) + L".png");
            results.Expect(std::filesystem::is_regular_file(assetRoot / expectedPath),
                "each required cafe walking atlas exists on disk");
            if (!renderer.IsAnimationClipAvailable(kind, CharacterExpression::Idle))
                throw std::runtime_error("A required cafe atlas failed decoding or source-region validation.");
            results.Expect(CharacterRendererTestAccess::SharesAtlasBitmap(renderer, kind),
                "each complete cafe direction uses its own shared atlas texture");
            for (std::size_t index = 0; index < 8; ++index)
            {
                const auto& frame = clip->GetFrames()[index];
                results.Expect(frame.relativePath == expectedPath && frame.sourceRegion && frame.destinationRegion,
                    "the cafe walking frame uses only this appearance's atlas and authored placement");
                results.Expect(renderer.SetAnimationFrame(kind, CharacterExpression::Idle, index),
                    "every required cafe walking frame can be selected");
                Render(renderer, results);
                results.Expect(SameRectangle(*commonBounds, renderer.GetCharacterClientRectangle()),
                    "walking frame changes preserve the cafe logical bounds");
                ++results.animationFrames;
            }
            renderer.ClearAnimationFrame();
            results.Expect(CharacterRendererTestAccess::IsOwnIdleWithoutAnimation(renderer)
                && CharacterRendererTestAccess::Capture(renderer) == idlePixels,
                "clearing a walking direction restores this cafe appearance's original idle pixels");
            Render(renderer, results);
        }
        // Leave a frame selected: the next appearance load must clear this atlas.
        results.Expect(renderer.SetAnimationFrame(CharacterAnimationKind::WalkRight, CharacterExpression::Idle, 7),
            "a selected atlas frame participates in the appearance-switch regression");
        ++results.appearances;
    }
    renderer.LoadCharacterAssets(CharacterDefinition::CreateXiaomian(L"cafe_pixel_detailed_v1", false, true), assetRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    results.Expect(CharacterRendererTestAccess::IsOwnIdleWithoutAnimation(renderer)
        && CharacterRendererTestAccess::Capture(renderer) == firstIdle,
        "switching back from the other cafe atlas restores the first appearance without stale crop or texture");
    Render(renderer, results);
    results.Expect(SameRectangle(*commonBounds, renderer.GetCharacterClientRectangle()),
        "switching back preserves the same logical bounds");
}

void VerifyDesktopDialogue(SceneRenderer& scene, const std::filesystem::path& assetRoot,
    const std::filesystem::path& outputRoot, TestResults& results,
    const std::filesystem::path& previewPoster, std::wstring_view previewCaption);

void VerifyDesktopVideo(CharacterRenderer& renderer, HWND window,
    const std::filesystem::path& assetRoot, const std::filesystem::path& outputRoot,
    TestResults& results, const std::filesystem::path& previewPoster = {},
    std::wstring_view previewCaption = {})
{
    const auto approximately = [](float actual, float expected)
    {
        return std::abs(actual - expected) < 0.01f;
    };
    const auto wide = CalculateDesktopVideoCoverLayout(1024.0f, 576.0f, 1920.0f, 1080.0f);
    results.Expect(approximately(wide.scale, 1.875f) && approximately(wide.offsetX, 0.0f) && approximately(wide.offsetY, 0.0f),
        "a matching 16:9 desktop shows the full video without cropping or stretching");
    const auto taller = CalculateDesktopVideoCoverLayout(1024.0f, 576.0f, 2560.0f, 1600.0f);
    results.Expect(approximately(taller.scale, 25.0f / 9.0f)
        && approximately(taller.offsetX, -1280.0f / 9.0f) && approximately(taller.offsetY, 0.0f),
        "the reported 2560x1600 desktop fills its height and crops only the horizontal edges");
    const auto ultrawide = CalculateDesktopVideoCoverLayout(1024.0f, 576.0f, 3440.0f, 1440.0f);
    results.Expect(approximately(ultrawide.scale, 3.359375f)
        && approximately(ultrawide.offsetX, 0.0f) && approximately(ultrawide.offsetY, -247.5f),
        "an ultrawide desktop fills its width and crops only the vertical edges");
    for (const auto viewport : {D2D1::SizeF(2560, 1600), D2D1::SizeF(3440, 1440), D2D1::SizeF(1080, 1920)})
    {
        const auto layout = CalculateDesktopVideoCoverLayout(1024, 576, viewport.width, viewport.height);
        results.Expect(layout.offsetX <= 0 && layout.offsetY <= 0
            && layout.offsetX + 1024 * layout.scale >= viewport.width - 0.01f
            && layout.offsetY + 576 * layout.scale >= viewport.height - 0.01f,
            "cover keeps all four desktop edges inside the image without letterboxing");
        results.Expect(approximately(layout.offsetX + 512 * layout.scale, viewport.width / 2)
            && approximately(layout.offsetY + 288 * layout.scale, viewport.height / 2),
            "the source center stays at the viewport center for interaction-anchor mapping");
        const auto posterLayout = CalculateDesktopVideoCoverLayout(16, 9, viewport.width, viewport.height);
        results.Expect(approximately(posterLayout.offsetX, layout.offsetX)
            && approximately(posterLayout.offsetY, layout.offsetY)
            && approximately(posterLayout.scale * 16, layout.scale * 1024),
            "poster and decoded frames share the same destination despite different source resolutions");
    }
    results.Expect(CalculateDesktopVideoCoverLayout(0, 576, 2560, 1600).scale == 0
        && CalculateDesktopVideoCoverLayout(1024, 576, 0, 1600).scale == 0,
        "empty source and minimized viewports produce an empty transform");
    const auto definition = CharacterDefinition::CreateXiaomian(L"chibi_v1");
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    results.Expect(renderer.IsPresentationReady(),
        "the independent video test explicitly loads and selects its baseline character image");
    AIFriendsRuntimeConfig config = AIFriendsRuntimeConfig::BuiltInDefaults();
    SceneRenderer scene(renderer, config);
    scene.LoadAssets(assetRoot);
    const auto poster = outputRoot / L"video-poster-16x9.png";
    WriteSolidPng(poster, 16, 9);
    scene.SetDesktopVideoPoster(poster);
    results.Expect(!scene.IsDesktopDialogueVisible(), "video starts without stale desktop dialogue");
    const auto drawVideo = [&]
    {
        scene.Render();
        ++results.sceneRenders;
        ++results.renders;
        results.Expect(renderer.IsPresentationReady() && scene.IsDesktopVideoPresentationActive(),
            "video presentation preserves the existing presentation-ready contract");
        results.Expect(SameRectangle(renderer.GetCharacterClientRectangle(), RECT{}),
            "complete video/poster presentation omits the old character layer");
    };
    drawVideo();

    VerifyDesktopDialogue(scene, assetRoot, outputRoot, results, previewPoster, previewCaption);

    const auto makeFrame = [](std::uint64_t generation, std::uint64_t index,
                              std::uint32_t width, std::uint32_t height)
    {
        auto frame = std::make_shared<DesktopVideoPlayer::Frame>();
        frame->generation = generation;
        frame->index = index;
        frame->width = width;
        frame->height = height;
        frame->stride = width * 4;
        frame->bgra.assign(static_cast<std::size_t>(frame->stride) * height, 255);
        return frame;
    };
    auto frame = makeFrame(1, 0, 160, 90);
    scene.SetDesktopVideoFrame(frame);
    drawVideo();
    drawVideo(); // Reusing the same immutable frame does not require another upload.
    auto nextFrame = makeFrame(1, 1, 160, 90);
    nextFrame->bgra[0] = 0;
    scene.SetDesktopVideoFrame(nextFrame);
    drawVideo();
    for (const float opacity : {0.0f, 0.5f, 1.0f, -0.2f, 1.2f})
    {
        scene.SetDesktopVideoFrame(nextFrame, opacity);
        drawVideo();
    }
    scene.SetDesktopVideoFrame(makeFrame(2, 0, 320, 180));
    drawVideo();
    auto invalid = makeFrame(3, 0, 160, 90);
    invalid->bgra.pop_back();
    bool rejected = false;
    try { scene.SetDesktopVideoFrame(invalid); }
    catch (const std::invalid_argument&) { rejected = true; }
    results.Expect(rejected, "a truncated decoded frame is rejected before replacing the displayed frame");
    drawVideo();
    invalid = makeFrame(3, 0, 160, 90);
    invalid->stride += 4;
    rejected = false;
    try { scene.SetDesktopVideoFrame(invalid); }
    catch (const std::invalid_argument&) { rejected = true; }
    results.Expect(rejected, "video frame upload rejects an inconsistent row stride");

    renderer.Resize(1280, 720);
    drawVideo();
    renderer.Resize(2560, 1600);
    drawVideo();
    renderer.Resize(3440, 1440);
    drawVideo();
    renderer.Resize(WindowWidth, WindowHeight);
    drawVideo();

    // Exercise the app's device recreation order without causing a driver reset.
    scene.SetDesktopDialogue(L"设备恢复后，继续陪你。", true);
    scene.SetDesktopSpeechLevel(0.4f);
    drawVideo();
    scene.Shutdown();
    results.Expect(scene.IsDesktopDialogueVisible(), "graphics shutdown retains the active CPU dialogue text");
    renderer.Shutdown();
    renderer.Initialize(window, WindowWidth, WindowHeight);
    renderer.LoadCharacterAssets(definition, assetRoot);
    renderer.SetExpression(CharacterExpression::Idle);
    results.Expect(renderer.IsPresentationReady(),
        "device recreation restores the baseline image before the video presentation resumes");
    scene.LoadAssets(assetRoot);
    drawVideo();
    results.Expect(scene.IsDesktopDialogueVisible() && SceneRendererTestAccess::Layout(scene) != nullptr,
        "device recovery recreates the text layout and draws the retained dialogue");
    scene.SetDesktopVideoFrame(nullptr);
    drawVideo(); // The poster is lazily recreated on the replacement D2D device.
    scene.ClearDesktopVideoPresentation();
    results.Expect(!scene.IsDesktopDialogueVisible() && SceneRendererTestAccess::Layout(scene) == nullptr,
        "leaving video releases desktop dialogue so it cannot leak into Floating or the static scene");
    scene.Render();
    ++results.sceneRenders;
    ++results.renders;
    const auto bounds = renderer.GetCharacterClientRectangle();
    results.Expect(!scene.IsDesktopVideoPresentationActive() && bounds.right > bounds.left,
        "clearing video restores the original desktop scene and character path");
}

struct PreviewTile final
{
    std::wstring_view appearance;
    std::wstring_view label;
    CharacterPose pose = CharacterPose::None;
    CharacterEffect effect = CharacterEffect::None;
};

ComPtr<ID2D1Bitmap> LoadPreviewBitmap(IWICImagingFactory& factory, ID2D1RenderTarget& target,
    const std::filesystem::path& path)
{
    ComPtr<IWICBitmapDecoder> decoder;
    CheckResult(factory.CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()), "Read preview PNG");
    ComPtr<IWICBitmapFrameDecode> frame;
    CheckResult(decoder->GetFrame(0, frame.GetAddressOf()), "Read preview frame");
    ComPtr<IWICFormatConverter> converter;
    CheckResult(factory.CreateFormatConverter(converter.GetAddressOf()), "Create preview converter");
    CheckResult(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom), "Convert preview pixels");
    ComPtr<ID2D1Bitmap> bitmap;
    CheckResult(target.CreateBitmapFromWicBitmap(converter.Get(), nullptr, bitmap.GetAddressOf()), "Load preview bitmap");
    return bitmap;
}

void WritePreviewPng(IWICImagingFactory& factory, IWICBitmap& bitmap, const std::filesystem::path& path)
{
    ComPtr<IWICStream> stream;
    CheckResult(factory.CreateStream(stream.GetAddressOf()), "Create preview PNG stream");
    CheckResult(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE), "Open preview output");
    ComPtr<IWICBitmapEncoder> encoder;
    CheckResult(factory.CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()), "Create preview PNG encoder");
    CheckResult(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize preview PNG encoder");
    ComPtr<IWICBitmapFrameEncode> frame;
    CheckResult(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr), "Create preview PNG frame");
    CheckResult(frame->Initialize(nullptr), "Initialize preview PNG frame");
    CheckResult(frame->WriteSource(&bitmap, nullptr), "Write preview image");
    CheckResult(frame->Commit(), "Commit preview PNG frame");
    CheckResult(encoder->Commit(), "Commit preview PNG");
}

void VerifyDesktopDialogue(SceneRenderer& scene, const std::filesystem::path& assetRoot,
    const std::filesystem::path& outputRoot, TestResults& results,
    const std::filesystem::path& previewPoster, std::wstring_view previewCaption)
{
    constexpr unsigned int Width = 1280, Height = 720;
    ComPtr<IWICImagingFactory> wic;
    CheckResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf())), "Create dialogue preview WIC factory");
    ComPtr<IWICBitmap> bitmap;
    CheckResult(wic->CreateBitmap(Width, Height, GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad, bitmap.GetAddressOf()), "Create dialogue preview bitmap");
    ComPtr<ID2D1Factory> factory;
    CheckResult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()),
        "Create dialogue preview render factory");
    ComPtr<ID2D1RenderTarget> target;
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    CheckResult(factory->CreateWicBitmapRenderTarget(bitmap.Get(), properties, target.GetAddressOf()),
        "Create dialogue preview render target");
    const auto posterPath = previewPoster.empty()
        ? assetRoot / L"assets/scenes/realistic_reading_v1/poster.png" : previewPoster;
    const auto poster = std::filesystem::exists(posterPath)
        ? LoadPreviewBitmap(*wic.Get(), *target.Get(), posterPath) : ComPtr<ID2D1Bitmap>{};
    const auto capture = [&](float width = 1280.0f, float height = 720.0f)
    {
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0.68f, 0.65f, 0.59f));
        if (poster != nullptr)
        {
            const auto size = poster->GetPixelSize();
            const auto cover = CalculateDesktopVideoCoverLayout(static_cast<float>(size.width),
                static_cast<float>(size.height), Width, Height);
            target->DrawBitmap(poster.Get(), D2D1::RectF(cover.offsetX, cover.offsetY,
                cover.offsetX + size.width * cover.scale, cover.offsetY + size.height * cover.scale));
        }
        SceneRendererTestAccess::DrawDialogue(scene, *target.Get(), width, height);
        CheckResult(target->EndDraw(), "Draw production desktop dialogue offscreen");
        ComPtr<IWICBitmapLock> locked;
        const WICRect rectangle{0, 0, Width, Height};
        CheckResult(bitmap->Lock(&rectangle, WICBitmapLockRead, locked.GetAddressOf()), "Read dialogue preview pixels");
        UINT stride = 0, byteCount = 0;
        BYTE* pixels = nullptr;
        CheckResult(locked->GetStride(&stride), "Read dialogue preview stride");
        CheckResult(locked->GetDataPointer(&byteCount, &pixels), "Read dialogue preview data");
        std::vector<BYTE> output(static_cast<std::size_t>(Width) * Height * 4);
        for (unsigned int y = 0; y < Height; ++y)
            std::copy_n(pixels + static_cast<std::size_t>(stride) * y, Width * 4,
                output.data() + static_cast<std::size_t>(Width) * y * 4);
        return output;
    };
    scene.ClearDesktopDialogue();
    const auto baseline = capture();
    const std::wstring_view Caption = previewCaption.empty()
        ? std::wstring_view(L"我在这里，慢慢说。\n今天也想陪你一会儿。") : previewCaption;
    scene.SetDesktopDialogue(Caption, true);
    scene.SetDesktopSpeechLevel(0.0f);
    const auto quiet = capture();
    const auto layout = SceneRendererTestAccess::Layout(scene);
    results.Expect(scene.IsDesktopDialogueVisible() && layout != nullptr && quiet != baseline,
        "the real DirectWrite dialogue pass paints visible text over the video");
    const auto quietAgain = capture();
    results.Expect(quietAgain == quiet && SceneRendererTestAccess::Layout(scene) == layout,
        "an unchanged zero-level frame stays pixel-identical and reuses its text layout without idle animation");
    WritePreviewPng(*wic.Get(), *bitmap.Get(), outputRoot / L"desktop-dialogue-assistant-quiet.png");
    scene.SetDesktopDialogue(Caption, true);
    scene.SetDesktopSpeechLevel(1.0f);
    const auto speaking = capture();
    results.Expect(SceneRendererTestAccess::Layout(scene) == layout && speaking != quiet,
        "a real speech-level change changes the envelope while reusing the text layout");
    bool rightUnchanged = true;
    std::size_t changedPixels = 0;
    for (unsigned int y = 0; y < Height; ++y)
        for (unsigned int x = 0; x < Width; ++x)
        {
            const std::size_t index = (static_cast<std::size_t>(y) * Width + x) * 4;
            const bool changed = !std::equal(speaking.begin() + index, speaking.begin() + index + 4,
                baseline.begin() + index);
            if (changed) ++changedPixels;
            if (x >= Width / 2 && changed) rightUnchanged = false;
        }
    results.Expect(rightUnchanged && changedPixels > 300 && changedPixels < Width * Height / 30,
        "dialogue changes only sparse left-side text/envelope pixels and never draws a card or covers the right-side person");
    WritePreviewPng(*wic.Get(), *bitmap.Get(), outputRoot / L"desktop-dialogue-assistant.png");
    scene.SetDesktopDialogue(Caption, false);
    const auto user = capture();
    results.Expect(SceneRendererTestAccess::Layout(scene) == layout && user != speaking,
        "changing speaker changes the text color without rebuilding identical wording");
    WritePreviewPng(*wic.Get(), *bitmap.Get(), outputRoot / L"desktop-dialogue-user.png");
    scene.SetDesktopDialogue(Caption, true);
    for (const float value : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity()})
    {
        scene.SetDesktopSpeechLevel(value);
        results.Expect(capture() == quiet, "invalid, negative and zero speech levels render a quiet static baseline");
    }
    scene.SetDesktopSpeechLevel(1.0f);
    const auto maximum = capture();
    scene.SetDesktopSpeechLevel(100.0f);
    results.Expect(capture() == maximum, "out-of-range speech levels clamp to the measured envelope's maximum");
    scene.SetDesktopDialogue(L"换一句话，布局跟着更新。", true);
    (void)capture();
    const auto changedLayout = SceneRendererTestAccess::Layout(scene);
    results.Expect(changedLayout != layout, "new dialogue text invalidates the prior layout");
    (void)capture(800, 1000);
    results.Expect(SceneRendererTestAccess::Layout(scene) != changedLayout,
        "a changed viewport invalidates the cached font and wrapping geometry");
    scene.SetDesktopDialogue(L" \r\n\t", true);
    results.Expect(!scene.IsDesktopDialogueVisible() && capture() == baseline,
        "blank dialogue clears both its text and envelope pixels");
}

void WritePreviewSheet(const std::filesystem::path& assetRoot, const std::filesystem::path& destination,
    const std::vector<PreviewTile>& tiles, unsigned int columns)
{
    // This diagnostic sheet uses real source images and the runtime definition's
    // anchors. It is an offscreen asset preview, not a screenshot of the host UI.
    constexpr unsigned int TileWidth = 256;
    constexpr unsigned int TileHeight = 416;
    const auto rows = static_cast<unsigned int>((tiles.size() + columns - 1) / columns);
    ComPtr<IWICImagingFactory> wic;
    CheckResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf())), "Create preview imaging factory");
    ComPtr<IWICBitmap> canvas;
    CheckResult(wic->CreateBitmap(TileWidth * columns, TileHeight * rows,
        GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, canvas.GetAddressOf()), "Create preview canvas");
    ComPtr<ID2D1Factory> factory;
    CheckResult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()), "Create preview drawing factory");
    ComPtr<ID2D1RenderTarget> target;
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    CheckResult(factory->CreateWicBitmapRenderTarget(canvas.Get(), properties, target.GetAddressOf()), "Create offscreen preview target");
    ComPtr<IDWriteFactory> writeFactory;
    CheckResult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(writeFactory.GetAddressOf())), "Create preview text factory");
    ComPtr<IDWriteTextFormat> textFormat;
    CheckResult(writeFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-US", textFormat.GetAddressOf()), "Create preview labels");
    ComPtr<ID2D1SolidColorBrush> textBrush;
    ComPtr<ID2D1SolidColorBrush> borderBrush;
    CheckResult(target->CreateSolidColorBrush(D2D1::ColorF(0x62463d), textBrush.GetAddressOf()), "Create preview text brush");
    CheckResult(target->CreateSolidColorBrush(D2D1::ColorF(0xe6d4c9), borderBrush.GetAddressOf()), "Create preview border brush");
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0xfffaf5));
    for (std::size_t index = 0; index < tiles.size(); ++index)
    {
        const auto& tile = tiles[index];
        const auto definition = CharacterDefinition::CreateXiaomian(tile.appearance);
        const auto& geometry = definition.GetImageGeometry();
        const float x = static_cast<float>((index % columns) * TileWidth);
        const float y = static_cast<float>((index / columns) * TileHeight);
        target->DrawRectangle(D2D1::RectF(x + 1.0f, y + 1.0f, x + TileWidth - 1.0f, y + TileHeight - 1.0f), borderBrush.Get());
        target->DrawTextW(tile.label.data(), static_cast<UINT32>(tile.label.size()), textFormat.Get(),
            D2D1::RectF(x + 12.0f, y + 10.0f, x + TileWidth - 12.0f, y + 46.0f), textBrush.Get());
        auto bodyPath = definition.GetAssetRelativePath(CharacterExpression::Idle);
        for (const auto& pose : definition.GetPoseAssets())
        {
            if (pose.pose == tile.pose) bodyPath = pose.relativePath;
        }
        const float scale = std::min((TileWidth - 24.0f) / static_cast<float>(geometry.canvasWidthPx),
            (TileHeight - 56.0f) / static_cast<float>(geometry.canvasHeightPx)) * 0.96f;
        const float left = x + (TileWidth * 0.5f) - (geometry.anchorX * scale);
        const float top = y + TileHeight - 10.0f - (geometry.anchorY * scale);
        const auto body = LoadPreviewBitmap(*wic.Get(), *target.Get(), assetRoot / bodyPath);
        target->DrawBitmap(body.Get(), D2D1::RectF(left, top,
            left + (static_cast<float>(geometry.canvasWidthPx) * scale),
            top + (static_cast<float>(geometry.canvasHeightPx) * scale)));
        for (const auto& effect : definition.GetEffectAssets())
        {
            if (effect.effect != tile.effect) continue;
            const auto bitmap = LoadPreviewBitmap(*wic.Get(), *target.Get(), assetRoot / effect.relativePath);
            target->DrawBitmap(bitmap.Get(), D2D1::RectF(left + (effect.left * scale), top + (effect.top * scale),
                left + ((effect.left + effect.width) * scale), top + ((effect.top + effect.height) * scale)));
        }
    }
    CheckResult(target->EndDraw(), "Draw offscreen preview sheet");
    WritePreviewPng(*wic.Get(), *canvas.Get(), destination);
}

void WritePreviewSheets(const std::filesystem::path& assetRoot, const std::filesystem::path& outputRoot)
{
    std::vector<PreviewTile> appearances;
    for (const auto& appearance : GetCharacterAppearances())
    {
        appearances.push_back(PreviewTile{appearance.id, appearance.id, CharacterPose::None, CharacterEffect::Hearts});
    }
    WritePreviewSheet(assetRoot, outputRoot / L"appearances-offscreen.png", appearances, 4);
    const std::vector<PreviewTile> poses{
        {L"cream_knit_v1", L"Welcome + hearts", CharacterPose::Welcome, CharacterEffect::Hearts},
        {L"cream_knit_v1", L"Speaking + blush", CharacterPose::Speaking, CharacterEffect::Blush},
        {L"cream_knit_v1", L"Hug + hearts", CharacterPose::Hug, CharacterEffect::Hearts},
        {L"cream_knit_v1", L"Read + thought", CharacterPose::Read, CharacterEffect::Thought},
        {L"cream_knit_v1", L"Cheer + sparkle", CharacterPose::Cheer, CharacterEffect::Sparkle},
        {L"cream_knit_v1", L"Sleep + sleep", CharacterPose::Sleep, CharacterEffect::Sleep},
        {L"cream_knit_v1", L"Gift + sparkle", CharacterPose::Gift, CharacterEffect::Sparkle},
        {L"cream_knit_v1", L"Sad + tears", CharacterPose::Sad, CharacterEffect::Tears}
    };
    WritePreviewSheet(assetRoot, outputRoot / L"poses-effects-offscreen.png", poses, 4);
}
}

int wmain(int argc, wchar_t** argv)
{
    TestResults results;
    std::filesystem::path outputRoot;
    try
    {
        const auto executableDirectory = ExecutableDirectory();
        const auto assetRoot = ResolveAssetRoot(argc, argv, executableDirectory);
        outputRoot = executableDirectory / L"characterpack-render-test-output"
            / (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        if (!std::filesystem::create_directories(outputRoot))
        {
            throw std::runtime_error("The dedicated render-test output directory already exists.");
        }
        ComApartment apartment;
        HiddenTestWindow window;
        CharacterRenderer renderer;
        renderer.Initialize(window.Get(), WindowWidth, WindowHeight);
        results.Expect(!IsWindowVisible(window.Get()), "the renderer test window stays hidden");
        const bool sceneOnly = argc > 2 && std::wstring_view(argv[2]) == L"--scene-only";
        const bool walkOnly = argc > 2 && std::wstring_view(argv[2]) == L"--walk-only";
        const bool threeDimensionalWalkOnly = argc > 2 && std::wstring_view(argv[2]) == L"--3d-walk-only";
        const bool desktopVideoOnly = argc > 2 && std::wstring_view(argv[2]) == L"--desktop-video-only";
        const bool pixelOnly = argc > 2 && std::wstring_view(argv[2]) == L"--pixel-only";
        const bool allPixelThemes = argc > 2 && std::wstring_view(argv[2]) == L"--pixel-theme-assets";
        const bool cafeAssetsOnly = allPixelThemes
            || (argc > 2 && std::wstring_view(argv[2]) == L"--cafe-pixel-assets");
        // Optional test-only preview inputs; assets on disk are never replaced.
        const auto previewPoster = desktopVideoOnly && argc > 3
            ? std::filesystem::absolute(argv[3]) : std::filesystem::path{};
        if (!previewPoster.empty() && !std::filesystem::is_regular_file(previewPoster))
            throw std::invalid_argument("The requested dialogue preview poster does not exist.");
        const std::wstring_view previewCaption = desktopVideoOnly && argc > 4
            ? std::wstring_view(argv[4]) : std::wstring_view{};
        if (!sceneOnly && !walkOnly && !threeDimensionalWalkOnly && !desktopVideoOnly && !pixelOnly && !cafeAssetsOnly)
        {
            VerifyCatalogMatrix(renderer, assetRoot, results);
            VerifyBoundsAndFailedSwitch(renderer, assetRoot, outputRoot, results);
            VerifyOptionalFailuresAndCache(renderer, assetRoot, outputRoot, results);
        }
        if (!sceneOnly && !threeDimensionalWalkOnly && !desktopVideoOnly && !pixelOnly && !cafeAssetsOnly)
        {
            for (const auto appearanceId : {L"cream_knit_v1", L"winter_v1", L"christmas_v1"})
                VerifyDirectionalWalkingAssets(renderer, assetRoot, outputRoot / appearanceId, results, appearanceId);
        }
        if (!sceneOnly && !walkOnly && !desktopVideoOnly && !pixelOnly && !cafeAssetsOnly)
            VerifyThreeDimensionalWalkingAssets(renderer, assetRoot, outputRoot, results);
        if (!walkOnly && !threeDimensionalWalkOnly && !pixelOnly && !cafeAssetsOnly)
        {
            if (!desktopVideoOnly)
            {
                VerifyDesktopScene(renderer, assetRoot, results);
                WritePreviewSheets(assetRoot, outputRoot);
            }
            VerifyDesktopVideo(renderer, window.Get(), assetRoot, outputRoot, results, previewPoster, previewCaption);
        }
        if (pixelOnly || (!sceneOnly && !walkOnly && !threeDimensionalWalkOnly && !desktopVideoOnly && !cafeAssetsOnly))
            VerifyPixelAtlasRendering(renderer, outputRoot, results);
        if (cafeAssetsOnly) VerifyCafePixelAssets(renderer, assetRoot, results, allPixelThemes);
        results.Expect(!IsWindowVisible(window.Get()), "rendering never shows or activates a test window");
        renderer.Shutdown();
        results.Expect(!renderer.IsPoseAvailable(CharacterPose::Welcome)
            && !renderer.IsEffectAvailable(CharacterEffect::Hearts), "shutdown clears optional assets");
    }
    catch (const std::exception& exception)
    {
        ++results.failures;
        std::cerr << "Renderer test stopped: " << exception.what() << '\n';
    }

    std::ostringstream summary;
    summary << "Character pack render tests: " << results.appearances << " appearances, "
        << results.combinations << " pose/effect/expression combinations, "
        << results.animationFrames << " animation frame selections, " << results.sceneAppearances
        << " desktop appearances, " << results.sceneRenders << " desktop renders, " << results.renders << " renders, "
        << results.assertions << " assertions, " << results.failures << " failures.\n";
    std::cout << summary.str();
    if (!outputRoot.empty() && std::filesystem::is_directory(outputRoot))
    {
        std::ofstream report(outputRoot / L"summary.txt");
        report << summary.str();
        std::wcout << L"Private test fixtures and summary: " << outputRoot.wstring() << L"\n";
    }
    return results.failures == 0 ? 0 : 1;
}
