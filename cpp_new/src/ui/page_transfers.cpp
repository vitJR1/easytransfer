// "Transfers" page: progress, pause/resume, cancel, open the received folder.
#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/util.h"
#include "imgui.h"
#include "ui/shell.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

namespace et {
namespace {

struct Look {
    ImVec4 color;      // progress bar and status text
    std::string text;  // status line
};

Look Describe(const Transfer& t) {
    const uint64_t total = t.Total(), done = t.DoneBytes();
    const int pct = total ? (int)(done * 100 / total) : 0;
    const std::string amount = FormatBytes((double)done) + " из " + FormatBytes((double)total);
    switch (t.GetState()) {
        case State::Done: return {theme::kGreen, t.Message()};
        case State::Error: return {theme::kRed, t.Message()};
        case State::Cancelled: return {theme::kTextDim, t.Message()};
        case State::Preparing:
        case State::Waiting: return {theme::kAccent, t.Message() + (t.Paused() ? "  (на паузе)" : "")};
        case State::Reconnecting:
        case State::Interrupted: return {theme::kYellow, t.Message() + "  ·  " + std::to_string(pct) + "%"};
        case State::Active: break;
    }
    if (t.Paused()) return {theme::kYellow, "Пауза  ·  " + std::to_string(pct) + "%  ·  " + amount};
    std::string s = std::to_string(pct) + "%  ·  " + amount;
    if (const double sp = t.Speed(); sp > 0)
        s += "  ·  " + FormatRate(sp) + "  ·  осталось " + FormatDuration((double)(total - done) / sp);
    return {theme::kAccent, s};
}

}  // namespace

void Ui::DrawTransfersPage() {
    const int active = ActiveCount();
    const int finished = (int)transfers_.size() - active;
    std::string sub = transfers_.empty() ? "здесь появятся отправленные и полученные файлы"
                                         : "активных: " + std::to_string(active) + " · завершено: " + std::to_string(finished);
    if (DrawContentHeader("Передачи", sub, finished > 0 ? "Очистить завершённые" : nullptr))
        std::erase_if(transfers_, [](const std::shared_ptr<Transfer>& t) { return t->Finished(); });

    ImGui::BeginChild("##transfers", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    if (transfers_.empty()) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const char* text = "Пока ничего не передавалось";
        const ImVec2 ts = ImGui::CalcTextSize(text);
        ImGui::SetCursorPos(ImVec2((avail.x - ts.x) * 0.5f, avail.y * 0.4f));
        ImGui::TextDisabled("%s", text);
    }
    auto list = transfers_;  // rows may remove themselves
    for (const auto& t : list) DrawTransferRow(t);
    ImGui::EndChild();
}

void Ui::DrawTransferRow(const std::shared_ptr<Transfer>& t) {
    const float sc = dpiScale_;
    const float em = ImGui::GetFontSize();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushID(t->id.c_str());

    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float pad = 14 * sc;
    const float rowH = 6.1f * em;
    const ImVec2 b(a.x + w, a.y + rowH);
    // Sunken plate like settings groups.
    dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::kInset), 14 * sc);
    dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), IM_COL32(0, 0, 0, 90), 14 * sc, 0, 2.0f * sc);

    // Direction icon in a circle.
    const bool out = t->direction == Direction::Out;
    const ImVec4 dirColor = out ? theme::kAccent : theme::kGreen;
    const float r = 1.25f * em;
    const ImVec2 ic(a.x + pad + r, a.y + pad + r);
    dl->AddCircleFilled(ic, r, ImGui::GetColorU32(ImVec4(dirColor.x, dirColor.y, dirColor.z, 0.16f)), 40);
    ImGui::PushFont(nullptr, em * 1.15f);
    theme::IconCentered(dl, ic.x, ic.y, out ? theme::kIconUpload : theme::kIconDownload, ImGui::GetColorU32(dirColor));
    ImGui::PopFont();

    // Title line: name, direction and peer; details below.
    const float tx = ic.x + r + 14 * sc;
    const float ty = a.y + pad - 1 * sc;
    ImFont* bold = theme::Bold() ? theme::Bold() : ImGui::GetFont();
    const std::string title = (t->IsFolder() ? std::string(theme::kIconFolder) : std::string(theme::kIconDocument)) + "  " + t->Title();
    dl->AddText(bold, em * 1.02f, ImVec2(tx, ty), ImGui::GetColorU32(theme::kText), title.c_str());
    const float titleW = bold->CalcTextSizeA(em * 1.02f, FLT_MAX, 0, title.c_str()).x;
    const std::string where = out ? "→ " + t->peer : "от " + t->peer;
    dl->AddText(ImGui::GetFont(), em, ImVec2(tx + titleW + 10 * sc, ty + 1 * sc), ImGui::GetColorU32(theme::kTextDim), where.c_str());
    std::string details;
    if (t->Count()) details = FilesWord(t->Count()) + "  ·  " + FormatBytes((double)t->Total());
    dl->AddText(ImGui::GetFont(), em * 0.88f, ImVec2(tx, ty + em * 1.45f), ImGui::GetColorU32(theme::kTextDim), details.c_str());

    // Buttons on the right.
    const float bd = ImGui::GetFrameHeight() * 1.15f;
    float bx = b.x - pad - bd;
    const float by = a.y + pad - 3 * sc;
    auto button = [&](const char* id, const char* icon, const char* tip, const ImVec4& col) {
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        bx -= bd + 4 * sc;
        return theme::IconButton(id, icon, tip, col);
    };
    if (!t->Finished()) {
        if (button("##cancel", theme::kIconClose, "Отменить", theme::kRed)) confirmCancel_ = t;
        if (t->Paused()) {
            if (button("##resume", theme::kIconPlay, "Продолжить", theme::kGreen)) t->Resume();
        } else if (button("##pause", theme::kIconPause, "Пауза", theme::kText)) {
            t->Pause();
        }
    } else {
        if (button("##remove", theme::kIconDelete, "Убрать из списка", theme::kTextDim))
            std::erase(transfers_, t);
        if (t->direction == Direction::In && t->GetState() == State::Done &&
            button("##open", theme::kIconFolderOpen, "Открыть папку", theme::kAccent))
            OpenInExplorer(t->Folder());
    }

    // Progress and status along the bottom.
    const Look look = Describe(*t);
    const float barY = b.y - pad - em * 1.55f;
    const float frac = t->GetState() == State::Done ? 1.0f : t->Total() ? (float)((double)t->DoneBytes() / (double)t->Total()) : 0.0f;
    theme::ProgressBar(dl, ImVec2(tx, barY), ImVec2(b.x - pad, barY + 6 * sc), frac, look.color);
    const ImVec4 textColor = t->Finished() ? look.color : theme::kTextDim;
    dl->AddText(ImGui::GetFont(), em * 0.9f, ImVec2(tx, barY + 10 * sc), ImGui::GetColorU32(textColor), look.text.c_str());

    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + 10 * sc));
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::PopID();
}

}  // namespace et
