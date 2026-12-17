// Modal popups: incoming request, cancel confirmation, exit confirmation.
#include <algorithm>
#include <cfloat>

#include "core/util.h"
#include "imgui.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

namespace et {
namespace {

// Popup look: panel color, rounded, roomy. Returns true while the popup is open.
bool BeginStyledModal(const char* id, float width) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * theme::Scale(), 22 * theme::Scale()));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18 * theme::Scale());
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::kPanel);
    const bool open = ImGui::BeginPopupModal(id, nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return open;
}

// Buttons aligned to the right edge: returns the index clicked, or -1.
int RightButtons(std::initializer_list<std::pair<const char*, bool>> buttons) {
    const float sc = theme::Scale();
    float total = 0;
    for (const auto& [label, accent] : buttons) total += ImGui::CalcTextSize(label).x + 28 * sc + 10 * sc;
    ImGui::Dummy(ImVec2(0, 8 * sc));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - total + 10 * sc);
    int i = 0, clicked = -1;
    for (const auto& [label, accent] : buttons) {
        if (i) ImGui::SameLine(0, 10 * sc);
        if (theme::PillButton(label, accent)) clicked = i;
        ++i;
    }
    return clicked;
}

}  // namespace

void Ui::DrawPopups() {
    DrawIncomingPopup();
    DrawConfirmPopups();
}

void Ui::DrawIncomingPopup() {
    std::shared_ptr<Request> r;
    {
        std::lock_guard lk(mu_);
        for (auto& q : requests_)
            if (!q->answered) {
                r = q;
                break;
            }
    }
    if (!r) return;
    const float em = ImGui::GetFontSize();
    const float sc = dpiScale_;
    if (!ImGui::IsPopupOpen("##incoming")) ImGui::OpenPopup("##incoming");
    if (!BeginStyledModal("##incoming", 30 * em)) return;

    // Header: download icon in a circle + title.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float cr = 1.4f * em;
    dl->AddCircleFilled(ImVec2(p.x + cr, p.y + cr), cr, ImGui::GetColorU32(ImVec4(theme::kGreen.x, theme::kGreen.y, theme::kGreen.z, 0.16f)), 40);
    ImGui::PushFont(nullptr, em * 1.3f);
    theme::IconCentered(dl, p.x + cr, p.y + cr, theme::kIconDownload, ImGui::GetColorU32(theme::kGreen));
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(p.x + cr * 2 + 14 * sc, p.y + 2 * sc));
    ImGui::BeginGroup();
    theme::Title("Входящие файлы", 1.2f);
    ImGui::TextDisabled("от «%s»", r->sender.c_str());
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(ImVec2(p.x, std::max(ImGui::GetCursorScreenPos().y, p.y + cr * 2) + 10 * sc));

    ImGui::TextWrapped("%s хочет отправить вам %s, %s:", r->sender.c_str(), FilesWord(r->plan.files.size()).c_str(),
                       FormatBytes((double)r->plan.Total()).c_str());

    // List of top items in a sunken block.
    const size_t n = r->plan.tops.size();
    const float rowH = ImGui::GetTextLineHeightWithSpacing() * 1.15f;
    const float listH = std::min<float>((float)std::min<size_t>(n, 7) * rowH + 16 * sc, 8.5f * rowH);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::kInset);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12 * sc);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * sc, 8 * sc));
    ImGui::BeginChild("##tops", ImVec2(0, listH), ImGuiChildFlags_AlwaysUseWindowPadding);
    for (const TopItem& t : r->plan.tops) {
        ImGui::TextColored(t.isDir ? theme::kYellow : theme::kAccent, "%s", t.isDir ? theme::kIconFolder : theme::kIconDocument);
        ImGui::SameLine();
        ImGui::TextUnformatted(t.name.c_str());
        const std::string info = t.isDir ? FilesWord(t.count) + ", " + FormatBytes((double)t.size) : FormatBytes((double)t.size);
        ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(info.c_str()).x);
        ImGui::TextDisabled("%s", info.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.88f);
    const std::string dest = "Сохранится в " + ToUtf8(service_->SaveDir().wstring());
    ImGui::TextDisabled("%s", dest.c_str());
    const double left = r->deadline - NowSeconds();
    ImGui::TextDisabled("Автоматически отклонится через %s", FormatDuration(std::max(0.0, left)).c_str());
    ImGui::PopFont();

    int clicked = RightButtons({{"Отклонить", false}, {"Принять", true}});
    if (test_.autoAcceptAfter >= 0 && left < kConfirmTimeoutSec - test_.autoAcceptAfter) clicked = 1;
    if (clicked >= 0 || left <= 0) {
        {
            std::lock_guard lk(mu_);
            if (!r->answered) {
                r->answered = true;
                r->answer.set_value(clicked == 1);
            }
        }
        if (clicked == 1) page_ = Page::Transfers;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Ui::DrawConfirmPopups() {
    const float em = ImGui::GetFontSize();
    if (confirmCancel_ && !ImGui::IsPopupOpen("##cancel")) ImGui::OpenPopup("##cancel");
    if (BeginStyledModal("##cancel", 26 * em)) {
        theme::Title("Отменить передачу?", 1.2f);
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("«%s» — недокачанные файлы будут удалены у получателя. Полностью переданные останутся.",
                            confirmCancel_ ? confirmCancel_->Title().c_str() : "");
        ImGui::PopTextWrapPos();
        const int c = RightButtons({{"Продолжить передачу", false}, {"Отменить", true}});
        if (c == 1 && confirmCancel_) confirmCancel_->Cancel();
        if (c >= 0 || !confirmCancel_ || confirmCancel_->Finished()) {
            confirmCancel_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (confirmExit_ && !ImGui::IsPopupOpen("##exit")) ImGui::OpenPopup("##exit");
    if (BeginStyledModal("##exit", 26 * em)) {
        theme::Title("Закрыть EasyTransfer?", 1.2f);
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        const int n = ActiveCount();
        ImGui::TextDisabled("Незавершённых передач: %d. Если закрыть программу, они будут отменены.", n);
        ImGui::PopTextWrapPos();
        const int c = RightButtons({{"Остаться", false}, {"Закрыть", true}});
        if (c == 1 || n == 0) quit_ = true;
        if (c >= 0 || n == 0) {
            confirmExit_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace et
