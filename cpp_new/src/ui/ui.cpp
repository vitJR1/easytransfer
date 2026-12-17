// Layout of the window: title bar, sidebar, metric cards, page card. Engine <-> UI bridge.
#include "ui/ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/settings_store.h"
#include "core/util.h"
#include "imgui.h"
#include "net/netinfo.h"
#include "ui/shell.h"
#include "ui/ui_theme.h"

namespace et {

// ---------------------------------------------------------------------------
// Engine -> UI (called from worker threads)

bool Ui::Ask(const std::string& sender, const Plan& plan) {
    auto r = std::make_shared<Request>();
    r->sender = sender;
    r->plan = plan;
    r->deadline = NowSeconds() + kConfirmTimeoutSec;
    std::future<bool> answer = r->answer.get_future();
    {
        std::lock_guard lk(mu_);
        if (shuttingDown_) return false;
        requests_.push_back(r);
    }
    Notify();
    FlashIfInactive(hwnd_);
    if (answer.wait_for(std::chrono::seconds(kConfirmTimeoutSec)) == std::future_status::ready) return answer.get();
    {
        std::lock_guard lk(mu_);
        if (!r->answered) {  // nobody answered in time: the popup goes away
            r->answered = true;
            r->answer.set_value(false);
        }
    }
    Notify();
    return answer.get();
}

void Ui::OnNewTransfer(std::shared_ptr<Transfer> t) {
    {
        std::lock_guard lk(mu_);
        newTransfers_.push_back(std::move(t));
    }
    Notify();
}

void Ui::Shutdown() {
    std::lock_guard lk(mu_);
    shuttingDown_ = true;
    for (auto& r : requests_)
        if (!r->answered) {
            r->answered = true;
            r->answer.set_value(false);
        }
    requests_.clear();
}

void Ui::SetTestHooks(UiTestHooks h) {
    test_ = std::move(h);
    if (test_.page >= 0 && test_.page <= 2) page_ = (Page)test_.page;
}

void Ui::PullEngineEvents() {
    std::lock_guard lk(mu_);
    for (auto& t : newTransfers_) transfers_.insert(transfers_.begin(), t);
    newTransfers_.clear();
    while (!requests_.empty() && requests_.front()->answered) requests_.pop_front();
}

// ---------------------------------------------------------------------------
// Actions

int Ui::ActiveCount() const {
    int n = 0;
    for (const auto& t : transfers_) n += !t->Finished();
    return n;
}

void Ui::SetStatus(std::string text, bool error) {
    status_ = std::move(text);
    statusError_ = error;
    statusUntil_ = NowSeconds() + 6;
}

void Ui::SetReceiving(bool on) {
    service_->SetReceiving(on);
    settings_.receiving = on;
    SaveSettings(settings_);
    SetStatus(on ? "Приём включён — другие устройства могут отправлять вам файлы" : "Приём выключен. Начатые передачи продолжатся");
}

void Ui::StartSend(const Peer& peer, std::vector<std::filesystem::path> paths) {
    if (paths.empty()) return;
    service_->Send(peer, std::move(paths));
    page_ = Page::Transfers;
}

void Ui::UpdateStats() {
    const double now = NowSeconds();
    double speed = 0;
    for (const auto& t : transfers_) {
        speed += t->Speed();
        uint64_t& seen = counted_[t->id];
        const uint64_t done = t->DoneBytes();
        if (done > seen) {
            (t->direction == Direction::Out ? sentTotal_ : recvTotal_) += done - seen;
            seen = done;
        }
    }
    speedNow_ = speed;
    if (now - lastSample_ >= 0.5) {
        lastSample_ = now;
        speedHist_.push_back((float)(speed / (1024.0 * 1024.0)));
        while (speedHist_.size() > 60) speedHist_.pop_front();
    }
}

// ---------------------------------------------------------------------------
// Layout

void Ui::Draw() {
    PullEngineEvents();
    UpdateStats();
    if (!test_.sendWhenReady.empty()) {
        for (const auto& [id, p] : service_->Peers())
            if (p.receiving) {
                selectedPeer_ = id;
                StartSend(p, {test_.sendWhenReady});
                test_.sendWhenReady.clear();
                break;
            }
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float sc = dpiScale_;
    const float gap = 18 * sc;
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(gap, gap));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    DrawTitleBar();

    // Files dropped on the window go to the selected device.
    if (!dropped_.empty()) {
        auto peers = service_->Peers();
        auto it = peers.find(selectedPeer_);
        if (it == peers.end()) SetStatus("Выберите устройство в списке, затем перетащите файлы ещё раз", true);
        else if (!it->second.receiving) SetStatus("На «" + it->second.name + "» выключен приём", true);
        else StartSend(it->second, std::move(dropped_));
        dropped_.clear();
    }
    if (closeRequested_) {
        closeRequested_ = false;
        if (ActiveCount() > 0) confirmExit_ = true;
        else quit_ = true;
    }

    const float em = ImGui::GetFontSize();
    theme::BeginCard("##side", ImVec2(15.5f * em, 0), false, theme::kPanel);
    DrawSidebar();
    theme::EndCard();
    ImGui::SameLine(0, gap);

    ImGui::BeginChild("##main", ImVec2(0, 0), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DrawMetrics();
    theme::BeginCard("##content", ImVec2(0, ImGui::GetContentRegionAvail().y));
    switch (page_) {
        case Page::Devices: DrawDevicesPage(); break;
        case Page::Transfers: DrawTransfersPage(); break;
        case Page::Settings: DrawSettingsPage(); break;
    }
    theme::EndCard();
    ImGui::EndChild();

    DrawPopups();
    ImGui::End();
}

void Ui::DrawSidebar() {
    const float sc = dpiScale_;
    const float em = ImGui::GetFontSize();
    const bool receiving = service_->Receiving();

    // Brand: logo + name + receiving status, like a chat header.
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float av = em * 3.0f;
        theme::Logo(dl, ImVec2(p.x + av * 0.5f, p.y + av * 0.5f), av * 0.5f, true);
        const float fsTitle = ImGui::GetStyle().FontSizeBase * 1.15f, fsSub = ImGui::GetStyle().FontSizeBase * 0.88f;
        ImGui::PushFont(theme::Bold(), fsTitle);
        const float hTitle = ImGui::GetTextLineHeight();
        ImGui::PopFont();
        ImGui::PushFont(nullptr, fsSub);
        const float hSub = ImGui::GetTextLineHeight();
        ImGui::PopFont();
        const float x = p.x + av + 12 * sc;
        const float y0 = p.y + (av - (hTitle + 2 * sc + hSub)) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(x, y0));
        theme::Title(kAppName, 1.15f);
        ImGui::SetCursorScreenPos(ImVec2(x, y0 + hTitle + 2 * sc));
        ImGui::PushFont(nullptr, fsSub);
        theme::StatusText(receiving ? theme::kGreen : theme::kTextDim, receiving ? "приём включён" : "приём выключен");
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, av));
    }
    ImGui::Dummy(ImVec2(0, 10 * sc));

    const size_t peers = service_->Peers().size();
    const int active = ActiveCount();
    char b1[16] = "", b2[16] = "";
    if (peers) snprintf(b1, sizeof(b1), "%zu", peers);
    if (active) snprintf(b2, sizeof(b2), "%d", active);
    if (theme::NavItem(theme::kIconDevices, "Устройства", b1, page_ == Page::Devices)) page_ = Page::Devices;
    if (theme::NavItem(theme::kIconTransfers, "Передачи", b2, page_ == Page::Transfers)) page_ = Page::Transfers;

    // Bottom block.
    const float itemH = ImGui::GetFrameHeight() * 1.5f + ImGui::GetStyle().ItemSpacing.y;
    const float y = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - itemH * 3;
    if (y > ImGui::GetCursorPosY()) ImGui::SetCursorPosY(y);
    if (theme::NavItem(theme::kIconFolderOpen, "Полученные файлы", "", false)) OpenInExplorer(service_->SaveDir());
    if (theme::NavItem(theme::kIconSettings, "Настройки", "", page_ == Page::Settings)) page_ = Page::Settings;
    if (theme::NavItem(theme::kIconPower, "Выход", "", false)) closeRequested_ = true;
}

