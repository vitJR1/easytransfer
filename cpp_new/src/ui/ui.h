#pragma once
// The ImGui window (Win32 + Direct3D 11), styled like minitasks.
// Rendering is on demand: on input, on engine events, and ~15 fps while transfers run.
#include <windows.h>

#include <atomic>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/config.h"
#include "transfer/paths.h"
#include "transfer/service.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;
struct ImVec2;
struct ImVec4;

namespace et {

// Debug-only automation for checks without clicking (see main.cpp: --test-*).
struct UiTestHooks {
    int page = -1;                        // 0 devices, 1 transfers, 2 settings
    std::filesystem::path sendWhenReady;  // send to the first receiving device once it appears
    double autoAcceptAfter = -1;          // answer "accept" after N seconds
};

class Ui {
public:
    explicit Ui(Settings& settings);
    ~Ui();

    // Engine callbacks (any thread).
    bool Ask(const std::string& sender, const Plan& plan);
    void OnNewTransfer(std::shared_ptr<Transfer> t);
    void Notify();  // something changed: wake the UI thread

    void Attach(TransferService* service) { service_ = service; }
    void SetTestHooks(UiTestHooks h);
    bool Open();  // creates the window; false if Direct3D is unavailable
    void Shutdown();  // answers pending requests "no"; call before stopping the service

    bool QuitRequested() const { return quit_; }
    bool WantsFrame() const;
    DWORD IdleTimeoutMs() const;  // for MsgWaitForMultipleObjects
    void Frame();

private:
    enum class Page { Devices, Transfers, Settings };
    struct Request {  // an incoming transfer waiting for the user's answer
        std::string sender;
        Plan plan;
        double deadline = 0;
        std::promise<bool> answer;
        bool answered = false;
    };

    // ui_window.cpp: Win32 / D3D11 / fonts / title bar
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
    bool CreateDevice();
    void DestroyDevice();
    void CreateRenderTarget();
    void DestroyRenderTarget();
    void LoadFonts();
    void DrawTitleBar();

    // ui.cpp: layout
    void Draw();
    void DrawSidebar();
    void DrawMetrics();
    // One card of the top row; the cursor is placed at the card's top-left. With `toggle`, a switch sits
    // on the header row (returns true when it was flipped); with `hist`, a chart fills the right half.
    bool MetricCard(const char* id, const char* icon, const ImVec4& color, const char* label, const std::string& value,
                    const ImVec4& valueColor, const std::string& sub, const ImVec2& size, const std::deque<float>* hist = nullptr,
                    bool* toggle = nullptr);
    // Title + subtitle; an optional pill button on the right (returns true when clicked).
    bool DrawContentHeader(const char* title, const std::string& subtitle, const char* action = nullptr);
    const std::string& LocalIps();
    void SetStatus(std::string text, bool error = false);
    void PullEngineEvents();
    void UpdateStats();
    void StartSend(const Peer& peer, std::vector<std::filesystem::path> paths);
    void SetReceiving(bool on);
    int ActiveCount() const;

    // Pages and popups
    void DrawDevicesPage();     // page_devices.cpp
    void DrawTransfersPage();   // page_transfers.cpp
    void DrawTransferRow(const std::shared_ptr<Transfer>& t);
    void DrawSettingsPage();    // page_settings.cpp
    void DrawPopups();          // popups.cpp
    void DrawIncomingPopup();
    void DrawConfirmPopups();

    Settings& settings_;
    TransferService* service_ = nullptr;

    // Window
    std::atomic<HWND> hwnd_{nullptr};
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGISwapChain* swapChain_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    HICON iconBig_ = nullptr, iconSmall_ = nullptr;
    float dpiScale_ = 1.0f, pendingDpiScale_ = 0;
    UINT resizeW_ = 0, resizeH_ = 0;
    float titleBarH_ = 0, captionRight_ = 0;
    bool occluded_ = false;
    std::atomic<bool> dirty_{true};
    int framesPending_ = 3;
    double lastInput_ = 0, lastFrame_ = 0;
    bool quit_ = false, closeRequested_ = false;

    // State
    Page page_ = Page::Devices;
    std::string selectedPeer_;
    std::vector<std::filesystem::path> dropped_;
    std::vector<std::shared_ptr<Transfer>> transfers_;  // newest first
    std::shared_ptr<Transfer> confirmCancel_;
    bool confirmExit_ = false;
    std::string status_;
    bool statusError_ = false;
    double statusUntil_ = 0;

    // Statistics for the metric cards
    std::deque<float> speedHist_;  // MB/s, one sample every 0.5 s
    double lastSample_ = 0, speedNow_ = 0;
    uint64_t sentTotal_ = 0, recvTotal_ = 0;
    std::map<std::string, uint64_t> counted_;
    std::string ips_;
    double ipsAt_ = -100;  // transfer id -> bytes already added to the totals

    // Engine -> UI
    std::mutex mu_;
    std::vector<std::shared_ptr<Transfer>> newTransfers_;
    std::deque<std::shared_ptr<Request>> requests_;
    bool shuttingDown_ = false;
    UiTestHooks test_;
};

}  // namespace et
