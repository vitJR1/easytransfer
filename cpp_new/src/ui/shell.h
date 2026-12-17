#pragma once
// Windows shell: file/folder pickers, opening folders in Explorer.
#include <windows.h>
#include <shellapi.h>

#include <filesystem>
#include <optional>
#include <vector>

namespace et {

// Empty when the user cancels.
std::vector<std::filesystem::path> PickFiles(HWND owner, const wchar_t* title);
std::optional<std::filesystem::path> PickFolder(HWND owner, const wchar_t* title, const std::filesystem::path& start = {});
void OpenInExplorer(const std::filesystem::path& folder);
void FlashIfInactive(HWND hwnd);
// Paths dropped on the window (WM_DROPFILES); releases the drop handle.
std::vector<std::filesystem::path> DroppedPaths(HDROP drop);

}  // namespace et
