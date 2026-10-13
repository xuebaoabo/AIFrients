#pragma once

#include "focus/FocusSession.h"
#include "productivity/ProductivityService.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <Windows.h>
#include <d2d1.h>
#include <string>
#include <string_view>
#include <vector>

// The running windows consume this specification directly. There is no separate
// mockup layout, baked-in text image, or skin-specific copy of the memo business.
namespace FloatingToolVisuals
{
inline constexpr int MemoWidth = 720;
inline constexpr int MemoHeight = 580;
inline constexpr int MenuWidth = 320;
inline constexpr int MenuHeight = 390;
inline constexpr int ArcMenuWidth = 280;
inline constexpr int ArcMenuHeight = 440;
inline constexpr int ReminderWidth = MemoWidth;
inline constexpr int ReminderHeight = MemoHeight;
inline constexpr float ReminderRowHeight = 60.0f;
inline constexpr int ReminderTimePickerWidth = 196;
inline constexpr int ReminderTimePickerHeight = 232;
inline constexpr int ReminderTimePickerRowHeight = 28;
inline constexpr int ReminderToastWidth = 440;
inline constexpr int ReminderToastHeight = 248;
inline constexpr int FocusWidth = 520;
inline constexpr int FocusHeight = 88;
inline constexpr int FocusNarrowHeight = 128;
inline constexpr int FocusOrbSize = 72;
inline constexpr float FocusWideMinimum = 512.0f;
inline constexpr float RowHeight = 68.0f;
inline constexpr float BodyFontSize = 16.0f;
inline constexpr float CardTilt = 0.0f;
// Notebook type sizes are DIPs, shared by both live pages. The native editor
// and its placeholder use the same HFONT; DPI scaling happens only once.
inline constexpr float TitleFontSize = 22.0f;
inline constexpr float SubtitleFontSize = 14.0f;
inline constexpr float RowTitleFontSize = 16.0f;
inline constexpr float RowSummaryFontSize = 13.0f;
inline constexpr float RowTimeFontSize = 13.0f;
inline constexpr float ButtonFontSize = 16.0f;
inline constexpr float AuxiliaryFontSize = 13.0f;
inline constexpr float StatusFontSize = 13.0f;
inline constexpr D2D1_POINT_2F RowMarkerCenter{23.0f, 35.0f};
inline constexpr float RowMarkerRadius = 8.5f;
inline constexpr D2D1_RECT_F RowMarkerHitArea{8.0f, 18.0f, 42.0f, 54.0f};
inline constexpr COLORREF PaperColor = RuntimeUiTheme::Background;
inline constexpr COLORREF InputColor = RuntimeUiTheme::Field;
inline constexpr COLORREF InkColor = RuntimeUiTheme::Text;

enum class Button { Close, New, Delete, Save, Todo, Reminder };
enum class Label { Mode, Status, Empty };

struct MemoLayout final
{
    float width = 0, height = 0, contentHeight = 0;
    bool todoPage = false, hasSelection = false, selectedCompleted = false;
    bool splitView = true, editorVisible = true, listVisible = true;
    std::wstring subtitleText;
    D2D1_RECT_F title{}, subtitle{}, close{}, list{}, mode{}, newButton{}, deleteButton{};
    D2D1_RECT_F inputFrame{}, input{}, inputRail{}, listRail{}, save{}, todo{}, reminder{}, status{};
    D2D1_RECT_F searchFrame{}, search{}, filters[3]{};
    D2D1_RECT_F batchComplete{}, batchUndo{};
    D2D1_RECT_F header{}, body{}, footerSurface{}, sort{}, pin{}, showCard{};
    D2D1_RECT_F attachments{}, back{};
};

[[nodiscard]] MemoLayout ArrangeMemo(float width, float height, bool expanded,
    int statusLines, float scrollOffset, bool todoBatchToolbar = false, bool editorView = false) noexcept;
[[nodiscard]] RECT Pixels(D2D1_RECT_F rectangle, UINT dpi) noexcept;
void ShapeWindow(HWND window, UINT dpi, bool notebook, float radiusDip = 16.0f) noexcept;
void PrepareMemoArt();
void PrepareFocusArt();
void PrepareReminderToastArt();
// Call on the UI thread after destroying the tools, before CoUninitialize.
void ReleaseResources() noexcept;
void StyleButton(HWND button);

void PaintMemo(HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& layout, bool inputFocused) noexcept;
void PaintPaperControl(HWND child, HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& layout) noexcept;
void PaintMemoButton(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& layout, Button button) noexcept;
void PaintLabel(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& layout,
    Label label, std::wstring_view text, bool error) noexcept;
void PaintMemoRow(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& layout,
    std::wstring_view title, std::wstring_view summary, std::wstring_view time, bool completed = false) noexcept;
void PaintMenu(HDC dc, const RECT& bounds, UINT dpi, bool arc = false) noexcept;
void PaintMenuButton(const DRAWITEMSTRUCT& item, UINT dpi, int index, bool arc = false) noexcept;
// Separate practice states, never a composite of the eight reference panels.
enum class PracticeView { Setup, Compact, Expanded, Voice };
enum class ControlIcon { None, Close, Expand, Collapse, Previous, Next, Plus, Minus, Check,
    Pin, Edit, Trash, Bell, Notebook, Task, Undo, More, Settings };
struct PracticeLayout final
{
    float width = 0, height = 0;
    bool translation = false;
    bool wideQuiz = false;
    D2D1_RECT_F lesson{}, explanation{};
    D2D1_RECT_F player{}, source{}, question{}, blanks[3]{}, marks[3]{}, feedback{};
    D2D1_RECT_F actions[4]{}, input{}, send{}, modes[3]{}, footer[4]{};
};
struct PracticePresentation final
{
    std::wstring_view title, status, current;
    std::wstring_view marks[3]{};
    float speechLevel = 0, progress = 0;
    std::size_t lineIndex = 0, lineCount = 0, questionNumber = 0, blankCount = 0;
    bool translation = false, captions = true, history = false, speaking = false;
    bool listening = false, hearing = false, paused = false;
    bool voiceNeedsStart = false, voiceLoading = false, advanced = false;
    bool keyboardInput = false, inputPreparing = false, transcribing = false, inputFailed = false;
    bool replyPreparing = false, thinking = false;
    float animation = 0;
    bool correct[3]{}, revealed = false;
    const std::vector<std::wstring>* sentenceParts = nullptr;
    bool readingMode = false;
};
struct PracticeSentenceLayout final
{
    struct Run final { std::wstring_view text; D2D1_RECT_F bounds; };
    std::vector<Run> runs;
    D2D1_RECT_F blanks[3]{};
    float bottom = 0;
};
[[nodiscard]] PracticeSentenceLayout ArrangePracticeSentence(const std::vector<std::wstring>& parts,
    D2D1_RECT_F area, float fontSize);
[[nodiscard]] PracticeLayout ArrangePractice(float width, float height, bool translation, std::size_t blankCount = 3) noexcept;
void PaintPractice(HDC dc, const RECT& bounds, UINT dpi, PracticeView view,
    const PracticePresentation& presentation) noexcept;
void PaintPracticeVoice(HDC dc, const RECT& bounds, UINT dpi, const PracticePresentation& presentation) noexcept;
void PaintPracticeButton(const DRAWITEMSTRUCT& item, UINT dpi,
    std::wstring_view text, bool primary = false, bool danger = false, ControlIcon icon = ControlIcon::None) noexcept;
void PaintUtilityButton(const DRAWITEMSTRUCT& item, UINT dpi, bool active = false) noexcept;

struct ProductivityCardLayout final
{
    float width = 0, height = 0, contentHeight = 0;
    bool desktop = false, compact = false, capture = false, completed = false, error = false, reverse = false;
    ProductivityKind kind = ProductivityKind::Memo;
    std::wstring saying, metaText, compactText;
    float celebration = 0;
    D2D1_RECT_F close{}, fold{}, tabs[3]{}, bubble{}, avatar{}, sayingArea{}, meta{}, previous{}, next{}, paper{}, body{};
    D2D1_RECT_F primary{}, secondary{}, auxiliary[3]{}, manage{}, more{}, presets[3]{};
};
[[nodiscard]] ProductivityCardLayout ArrangeProductivityCard(float width, float height, bool desktop,
    bool compact, bool reminderCapture, float scrollOffset = 0) noexcept;
void ShapeProductivityComponents(HWND window, UINT dpi, const ProductivityCardLayout& layout) noexcept;
void PaintProductivityCard(HDC dc, const RECT& bounds, UINT dpi, const ProductivityCardLayout& layout) noexcept;
enum class ProductivityButtonRole { Primary, Secondary, Bookmark, Page, More, Manage, Preset, Close, Fold, BackAction, Pin };
[[nodiscard]] COLORREF ProductivityPaperColor(ProductivityKind kind) noexcept;
[[nodiscard]] COLORREF ProductivityWritingColor(ProductivityKind kind, bool completed = false) noexcept;
[[nodiscard]] HFONT ProductivityHandwritingFont(UINT dpi, int size) noexcept;
void PaintProductivityButton(const DRAWITEMSTRUCT& item, UINT dpi, const ProductivityCardLayout& layout,
    ProductivityButtonRole role, bool active = false) noexcept;
void PaintInputPlaceholder(HWND input, HDC dc, UINT dpi, bool todoPage = false) noexcept;

enum class ReminderButton { Close, Create, Reschedule, Cancel, TenMinutes, ThirtyMinutes,
    OneHour, Today, Tomorrow, TimeDropdown };
struct ReminderLayout final
{
    float width = 0, height = 0, contentHeight = 0;
    bool hasSelection = false;
    std::wstring subtitleText, previewText, modeText, listHintText;
    D2D1_RECT_F title{}, subtitle{}, close{}, list{}, listRail{}, inputFrame{}, input{}, timeFrame{}, timeInput{};
    D2D1_RECT_F create{}, reschedule{}, cancel{}, footer{}, dropdown{};
    D2D1_RECT_F searchFrame{}, search{}, newButton{}, mode{}, date{}, dateLabel{}, timeLabel{}, preview{};
    D2D1_RECT_F presets[5]{};
    D2D1_RECT_F listFilters[3]{}, listHint{};
    D2D1_RECT_F header{}, body{}, footerSurface{}, pin{}, showCard{};
};
[[nodiscard]] ReminderLayout ArrangeReminder(float width, float height, float scrollOffset = 0) noexcept;
void PaintReminder(HDC dc, const RECT& bounds, UINT dpi, const ReminderLayout& layout,
    std::wstring_view status, bool error, bool inputFocused = false, bool timeFocused = false) noexcept;
void PaintReminderPaper(HWND child, HDC dc, const RECT& bounds, UINT dpi, const ReminderLayout& layout) noexcept;
void PaintReminderButton(const DRAWITEMSTRUCT& item, UINT dpi, const ReminderLayout& layout,
    ReminderButton button, bool active) noexcept;
void PaintReminderRow(const DRAWITEMSTRUCT& item, UINT dpi, const ReminderLayout& layout,
    std::wstring_view text, std::wstring_view due) noexcept;
void PaintReminderDate(HDC dc, const RECT& bounds, UINT dpi, const SYSTEMTIME& date, bool focused) noexcept;
void PaintReminderTimePicker(HDC dc, const RECT& bounds, UINT dpi) noexcept;
void PaintReminderTimePickerItem(const DRAWITEMSTRUCT& item, UINT dpi, int value) noexcept;
void PaintReminderTimePickerConfirm(const DRAWITEMSTRUCT& item, UINT dpi) noexcept;
void PaintReminderToast(HDC dc, const RECT& bounds, UINT dpi, std::wstring_view text,
    std::wstring_view due) noexcept;

enum class FocusButton { Primary, End, Compact, Close };
struct FocusLayout final
{
    float width = 0, height = 0, radius = 44.0f;
    D2D1_RECT_F avatar{}, title{}, time{}, subtitle{}, primary{}, end{}, compact{}, close{};
};
[[nodiscard]] FocusLayout ArrangeFocus(float width, float height) noexcept;
void PaintFocus(HDC dc, const RECT& bounds, UINT dpi, const FocusLayout& layout,
    FocusSessionState state, int remainingSeconds) noexcept;
void PaintFocusButton(const DRAWITEMSTRUCT& item, UINT dpi, const FocusLayout& layout,
    FocusSessionState state, FocusButton button) noexcept;
void PaintFocusOrb(HDC dc, const RECT& bounds, UINT dpi, FocusSessionState state,
    int remainingSeconds, bool focused) noexcept;

// Rendering-only satellite: per-pixel soft shadow, never activates or accepts
// input, follows the tool's visibility/z-order and is destroyed with that tool.
class Shadow final
{
public:
    Shadow() = default;
    ~Shadow();
    Shadow(const Shadow&) = delete;
    Shadow& operator=(const Shadow&) = delete;
    void Update(HWND tool, UINT dpi, bool notebook, float radiusDip = 16.0f) noexcept;
    void UpdateArc(HWND tool, UINT dpi) noexcept;
    void Destroy() noexcept;
private:
    HWND window_ = nullptr;
    int width_ = 0, height_ = 0;
    int clientWidth_ = 0;
    UINT dpi_ = 0;
    float radius_ = 0;
};

// Custom slim rails drive the existing native edit/list scrolling. They contain
// no text model or selection logic and replace only the stock scroll bar chrome.
class ScrollRail final
{
public:
    void Create(HWND parent, HWND target, bool edit);
    void Place(const RECT& bounds, UINT dpi) noexcept;
    void ClipTo(const RECT& viewport) noexcept;
    void Refresh() noexcept;
    void Destroy() noexcept;
private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    void Metrics(int& total, int& page, int& first) const noexcept;
    void ScrollTo(int y) noexcept;
    HWND window_ = nullptr;
    HWND target_ = nullptr;
    bool edit_ = false;
    bool dragging_ = false;
    UINT dpi_ = 96;
};
}
