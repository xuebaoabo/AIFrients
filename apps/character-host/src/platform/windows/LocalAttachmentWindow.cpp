#include "platform/windows/LocalAttachmentWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include <ShObjIdl.h>
#include <shellapi.h>
#include <wincodec.h>
#include <mmsystem.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"winmm.lib")
using Microsoft::WRL::ComPtr;
namespace
{
constexpr int List = 900, Add = 901, Library = 902, PreviewId = 903, Open = 904;
constexpr int Remove = 905, Undo = 906, Apply = 907, Cancel = 908, Stop = 909, Picture = 910;
constexpr int RowHeight = 74;
constexpr const wchar_t* AttachmentClass = L"AIFriends.LocalAttachments";
}

LocalAttachmentWindow::LocalAttachmentWindow(LocalAttachmentStore& store,
    const std::vector<LocalAttachment>& draft, bool editable)
    : store_(store), draft_(draft), editable_(editable) {}

LocalAttachmentWindow::~LocalAttachmentWindow()
{
    StopMedia();
    if (window_) DestroyWindow(window_);
    if (image_) DeleteObject(image_);
    for (const auto& [key,bitmap] : thumbnails_) if (bitmap) DeleteObject(bitmap);
    if (font_) DeleteObject(font_);
    if (background_) DeleteObject(background_);
}

bool LocalAttachmentWindow::Show(HWND owner, LocalAttachmentStore& store,
    std::vector<LocalAttachment>& draft, bool editable)
{
    LocalAttachmentWindow editor(store,draft,editable);
    editor.owner_ = owner;
    WNDCLASSW type{}; type.lpfnWndProc = Procedure; type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr,IDC_ARROW); type.lpszClassName = AttachmentClass;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Attachment window registration failed");
    editor.dpi_ = owner ? GetDpiForWindow(owner) : 96;
    const auto work = FloatingToolStyle::WorkArea(owner);
    const int width = std::min(RuntimeUiTheme::Scale(760,editor.dpi_),static_cast<int>(work.right-work.left));
    const int height = std::min(RuntimeUiTheme::Scale(590,editor.dpi_),static_cast<int>(work.bottom-work.top));
    if (!CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT,AttachmentClass,
        editable ? L"附件 · 小棉（编辑后回原页保存）" : L"附件 · 小棉",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,work.left+(work.right-work.left-width)/2,
        work.top+(work.bottom-work.top-height)/2,width,height,owner,nullptr,type.hInstance,&editor))
        throw std::runtime_error("Attachment window creation failed");
    editor.CreateControls(); editor.Layout(); editor.Reload();
    const bool enabled = owner && IsWindowEnabled(owner);
    if (enabled) EnableWindow(owner,FALSE);
    ShowWindow(editor.window_,SW_SHOW); SetForegroundWindow(editor.window_);
    MSG message{};
    while (!editor.finished_ && IsWindow(editor.window_))
    {
        const auto result = GetMessageW(&message,nullptr,0,0);
        if (result <= 0) { if (!result) PostQuitMessage(static_cast<int>(message.wParam)); break; }
        if (!IsDialogMessageW(editor.window_,&message))
        { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    if (enabled && IsWindow(owner)) EnableWindow(owner,TRUE);
    if (owner && IsWindow(owner)) SetActiveWindow(owner);
    if (editor.applied_ && editable) draft.swap(editor.draft_);
    return editor.applied_ && editable;
}

void LocalAttachmentWindow::CreateControls()
{
    background_ = CreateSolidBrush(RuntimeUiTheme::Background);
    font_ = FloatingToolStyle::Font(dpi_,14);
    const auto instance = GetModuleHandleW(nullptr);
    list_ = CreateWindowExW(WS_EX_CLIENTEDGE,L"LISTBOX",L"",
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS,
        0,0,0,0,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(List)),instance,nullptr);
    status_ = CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,0,0,0,0,window_,nullptr,instance,nullptr);
    preview_ = CreateWindowExW(WS_EX_CLIENTEDGE,L"STATIC",L"选中附件后预览；文档由默认应用打开。",
        WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,0,0,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(Picture)),instance,nullptr);
    const std::array<std::pair<int,const wchar_t*>,9> buttons{{
        {Add,L"选择文件…"},{Library,L"附件库 / 重新关联"},{PreviewId,L"预览 / 播放"},
        {Open,L"默认应用打开"},{Remove,L"移除关联"},{Undo,L"撤销移除"},
        {Apply,editable_?L"应用到草稿":L"关闭"},{Cancel,L"取消"},{Stop,L"停止播放"}}};
    for (const auto& [id,label] : buttons)
        if (!CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
            0,0,0,0,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr))
            throw std::runtime_error("Attachment button creation failed");
    for (HWND child = GetWindow(window_,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font_),FALSE);
    SendMessageW(list_,LB_SETITEMHEIGHT,0,RuntimeUiTheme::Scale(RowHeight,dpi_));
}

