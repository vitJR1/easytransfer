#pragma once
// Settings saved between runs: %APPDATA%\EasyTransfer\settings.ini (UTF-8, key=value).
#include <filesystem>

#include "core/config.h"

namespace et {

std::filesystem::path DefaultSaveDir();  // Downloads\EasyTransfer
Settings LoadSettings();
void SaveSettings(const Settings& s);

}  // namespace et
