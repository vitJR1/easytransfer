// "Settings" page: grouped list like minitasks.
#include "core/settings_store.h"
#include "core/util.h"
#include "imgui.h"
#include "net/netinfo.h"
#include "ui/shell.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

namespace et {

void Ui::DrawSettingsPage() {
    DrawContentHeader("Настройки", "изменения применяются сразу");
    ImGui::BeginChild("##settings", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);

    theme::BeginSettingsGroup("recv", "ПРИЁМ ФАЙЛОВ");
    theme::SettingRow("Принимать файлы",
                      "Другие устройства видят, что вы готовы принять, и могут отправить запрос. Каждый приём вы подтверждаете.");
    bool on = service_->Receiving();
    if (theme::Toggle("##recv", &on)) SetReceiving(on);

    const std::string dir = ToUtf8(service_->SaveDir().wstring());
    theme::SettingRow("Папка для полученных файлов", dir.c_str());
    if (theme::PillButton("Изменить…")) {
        if (auto picked = PickFolder(hwnd_, L"Папка для полученных файлов", service_->SaveDir())) {
            service_->SetSaveDir(*picked);
            settings_.saveDir = *picked;
            SaveSettings(settings_);
            SetStatus("Файлы будут сохраняться в " + ToUtf8(picked->wstring()));
        }
    }
    ImGui::SameLine();
    if (theme::PillButton("Открыть")) OpenInExplorer(service_->SaveDir());
    theme::EndSettingsGroup();

    theme::BeginSettingsGroup("net", "СЕТЬ");
    theme::SettingRow("Имя устройства", "так вас видят другие компьютеры");
    ImGui::TextUnformatted(service_->Name().c_str());
    theme::SettingRow("Адреса", "сетевые подключения этого компьютера");
    const auto addrs = LocalAddresses();
    if (addrs.empty()) ImGui::TextDisabled("нет подключений");
    for (const LocalAddress& a : addrs) {
        ImGui::TextUnformatted(a.ip.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", a.adapter.c_str());
    }
    theme::SettingRow("Порты", "должны быть разрешены в брандмауэре Windows для частной сети");
    ImGui::Text("UDP %u — поиск", service_->DiscoveryPort());
    ImGui::Text("TCP %u — передача", service_->TransferPort());
    theme::EndSettingsGroup();

    theme::BeginSettingsGroup("about", "О ПРОГРАММЕ");
    const std::string ver = std::string("версия ") + kVersion + " · протокол " + std::to_string(kProtoVersion);
    theme::SettingRow(kAppName, ver.c_str());
    ImGui::TextDisabled("передача файлов по локальной сети");
    theme::EndSettingsGroup();

    ImGui::EndChild();
}

}  // namespace et
