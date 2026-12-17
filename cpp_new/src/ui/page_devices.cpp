// "Devices" page: who is in the network, and sending to them.
#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/util.h"
#include "imgui.h"
#include "ui/shell.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

namespace et {

void Ui::DrawDevicesPage() {
    const float sc = dpiScale_;
    const float em = ImGui::GetFontSize();
    auto peers = service_->Peers();
    std::vector<const Peer*> list;
    for (const auto& [id, p] : peers) list.push_back(&p);
    std::sort(list.begin(), list.end(), [](const Peer* a, const Peer* b) {
        if (a->receiving != b->receiving) return a->receiving;  // ready ones first
        return a->name < b->name;
    });
    if (!peers.count(selectedPeer_)) selectedPeer_ = list.empty() ? "" : list.front()->id;

    const std::string sub = list.empty() ? "ищем другие компьютеры с EasyTransfer"
                                         : DevicesWord(list.size()) + " в сети · вас видят как «" + service_->Name() + "»";
    DrawContentHeader("Устройства в сети", sub);

    const float footerH = ImGui::GetTextLineHeightWithSpacing() + 6 * sc;
    ImGui::BeginChild("##devices", ImVec2(0, -footerH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (list.empty()) {
        // Empty state: soft circle with an icon and hints, centered.
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 o = ImGui::GetCursorScreenPos();
        const ImVec2 c(o.x + avail.x * 0.5f, o.y + avail.y * 0.36f);
        const float r = 2.6f * em;
        const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 2.2f);
        for (int i = 1; i <= 4; ++i)
            dl->AddCircleFilled(c, r + i * (3 + pulse * 2) * sc, ImGui::GetColorU32(ImVec4(0.20f, 0.45f, 0.95f, 0.035f)), 48);
        dl->AddCircleFilled(c, r, ImGui::GetColorU32(theme::kInset), 48);
        ImGui::PushFont(nullptr, em * 1.9f);
        theme::IconCentered(dl, c.x, c.y, theme::kIconWifi, ImGui::GetColorU32(theme::kAccent));
        ImGui::PopFont();
        auto centered = [&](float y, const char* text, bool bold, const ImVec4& col) {
            ImFont* f = bold ? theme::Bold() : ImGui::GetFont();
            const float fs = bold ? em * 1.15f : em * 0.95f;
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, text);
            dl->AddText(f, fs, ImVec2(std::floor(c.x - ts.x * 0.5f), y), ImGui::GetColorU32(col), text);
        };
        float y = c.y + r + 22 * sc;
        centered(y, "Ищем устройства…", true, theme::kText);
        y += em * 1.8f;
        centered(y, "Запустите EasyTransfer на другом компьютере в этой же сети.", false, theme::kTextDim);
        y += em * 1.45f;
        centered(y, "Если устройство не появляется, разрешите программе доступ в брандмауэре (частная сеть).", false,
                 theme::kTextDim);
        ImGui::EndChild();
        return;
    }

    const float rowH = 3.6f * em;
    const float avR = 1.15f * em;
    for (const Peer* p : list) {
        ImGui::PushID(p->id.c_str());
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const ImVec2 b(a.x + w, a.y + rowH);
        const bool selected = p->id == selectedPeer_;

        // Buttons on the right first, so that the row's selectable does not steal their clicks.
        const char* lbFiles = "Файлы";
        const char* lbFolder = "Папка";
        const float pillPad = 28 * sc;
        const float bwFiles = ImGui::CalcTextSize(lbFiles).x + pillPad, bwFolder = ImGui::CalcTextSize(lbFolder).x + pillPad;
        const float btnY = a.y + (rowH - ImGui::GetFrameHeight()) * 0.5f;
        float bx = b.x - 12 * sc - bwFolder;
        ImGui::SetCursorScreenPos(ImVec2(bx, btnY));
        ImGui::SetNextItemAllowOverlap();
        if (!p->receiving) ImGui::BeginDisabled();
        const bool sendFolder = theme::PillButton(lbFolder);
        bx -= 8 * sc + bwFiles;
        ImGui::SetCursorScreenPos(ImVec2(bx, btnY));
        const bool sendFiles = theme::PillButton(lbFiles, true);
        if (!p->receiving) ImGui::EndDisabled();
        const float buttonsLeft = bx;

        // Row background and selection.
        ImGui::SetCursorScreenPos(a);
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##row", ImVec2(buttonsLeft - a.x - 8 * sc, rowH));
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) selectedPeer_ = p->id;
        const bool doubleClicked = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (selected) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4(theme::kSelect.x, theme::kSelect.y, theme::kSelect.z, 0.55f)), 14 * sc);
        else if (hovered) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::kHover), 14 * sc);
        if (selected) dl->AddRectFilled(ImVec2(a.x, a.y + rowH * 0.25f), ImVec2(a.x + 3 * sc, b.y - rowH * 0.25f),
                                        ImGui::GetColorU32(theme::kAccent), 2 * sc);

        // Avatar, name, address, status.
        const float cy = a.y + rowH * 0.5f;
        theme::LetterAvatar(dl, ImVec2(a.x + 14 * sc + avR, cy), avR, p->name.c_str());
        const float tx = a.x + 14 * sc + avR * 2 + 14 * sc;
        ImFont* bold = theme::Bold() ? theme::Bold() : ImGui::GetFont();
        const float lh = ImGui::GetTextLineHeight();
        dl->AddText(bold, em * 1.02f, ImVec2(tx, cy - lh * 1.02f), ImGui::GetColorU32(theme::kText), p->name.c_str());
        const std::string addr = p->ip;
        dl->AddText(ImGui::GetFont(), em * 0.88f, ImVec2(tx, cy + 2 * sc), ImGui::GetColorU32(theme::kTextDim), addr.c_str());

        // Status chip right before the buttons.
        const char* st = p->receiving ? "готов принять" : "приём выключен";
        const ImVec4 stc = p->receiving ? theme::kGreen : theme::kTextDim;
        const float fs = em * 0.85f;
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, st);
        const float chipW = ts.x + 26 * sc, chipH = ts.y + 8 * sc;
        const ImVec2 c1(buttonsLeft - 16 * sc - chipW, cy - chipH * 0.5f), c2(c1.x + chipW, c1.y + chipH);
        dl->AddRectFilled(c1, c2, ImGui::GetColorU32(ImVec4(stc.x, stc.y, stc.z, 0.12f)), chipH * 0.5f);
        dl->AddCircleFilled(ImVec2(c1.x + 11 * sc, cy), 3.5f * sc, ImGui::GetColorU32(stc), 16);
        dl->AddText(ImGui::GetFont(), fs, ImVec2(c1.x + 19 * sc, cy - ts.y * 0.5f), ImGui::GetColorU32(stc), st);

        if (hovered && !p->receiving) ImGui::SetTooltip("Попросите включить приём на этом устройстве");
        ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + 6 * sc));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();

        if (sendFiles || (doubleClicked && p->receiving)) {
            selectedPeer_ = p->id;
            StartSend(*p, PickFiles(hwnd_, FromUtf8("Файлы для " + p->name).c_str()));
        } else if (sendFolder) {
            selectedPeer_ = p->id;
            if (auto dir = PickFolder(hwnd_, FromUtf8("Папка для " + p->name).c_str())) StartSend(*p, {*dir});
        }
    }
    ImGui::EndChild();

    // Footer hint.
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.86f);
    ImGui::TextDisabled("Подсказка: перетащите файлы или папку в окно — они уйдут выбранному устройству.");
    ImGui::PopFont();
}

}  // namespace et