bool Ui::MetricCard(const char* id, const char* icon, const ImVec4& color, const char* label, const std::string& value,
                    const ImVec4& valueColor, const std::string& sub, const ImVec2& size, const std::deque<float>* hist, bool* toggle) {
    const float sc = dpiScale_;
    const float base = ImGui::GetStyle().FontSizeBase;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    theme::BeginCard(id, size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    const float x0 = o.x + pad.x, x1 = o.x + size.x - pad.x;

    // Header row: icon in a tinted circle, label, optional switch, all centered on one line.
    const float ir = base * 0.95f;
    const float hy = o.y + pad.y + ir;  // header center line
    dl->AddCircleFilled(ImVec2(x0 + ir, hy), ir, ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, 0.16f)), 32);
    ImGui::PushFont(nullptr, base * 0.95f);
    theme::IconCentered(dl, x0 + ir, hy, icon, ImGui::GetColorU32(color));
    ImGui::PopFont();
    const float lfs = base * 0.92f;
    const ImVec2 ls = ImGui::GetFont()->CalcTextSizeA(lfs, FLT_MAX, 0, label);
    dl->AddText(ImGui::GetFont(), lfs, ImVec2(x0 + ir * 2 + 10 * sc, hy - ls.y * 0.5f), ImGui::GetColorU32(theme::kTextDim), label);
    bool flipped = false;
    if (toggle) {
        const float th = ImGui::GetFrameHeight() * 0.95f, tw = th * 1.85f;
        ImGui::SetCursorScreenPos(ImVec2(x1 - tw, hy - th * 0.5f));
        flipped = theme::Toggle("##toggle", toggle);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(*toggle ? "Выключить" : "Включить");
    }

    // Chart in the lower right part, under the text.
    const float vy = hy + ir + 12 * sc;  // value top
    if (hist) {
        float maxV = 0;
        for (float v : *hist) maxV = std::max(maxV, v);
        if (maxV > 0.001f)
            theme::Sparkline(dl, ImVec2(o.x + size.x * 0.45f, vy + 4 * sc), ImVec2(x1, o.y + size.y - pad.y), *hist, 60, maxV * 1.15f,
                             color);
    }

    // Value and caption, clipped to the card (long names, many addresses).
    dl->PushClipRect(ImVec2(x0, o.y), ImVec2(x1, o.y + size.y), true);
    ImFont* bold = theme::Bold() ? theme::Bold() : ImGui::GetFont();
    const float vfs = base * 1.55f;
    dl->AddText(bold, vfs, ImVec2(x0, vy), ImGui::GetColorU32(valueColor), value.c_str());
    const float sfs = base * 0.85f;
    const float sy = vy + vfs * 1.25f;
    dl->AddText(ImGui::GetFont(), sfs, ImVec2(x0, sy), ImGui::GetColorU32(theme::kTextDim), sub.c_str());
    dl->PopClipRect();
    if (!sub.empty() && ImGui::IsMouseHoveringRect(ImVec2(x0, sy), ImVec2(x1, sy + sfs * 1.3f)) &&
        ImGui::GetFont()->CalcTextSizeA(sfs, FLT_MAX, 0, sub.c_str()).x > x1 - x0)
        ImGui::SetTooltip("%s", sub.c_str());

    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(size);
    theme::EndCard();
    return flipped;
}