void LocalAttachmentWindow::Layout()
{
    if (!list_) return;
    RECT bounds{};GetClientRect(window_,&bounds);
    const int pad=RuntimeUiTheme::Scale(14,dpi_),gap=RuntimeUiTheme::Scale(8,dpi_);
    const int row=RuntimeUiTheme::Scale(34,dpi_);
    const int body=std::max(row,static_cast<int>(bounds.bottom)-row*4-pad*3);
    const int left=std::max(120,(static_cast<int>(bounds.right)-pad*3)*52/100);
    const auto place=[&](HWND child,int x,int y,int w,int h){MoveWindow(child,x,y,std::max(1,w),std::max(1,h),TRUE);};
    place(list_,pad,pad,left,body);
    place(preview_,pad*2+left,pad,bounds.right-left-pad*3,body-row-gap);
    place(GetDlgItem(window_,Stop),pad*2+left,pad+body-row,bounds.right-left-pad*3,row);
    const int quarter=std::max(1,(static_cast<int>(bounds.right)-pad*2-gap*3)/4);
    for (int i=0;i<4;++i)place(GetDlgItem(window_,Add+i),pad+i*(quarter+gap),pad*2+body,quarter,row);
    for (int i=0;i<4;++i)place(GetDlgItem(window_,Remove+i),pad+i*(quarter+gap),pad*2+body+row+gap,quarter,row);
    place(status_,pad,pad*2+body+row*2+gap*2,bounds.right-pad*2,row*2);
    if (!mediaAlias_.empty())
    {
        RECT r{};GetClientRect(preview_,&r);
        mciSendStringW((L"put "+mediaAlias_+L" window at 0 0 "+std::to_wstring(r.right)+L" "+std::to_wstring(r.bottom)).c_str(),nullptr,0,nullptr);
    }
}

const LocalAttachment* LocalAttachmentWindow::Selection() const noexcept
{
    const auto selected=static_cast<int>(SendMessageW(list_,LB_GETCURSEL,0,0));
    return selected>=0&&selected<static_cast<int>(shown_.size())?&shown_[selected]:nullptr;
}
void LocalAttachmentWindow::Status(std::wstring text)
{ SetWindowTextW(status_,text.c_str()); }
void LocalAttachmentWindow::Reload()
{
    shown_=libraryMode_?store_.Library():draft_;
    SendMessageW(list_,LB_RESETCONTENT,0,0);
    for(const auto& value:shown_)SendMessageW(list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(value.name.c_str()));
    if(!shown_.empty())SendMessageW(list_,LB_SETCURSEL,0,0);
    SetWindowTextW(GetDlgItem(window_,Add),libraryMode_?L"关联此附件":L"选择文件…");
    SetWindowTextW(GetDlgItem(window_,Library),libraryMode_?L"返回当前关联":L"附件库 / 重新关联");
    Status(libraryMode_?(store_.Error().empty()?L"此前导入的副本保留在这里；选择后重新关联，不重复复制。":store_.Error())
        :L"移除只解除关联；应用到草稿后，还需在原页面保存。取消不改变原关联。");
    Actions();InvalidateRect(window_,nullptr,FALSE);
}
void LocalAttachmentWindow::Actions()
{
    const auto* selected=Selection();
    EnableWindow(GetDlgItem(window_,Add),editable_&&draft_.size()<MaximumAttachmentsPerRecord&&(!libraryMode_||selected));
    EnableWindow(GetDlgItem(window_,Library),editable_);
    EnableWindow(GetDlgItem(window_,Remove),editable_&&!libraryMode_&&selected);
    EnableWindow(GetDlgItem(window_,Undo),editable_&&!undo_.empty());
    EnableWindow(GetDlgItem(window_,PreviewId),selected&&selected->kind!=LocalAttachmentKind::Document);
    EnableWindow(GetDlgItem(window_,Open),selected!=nullptr);
    EnableWindow(GetDlgItem(window_,Stop),!mediaAlias_.empty());
    ShowWindow(GetDlgItem(window_,Cancel),editable_?SW_SHOW:SW_HIDE);
}

