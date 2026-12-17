#include "ui/shell.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace et {
namespace {

std::optional<fs::path> ItemPath(IShellItem* item) {
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) return std::nullopt;
    fs::path out = p;
    CoTaskMemFree(p);
    return out;
}

}  // namespace

std::vector<fs::path> PickFiles(HWND owner, const wchar_t* title) {
    std::vector<fs::path> out;
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    dlg->SetTitle(title);
    if (FAILED(dlg->Show(owner))) return out;
    ComPtr<IShellItemArray> items;
    if (FAILED(dlg->GetResults(&items))) return out;
    DWORD n = 0;
    items->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, &item)))
            if (auto p = ItemPath(item.Get())) out.push_back(*p);
    }
    return out;
}

std::optional<fs::path> PickFolder(HWND owner, const wchar_t* title, const fs::path& start) {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return std::nullopt;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title);
    if (!start.empty()) {
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) dlg->SetFolder(folder.Get());
    }
    if (FAILED(dlg->Show(owner))) return std::nullopt;
    ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item))) return std::nullopt;
    return ItemPath(item.Get());
}

void OpenInExplorer(const fs::path& folder) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void FlashIfInactive(HWND hwnd) {
    if (!hwnd || GetForegroundWindow() == hwnd) return;
    FLASHWINFO fi{sizeof(fi), hwnd, FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0};
    FlashWindowEx(&fi);
}

std::vector<fs::path> DroppedPaths(HDROP drop) {
    std::vector<fs::path> out;
    const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i) {
        const UINT len = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring s(len, L'\0');
        DragQueryFileW(drop, i, s.data(), len + 1);
        out.emplace_back(s);
    }
    DragFinish(drop);
    return out;
}

}  // namespace et