void Ui::DrawMetrics() {
    const float sc = dpiScale_;
    const float gap = 18 * sc;
    const int n = 4;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float avail = ImGui::GetContentRegionAvail().x;
    const float w = std::floor((avail - gap * (n - 1)) / n);
    // Height from the content of MetricCard: padding, header row, value, caption.
    const float base = ImGui::GetStyle().FontSizeBase;
    const float h = std::round(14 * sc * 2 + 4 * sc + base * 1.9f + 12 * sc + base * 1.55f * 1.25f + base * 0.85f * 1.35f);
    // Every card is placed explicitly: equal widths, the last one takes the rounding remainder.
    auto at = [&](int i) {
        ImGui::SetCursorScreenPos(ImVec2(origin.x + i * (w + gap), origin.y));
        return ImVec2(i == n - 1 ? avail - (n - 1) * (w + gap) : w, h);
    };

    const std::string& ips = LocalIps();
    MetricCard("##m_me", theme::kIconDevices, theme::kAccent, "Это устройство", service_->Name(), theme::kText,
               ips.empty() ? "нет сети" : ips, at(0));

    bool on = service_->Receiving();
    if (MetricCard("##m_recv", theme::kIconDownload, theme::kGreen, "Приём", on ? "Включён" : "Выключен",
                   on ? theme::kGreen : theme::kTextDim, on ? "вас видят как готового к приёму" : "новые передачи отклоняются", at(1),
                   nullptr, &on))
        SetReceiving(on);

    const int active = ActiveCount();
    MetricCard("##m_speed", theme::kIconSpeed, theme::kPurple, "Скорость", FormatRate(speedNow_), theme::kText,
               active ? "активных передач: " + std::to_string(active) : "нет активных передач", at(2), &speedHist_);

    MetricCard("##m_total", theme::kIconHistory, theme::kTeal, "За сессию", FormatBytes((double)(sentTotal_ + recvTotal_)), theme::kText,
               "↑ " + FormatBytes((double)sentTotal_) + "   ↓ " + FormatBytes((double)recvTotal_), at(3));

    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + h + gap));
}

