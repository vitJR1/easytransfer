#include "core/settings_store.h"

#include <windows.h>
#include <shlobj.h>

#include <fstream>
#include <string>

#include "core/util.h"

namespace et {
namespace {

std::filesystem::path KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

std::filesystem::path SettingsFile() {
    std::filesystem::path dir = KnownFolder(FOLDERID_RoamingAppData);
    if (dir.empty()) return {};
    return dir / kAppNameW / L"settings.ini";
}

}  // namespace

std::filesystem::path DefaultSaveDir() {
    std::filesystem::path dl = KnownFolder(FOLDERID_Downloads);
    if (dl.empty()) dl = KnownFolder(FOLDERID_Profile) / L"Downloads";
    return dl / kAppNameW;
}

Settings LoadSettings() {
    Settings s;
    s.saveDir = DefaultSaveDir();
    const std::filesystem::path file = SettingsFile();
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        try {
            if (key == "save_dir" && !value.empty()) s.saveDir = FromUtf8(value);
            else if (key == "receiving") s.receiving = value == "1";
            else if (key == "device_name") s.deviceName = value;
        } catch (const std::exception&) {
        }
    }
    return s;
}

void SaveSettings(const Settings& s) {
    const std::filesystem::path file = SettingsFile();
    if (file.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::trunc);
    out << "save_dir=" << ToUtf8(s.saveDir.wstring()) << "\n";
    out << "receiving=" << (s.receiving ? 1 : 0) << "\n";
    if (!s.deviceName.empty()) out << "device_name=" << s.deviceName << "\n";
}

}  // namespace et