void LocalAttachmentWindow::AddSelectedFile()
{
    if(!editable_)return;
    if(libraryMode_)
    {
        const auto* selected=Selection();if(!selected)return;
        if(std::any_of(draft_.begin(),draft_.end(),[&](const auto& value){return LocalAttachmentKey(value)==LocalAttachmentKey(*selected);}))
        {Status(L"此文件已关联，未重复添加。");return;}
        std::filesystem::path path;
        if(!store_.Resolve(*selected,path)){Status(store_.Error());return;}
        draft_.push_back(*selected);libraryMode_=false;Reload();return;
    }
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))
    {Status(L"文件选择窗口无法打开，请稍后重试。");return;}
    DWORD options=0;dialog->GetOptions(&options);
    dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_ALLOWMULTISELECT);
    const COMDLG_FILTERSPEC formats[]{{L"支持的本地附件",L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.pdf;*.txt;*.md;*.csv;*.rtf;*.docx;*.xlsx;*.pptx;*.wav;*.mp3;*.m4a;*.aac;*.flac;*.ogg;*.wma;*.mp4;*.mov;*.avi;*.wmv;*.mkv;*.webm"},{L"所有文件（选择后仍校验）",L"*.*"}};
    dialog->SetFileTypes(2,formats);dialog->SetTitle(L"选择要复制到本地附件库的文件");
    const auto shown=dialog->Show(window_);
    if(shown==HRESULT_FROM_WIN32(ERROR_CANCELLED)){Status(L"已取消选择，原关联保持。");return;}
    ComPtr<IShellItemArray> items;
    if(FAILED(shown)||FAILED(dialog->GetResults(&items))){Status(L"文件选择未完成，原关联保持。");return;}
    DWORD count=0;items->GetCount(&count);
    if(count>MaximumAttachmentsPerRecord){Status(L"每次最多选择16个文件，未添加。");return;}
    std::vector<LocalAttachment> candidate=draft_;std::size_t added=0,reused=0;
    for(DWORD i=0;i<count;++i)
    {
        if(candidate.size()>=MaximumAttachmentsPerRecord){Status(L"每条最多16个附件；本次关联未应用，已复制的库副本保留。");return;}
        ComPtr<IShellItem> item;PWSTR selected=nullptr;
        if(FAILED(items->GetItemAt(i,&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&selected)))
        {Status(L"所选对象不是可读取的本地文件，当前关联保持。");return;}
        const std::filesystem::path path(selected);CoTaskMemFree(selected);
        Status(L"正在校验并复制 "+path.filename().wstring()+L"…");UpdateWindow(window_);
        LocalAttachment reference;bool duplicate=false;
        if(!store_.Import(path,reference,duplicate)){Status(store_.Error()+L" 本次关联未应用；成功复制的副本仍在附件库。");return;}
        if(std::any_of(candidate.begin(),candidate.end(),[&](const auto& value){return LocalAttachmentKey(value)==LocalAttachmentKey(reference);}))
        {++reused;continue;}
        candidate.push_back(std::move(reference));++added;if(duplicate)++reused;
    }
    draft_.swap(candidate);Reload();
    Status(L"已添加 "+std::to_wstring(added)+L" 个；复用/跳过重复 "+std::to_wstring(reused)+L" 个。应用后请回原页保存。");
}

HBITMAP LocalAttachmentWindow::DecodeImage(const std::filesystem::path& path,unsigned edge)
{
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> converter;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))
        ||FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))
        ||FAILED(decoder->GetFrame(0,&frame)))return nullptr;
    UINT width=0,height=0;
    if(FAILED(frame->GetSize(&width,&height))||!width||!height
        ||static_cast<std::uint64_t>(width)*height>40000000ULL)return nullptr;
    const auto largest=std::max(width,height);
    const UINT w=std::max(1U,static_cast<UINT>(static_cast<std::uint64_t>(width)*std::min(edge,largest)/largest));
    const UINT h=std::max(1U,static_cast<UINT>(static_cast<std::uint64_t>(height)*std::min(edge,largest)/largest));
    if(FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(frame.Get(),w,h,WICBitmapInterpolationModeFant))
        ||FAILED(factory->CreateFormatConverter(&converter))
        ||FAILED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return nullptr;
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;
    info.bmiHeader.biHeight=-static_cast<LONG>(h);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* pixels=nullptr;const auto bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!bitmap)return nullptr;
    if(FAILED(converter->CopyPixels(nullptr,w*4,w*h*4,static_cast<BYTE*>(pixels))))
    {DeleteObject(bitmap);return nullptr;}
    return bitmap;
}
HBITMAP LocalAttachmentWindow::Thumbnail(const LocalAttachment& attachment)
{
    if(attachment.kind!=LocalAttachmentKind::Image)return nullptr;
    const auto key=LocalAttachmentKey(attachment);
    if(const auto found=thumbnails_.find(key);found!=thumbnails_.end())return found->second;
    std::filesystem::path path;HBITMAP bitmap=nullptr;
    if(store_.Resolve(attachment,path))bitmap=DecodeImage(path,RuntimeUiTheme::Scale(58,dpi_));
    thumbnails_.emplace(key,bitmap);return bitmap;
}
void LocalAttachmentWindow::StopMedia() noexcept
{
    if(!mediaAlias_.empty())
    {
        mciSendStringW((L"stop "+mediaAlias_).c_str(),nullptr,0,nullptr);
        mciSendStringW((L"close "+mediaAlias_).c_str(),nullptr,0,nullptr);
        mediaAlias_.clear();
    }
}
void LocalAttachmentWindow::Preview()
{
    const auto* selected=Selection();if(!selected)return;
    std::filesystem::path path;if(!store_.Resolve(*selected,path)){Status(store_.Error());return;}
    StopMedia();if(image_){DeleteObject(image_);image_=nullptr;}
    if(selected->kind==LocalAttachmentKind::Image)
    {
        image_=DecodeImage(path,600);
        Status(image_?L"图片预览（GIF显示首帧）。":L"图片无法解码或超过4000万像素预览限制；可用默认应用打开。");
    }
    else if(selected->kind==LocalAttachmentKind::Audio||selected->kind==LocalAttachmentKind::Video)
    {
        mediaAlias_=L"xiaomianAttachment"+std::to_wstring(reinterpret_cast<std::uintptr_t>(window_));
        std::wstring command=L"open \""+path.wstring()+L"\" type ";
        command+=selected->extension==L".wav"?L"waveaudio":selected->extension==L".avi"?L"avivideo":L"mpegvideo";
        command+=L" alias "+mediaAlias_;
        if(selected->kind==LocalAttachmentKind::Video)command+=L" parent "+std::to_wstring(reinterpret_cast<std::uintptr_t>(preview_))+L" style child";
        auto error=mciSendStringW(command.c_str(),nullptr,0,nullptr);
        if(!error)
        {
            if(selected->kind==LocalAttachmentKind::Video)Layout();
            error=mciSendStringW((L"play "+mediaAlias_+L" from 0").c_str(),nullptr,0,nullptr);
        }
        if(error){StopMedia();Status(L"本机无法预览此媒体或没有可用播放设备；文件仍保留，可用默认播放器打开。");}
        else Status(L"正在预览所选本地媒体；选择其他文件、停止或关闭窗口都会结束播放。");
    }
    Actions();InvalidateRect(preview_,nullptr,FALSE);
}
void LocalAttachmentWindow::OpenDefault()
{
    const auto* selected=Selection();if(!selected)return;
    std::filesystem::path path;if(!store_.Resolve(*selected,path)){Status(store_.Error());return;}
    StopMedia();
    const auto opened=reinterpret_cast<INT_PTR>(ShellExecuteW(window_,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL));
    Status(opened>32?L"已交给本机默认应用打开受控副本；小棉不执行文档内容或宏。"
        :L"默认应用未能打开；请检查本机是否安装了支持此格式的应用。");
    Actions();
}