const std::string& Ui::LocalIps() {
    if (NowSeconds() - ipsAt_ > 5) {  // adapters change rarely; do not ask Windows every frame
        ipsAt_ = NowSeconds();
        ips_.clear();
        for (const LocalAddress& a : LocalAddresses()) ips_ += (ips_.empty() ? "" : ", ") + a.ip;
    }
    return ips_;
}

bool Ui::DrawContentHeader(const char* title, const std::string& subtitle, const char* action) {
    const float sc = dpiScale_;
    ImGui::BeginGroup();
    theme::Title(title, 1.3f);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.9f);
    ImGui::TextDisabled("%s", subtitle.c_str());
    ImGui::PopFont();
    ImGui::EndGroup();
    const float mid = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
    const ImVec2 back = ImGui::GetCursorScreenPos();
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;

    bool clicked = false;
    if (action) {  // pill button on the right
        const float bw = ImGui::CalcTextSize(action).x + 28 * sc;
        right -= bw;
        ImGui::SetCursorScreenPos(ImVec2(right, mid - ImGui::GetFrameHeight() * 0.5f));
        clicked = theme::PillButton(action);
        right -= 16 * sc;
    }
    if (!status_.empty() && NowSeconds() < statusUntil_) {  // status message to the left of it
        const float tw = ImGui::CalcTextSize(status_.c_str()).x;
        ImGui::SetCursorScreenPos(ImVec2(right - tw, mid - ImGui::GetTextLineHeight() * 0.5f));
        ImGui::TextColored(statusError_ ? theme::kRed : theme::kGreen, "%s", status_.c_str());
    }
    ImGui::SetCursorScreenPos(back);
    ImGui::Dummy(ImVec2(0, 6 * sc));
    return clicked;
}

}  // namespace et
