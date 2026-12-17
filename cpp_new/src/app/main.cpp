// EasyTransfer: file transfer in the local network.
// One instance per user: a second launch brings the running window to front.
#include <windows.h>
#include <objbase.h>

#include "core/config.h"
#include "core/errors.h"
#include "core/settings_store.h"
#include "core/util.h"
#include "imgui_impl_win32.h"
#include "net/socket.h"
#include "transfer/service.h"
#include "ui/ui.h"

using namespace et;

namespace {

// Debug builds: "--name=value" switches for checks without clicking.
std::wstring Arg(const wchar_t* name) {
#ifndef NDEBUG
    const std::wstring key = std::wstring(L"--") + name + L"=";
    if (const wchar_t* p = wcsstr(GetCommandLineW(), key.c_str())) {
        std::wstring v = p + key.size();
        if (!v.empty() && v[0] == L'"') return v.substr(1, v.find(L'"', 1) - 1);
        return v.substr(0, v.find(L' '));
    }
#else
    (void)name;
#endif
    return {};
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    const std::wstring testPort = Arg(L"test-port");

    HANDLE single = testPort.empty() ? CreateMutexW(nullptr, TRUE, L"Local\\EasyTransfer.SingleInstance") : nullptr;
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"EasyTransferWindow", nullptr)) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    NetInit net;
    Settings settings = LoadSettings();
    UiTestHooks hooks;
    if (!testPort.empty()) {  // a second copy for tests: own port and name, settings not saved
        settings.transferPort = (uint16_t)_wtoi(testPort.c_str());
        settings.receiving = !Arg(L"test-receive").empty();
    }
    if (auto n = Arg(L"test-name"); !n.empty()) settings.deviceName = ToUtf8(n);
    if (auto d = Arg(L"test-dir"); !d.empty()) settings.saveDir = d;
    if (auto p = Arg(L"test-page"); !p.empty()) hooks.page = p == L"transfers" ? 1 : p == L"settings" ? 2 : 0;
    if (auto s = Arg(L"test-send"); !s.empty()) hooks.sendWhenReady = s;
    if (auto a = Arg(L"test-autoaccept"); !a.empty()) hooks.autoAcceptAfter = _wtof(a.c_str());
    Ui ui(settings);
    TransferService service(settings, TransferService::Callbacks{
                                          [&ui](const std::string& sender, const Plan& plan) { return ui.Ask(sender, plan); },
                                          [&ui](std::shared_ptr<Transfer> t) { ui.OnNewTransfer(std::move(t)); },
                                          [&ui] { ui.Notify(); },
                                      });
    try {
        service.Start();
    } catch (const NetError& e) {
        const std::wstring msg = L"Не удалось открыть сетевой порт " + std::to_wstring(settings.transferPort) +
                                 L".\nВозможно, EasyTransfer уже запущена другим пользователем.\n\n" + FromUtf8(e.what());
        MessageBoxW(nullptr, msg.c_str(), kAppNameW, MB_ICONERROR);
        return 1;
    }
    ui.Attach(&service);
    ui.SetTestHooks(hooks);
    if (auto d = Arg(L"test-chunk-delay"); !d.empty()) service.SetChunkDelay(_wtof(d.c_str()));
    if (!ui.Open()) {
        MessageBoxW(nullptr, L"Не удалось инициализировать Direct3D 11.", kAppNameW, MB_ICONERROR);
        return 1;
    }

    // Render only when the UI wants a frame; otherwise sleep until input, an engine event
    // (WM_APP_WAKE) or the next periodic refresh.
    MSG msg;
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running || ui.QuitRequested()) break;
        if (ui.WantsFrame()) ui.Frame();
        else MsgWaitForMultipleObjectsEx(0, nullptr, ui.IdleTimeoutMs(), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    ui.Shutdown();   // pending "accept?" questions are answered "no"
    service.Stop();  // unfinished transfers are cancelled (the user confirmed)
    if (testPort.empty()) SaveSettings(settings);
    if (single) ReleaseMutex(single);
    return 0;
}