void LocalAttachmentWindow::DrawRow(const DRAWITEMSTRUCT& item)
{
    if(item.itemID>=shown_.size())return;
    const auto& value=shown_[item.itemID];const bool selected=(item.itemState&ODS_SELECTED)!=0;
    const auto brush=CreateSolidBrush(selected?RuntimeUiTheme::Field:RuntimeUiTheme::Background);
    FillRect(item.hDC,&item.rcItem,brush);DeleteObject(brush);SetBkMode(item.hDC,TRANSPARENT);
    SelectObject(item.hDC,font_);SetTextColor(item.hDC,RuntimeUiTheme::Text);
    const int pad=RuntimeUiTheme::Scale(8,dpi_),edge=RuntimeUiTheme::Scale(58,dpi_);
    if(const auto thumb=Thumbnail(value))
    {
        BITMAP bitmap{};GetObjectW(thumb,sizeof(bitmap),&bitmap);HDC memory=CreateCompatibleDC(item.hDC);
        const auto previous=SelectObject(memory,thumb);
        BitBlt(item.hDC,item.rcItem.left+pad,item.rcItem.top+pad,bitmap.bmWidth,bitmap.bmHeight,memory,0,0,SRCCOPY);
        SelectObject(memory,previous);DeleteDC(memory);
    }
    else
    {
        RECT icon{item.rcItem.left+pad,item.rcItem.top+pad,item.rcItem.left+pad+edge,item.rcItem.bottom-pad};
        DrawTextW(item.hDC,LocalAttachmentKindLabel(value.kind),-1,&icon,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    }
    RECT text{item.rcItem.left+edge+pad*2,item.rcItem.top+pad,item.rcItem.right-pad,item.rcItem.bottom-pad};
    DrawTextW(item.hDC,value.name.c_str(),-1,&text,DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    text.top+=RuntimeUiTheme::Scale(28,dpi_);SetTextColor(item.hDC,RuntimeUiTheme::MutedText);
    auto detail=LocalAttachmentDescription(value);detail.erase(0,value.name.size()+3);
    if(!std::filesystem::exists(store_.Root()/L"objects"/LocalAttachmentKey(value)))detail+=L" · 文件缺失";
    DrawTextW(item.hDC,detail.c_str(),-1,&text,DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    if(item.itemState&ODS_FOCUS)DrawFocusRect(item.hDC,&item.rcItem);
}
void LocalAttachmentWindow::Finish(bool apply)
{
    StopMedia();applied_=apply&&editable_;finished_=true;
    ShowWindow(window_,SW_HIDE);
}
LRESULT CALLBACK LocalAttachmentWindow::Procedure(HWND window,UINT message,WPARAM wParam,LPARAM lParam)
{
    auto* self=reinterpret_cast<LocalAttachmentWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE)
    {self=static_cast<LocalAttachmentWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);self->window_=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(!self)return DefWindowProcW(window,message,wParam,lParam);
    try{return self->Handle(message,wParam,lParam);}
    catch(...){self->Status(L"刚才的附件操作未完成，原关联和副本仍保留。");return 0;}
}
LRESULT LocalAttachmentWindow::Handle(UINT message,WPARAM wParam,LPARAM lParam)
{
    switch(message)
    {
    case WM_CLOSE:Finish(false);return 0;
    case WM_SIZE:Layout();return 0;
    case WM_DPICHANGED:
        dpi_=HIWORD(wParam);
        if(font_)DeleteObject(font_); font_=FloatingToolStyle::Font(dpi_,14);
        for(HWND child=GetWindow(window_,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
        {const auto& r=*reinterpret_cast<RECT*>(lParam);SetWindowPos(window_,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);}
        Layout();return 0;
    case WM_GETMINMAXINFO:
        {auto& size=*reinterpret_cast<MINMAXINFO*>(lParam);size.ptMinTrackSize={RuntimeUiTheme::Scale(560,dpi_),RuntimeUiTheme::Scale(430,dpi_)};}return 0;
    case WM_KEYDOWN:if(wParam==VK_ESCAPE){Finish(false);return 0;}break;
    case WM_COMMAND:
        switch(LOWORD(wParam))
        {
        case List:if(HIWORD(wParam)==LBN_SELCHANGE){StopMedia();if(image_){DeleteObject(image_);image_=nullptr;}InvalidateRect(preview_,nullptr,FALSE);Actions();}return 0;
        case Add:AddSelectedFile();return 0;
        case Library:StopMedia();libraryMode_=!libraryMode_;Reload();return 0;
        case PreviewId:Preview();return 0;
        case Open:OpenDefault();return 0;
        case Remove:
            if(editable_&&!libraryMode_)
            {
                const auto selected=static_cast<int>(SendMessageW(list_,LB_GETCURSEL,0,0));
                if(selected>=0&&selected<static_cast<int>(draft_.size()))
                {undo_=draft_;draft_.erase(draft_.begin()+selected);StopMedia();Reload();Status(L"仅解除草稿关联；可撤销移除，库副本与用户原文件保持。");}
            }return 0;
        case Undo:if(editable_&&!undo_.empty()){draft_.swap(undo_);undo_.clear();libraryMode_=false;Reload();}return 0;
        case Apply:Finish(true);return 0;
        case Cancel:case IDCANCEL:Finish(false);return 0;
        case Stop:StopMedia();Actions();Status(L"播放已停止。");return 0;
        }
        break;
    case WM_DRAWITEM:
        {
            const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if(item.CtlID==List)DrawRow(item);
            else if(item.CtlID==Picture)
            {
                FillRect(item.hDC,&item.rcItem,background_);SetBkMode(item.hDC,TRANSPARENT);SetTextColor(item.hDC,RuntimeUiTheme::Text);SelectObject(item.hDC,font_);
                if(image_)
                {
                    BITMAP bitmap{};GetObjectW(image_,sizeof(bitmap),&bitmap);
                    const auto width=item.rcItem.right-item.rcItem.left,height=item.rcItem.bottom-item.rcItem.top;
                    const double scale=std::min(static_cast<double>(width)/bitmap.bmWidth,static_cast<double>(height)/bitmap.bmHeight);
                    const int w=static_cast<int>(bitmap.bmWidth*scale),h=static_cast<int>(bitmap.bmHeight*scale);
                    HDC memory=CreateCompatibleDC(item.hDC);const auto old=SelectObject(memory,image_);
                    SetStretchBltMode(item.hDC,HALFTONE);StretchBlt(item.hDC,(width-w)/2,(height-h)/2,w,h,memory,0,0,bitmap.bmWidth,bitmap.bmHeight,SRCCOPY);
                    SelectObject(memory,old);DeleteDC(memory);
                }
                else if(mediaAlias_.empty())
                {RECT text=item.rcItem;InflateRect(&text,-12,-12);DrawTextW(item.hDC,L"图片可预览；音视频按本机解码能力播放。\n文档由你明确选择默认应用打开。",-1,&text,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);}
            }
        }return TRUE;
    case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:
        SetBkColor(reinterpret_cast<HDC>(wParam),RuntimeUiTheme::Background);SetTextColor(reinterpret_cast<HDC>(wParam),RuntimeUiTheme::Text);return reinterpret_cast<LRESULT>(background_);
    case WM_NCDESTROY:{const auto destroyed=window_;window_=nullptr;return DefWindowProcW(destroyed,message,wParam,lParam);}
    }
    return DefWindowProcW(window_,message,wParam,lParam);
}
