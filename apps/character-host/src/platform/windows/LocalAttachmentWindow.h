#pragma once
#include "attachments/LocalAttachmentStore.h"
#include <Windows.h>
#include <map>

// One editor/viewer for notebook pages, reminder page and desktop notes.
// Applying returns a draft snapshot; only the owning business editor saves it.
class LocalAttachmentWindow final
{
public:
    [[nodiscard]] static bool Show(HWND owner, LocalAttachmentStore& store,
        std::vector<LocalAttachment>& draft, bool editable = true);
private:
    explicit LocalAttachmentWindow(LocalAttachmentStore& store, const std::vector<LocalAttachment>& draft, bool editable);
    ~LocalAttachmentWindow();
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void CreateControls();
    void Layout();
    void Reload();
    void Actions();
    void AddSelectedFile();
    void Preview();
    void StopMedia() noexcept;
    void OpenDefault();
    void Status(std::wstring text);
    void DrawRow(const DRAWITEMSTRUCT& item);
    [[nodiscard]] HBITMAP Thumbnail(const LocalAttachment& attachment);
    [[nodiscard]] HBITMAP DecodeImage(const std::filesystem::path& path, unsigned edge);
    [[nodiscard]] const LocalAttachment* Selection() const noexcept;
    void Finish(bool apply);

    LocalAttachmentStore& store_;
    std::vector<LocalAttachment> draft_, shown_, undo_;
    std::map<std::wstring,HBITMAP> thumbnails_;
    bool editable_ = true, libraryMode_ = false, finished_ = false, applied_ = false;
    HWND window_ = nullptr, owner_ = nullptr, list_ = nullptr, status_ = nullptr, preview_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH background_ = nullptr;
    HBITMAP image_ = nullptr;
    UINT dpi_ = 96;
    std::wstring mediaAlias_;
};
