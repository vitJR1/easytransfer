// Win32 window with a custom frame, Direct3D 11, fonts and the title bar (as in minitasks).
#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <dwmapi.h>

#include <algorithm>
#include <cfloat>

#include "../../assets/resource.h"
#include "core/util.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "ui/shell.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace et {

constexpr wchar_t kUiClass[] = L"EasyTransferWindow";
constexpr UINT WM_APP_WAKE = WM_APP + 1;
constexpr double kActiveAfterInputSec = 0.6;

Ui::Ui(Settings& settings) : settings_(settings) {}

Ui::~Ui() {
    if (!hwnd_) return;
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    DestroyDevice();
    DestroyWindow(hwnd_);
    if (iconBig_) DestroyIcon(iconBig_);
    if (iconSmall_) DestroyIcon(iconSmall_);
}

bool Ui::Open() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProcThunk;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kUiClass;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    RegisterClassExW(&wc);

    // Centered on the monitor under the cursor.
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    dpiScale_ = ImGui_ImplWin32_GetDpiScaleForMonitor(mon);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT wa = mi.rcWork;
    const int ww = wa.right - wa.left, wh = wa.bottom - wa.top;
    const int w = std::min((int)(1200 * dpiScale_), ww * 92 / 100);
    const int h = std::min((int)(780 * dpiScale_), wh * 92 / 100);

    HWND hwnd = CreateWindowExW(0, kUiClass, kAppNameW, WS_OVERLAPPEDWINDOW, wa.left + (ww - w) / 2, wa.top + (wh - h) / 2, w, h,
                                nullptr, nullptr, inst, this);
    if (!hwnd) return false;
    hwnd_ = hwnd;
    // Custom frame: no Windows title bar (WM_NCCALCSIZE), but keep the DWM shadow,
    // rounded corners (Windows 11), snapping and resizing.
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    const int round = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    const MARGINS m = {0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd, &m);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!CreateDevice()) {
        DestroyDevice();
        DestroyWindow(hwnd);
        hwnd_ = nullptr;
        return false;
    }
    iconBig_ = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    iconSmall_ =
        (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)iconBig_);
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)iconSmall_);
    DragAcceptFiles(hwnd, TRUE);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    theme::Apply(dpiScale_);
    LoadFonts();
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(device_, context_);

    lastInput_ = NowSeconds();
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    return true;
}

void Ui::Notify() {
    dirty_ = true;
    if (HWND h = hwnd_) PostMessageW(h, WM_APP_WAKE, 0, 0);
}

bool Ui::WantsFrame() const {
    if (!hwnd_ || IsIconic(hwnd_)) return false;
    const double now = NowSeconds();
    if (dirty_ || framesPending_ > 0 || now - lastInput_ < kActiveAfterInputSec) return true;
    if (ActiveCount() > 0 && now - lastFrame_ >= 1.0 / 15) return true;  // progress
    return now - lastFrame_ >= 1.0;  // device list, countdowns
}

DWORD Ui::IdleTimeoutMs() const {
    const double period = ActiveCount() > 0 ? 1.0 / 15 : 1.0;
    const double left = lastFrame_ + period - NowSeconds();
    return (DWORD)std::clamp(left * 1000.0, 1.0, 1000.0);
}

void Ui::Frame() {
    if (!hwnd_) return;
    lastFrame_ = NowSeconds();
    if (occluded_) {
        if (swapChain_->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            dirty_ = false;
            framesPending_ = 0;
            return;
        }
        occluded_ = false;
    }
    if (pendingDpiScale_ > 0) {
        dpiScale_ = pendingDpiScale_;
        theme::Apply(dpiScale_);
        pendingDpiScale_ = 0;
    }
    if (resizeW_ && resizeH_) {
        DestroyRenderTarget();
        swapChain_->ResizeBuffers(0, resizeW_, resizeH_, DXGI_FORMAT_UNKNOWN, 0);
        resizeW_ = resizeH_ = 0;
        CreateRenderTarget();
    }
    dirty_ = false;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    Draw();
    ImGui::Render();

    const float clear[4] = {theme::kBg.x, theme::kBg.y, theme::kBg.z, 1.0f};
    context_->OMSetRenderTargets(1, &rtv_, nullptr);
    context_->ClearRenderTargetView(rtv_, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    occluded_ = swapChain_->Present(1, 0) == DXGI_STATUS_OCCLUDED;
    if (framesPending_ > 0) --framesPending_;
}

LRESULT CALLBACK Ui::WndProcThunk(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    Ui* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<Ui*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = reinterpret_cast<Ui*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    return self ? self->WndProc(h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT Ui::WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_SIZE ||
        msg == WM_ACTIVATE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_MOUSELEAVE || msg == WM_DPICHANGED)
        lastInput_ = NowSeconds();
    if (msg == WM_APP_WAKE) {
        dirty_ = true;
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(h, msg, wp, lp)) return 1;

    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                resizeW_ = LOWORD(lp);
                resizeH_ = HIWORD(lp);
            }
            return 0;
        case WM_NCCALCSIZE:
            if (wp) {
                // The whole window is client area. Maximized windows sit partly off-screen
                // by the frame size: pull the client back in.
                if (IsZoomed(h)) {
                    auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                    const UINT dpi = GetDpiForWindow(h);
                    const int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    const int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    p->rgrc[0].left += fx;
                    p->rgrc[0].right -= fx;
                    p->rgrc[0].top += fy;
                    p->rgrc[0].bottom -= fy;
                }
                return 0;
            }
            break;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(h, &pt);
            RECT rc;
            GetClientRect(h, &rc);
            if (!IsZoomed(h)) {
                const int b = (int)(6 * dpiScale_);
                const bool l = pt.x < b, r = pt.x >= rc.right - b, t = pt.y < b, d = pt.y >= rc.bottom - b;
                if (t && l) return HTTOPLEFT;
                if (t && r) return HTTOPRIGHT;
                if (d && l) return HTBOTTOMLEFT;
                if (d && r) return HTBOTTOMRIGHT;
                if (l) return HTLEFT;
                if (r) return HTRIGHT;
                if (t) return HTTOP;
                if (d) return HTBOTTOM;
            }
            if (pt.y < titleBarH_ && pt.x < captionRight_) return HTCAPTION;  // drag, snap, double-click
            return HTCLIENT;
        }
        case WM_NCACTIVATE:
            return DefWindowProcW(h, msg, wp, -1);  // do not paint the old frame
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {(LONG)(860 * dpiScale_), (LONG)(560 * dpiScale_)};
            return 0;
        case WM_DPICHANGED: {
            pendingDpiScale_ = HIWORD(wp) / 96.0f;
            const RECT* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_DROPFILES:
            dropped_ = DroppedPaths((HDROP)wp);
            dirty_ = true;
            return 0;
        case WM_PAINT:
            ValidateRect(h, nullptr);
            dirty_ = true;
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            closeRequested_ = true;  // Draw() asks about unfinished transfers
            dirty_ = true;
            return 0;
        case WM_SYSCOMMAND:
            if ((wp & 0xfff0) == SC_KEYMENU) return 0;
            break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

bool Ui::CreateDevice() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                               &swapChain_, &device_, &got, &context_);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &swapChain_,
                                           &device_, &got, &context_);
    if (FAILED(hr)) return false;
    CreateRenderTarget();
    return true;
}

void Ui::DestroyDevice() {
    DestroyRenderTarget();
    if (swapChain_) swapChain_->Release();
    if (context_) context_->Release();
    if (device_) device_->Release();
    swapChain_ = nullptr;
    context_ = nullptr;
    device_ = nullptr;
}

void Ui::CreateRenderTarget() {
    ID3D11Texture2D* back = nullptr;
    swapChain_->GetBuffer(0, IID_PPV_ARGS(&back));
    if (back) {
        device_->CreateRenderTargetView(back, nullptr, &rtv_);
        back->Release();
    }
}

void Ui::DestroyRenderTarget() {
    if (rtv_) rtv_->Release();
    rtv_ = nullptr;
}

void Ui::LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    wchar_t winDir[MAX_PATH];
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::wstring dir = std::wstring(winDir) + L"\\Fonts\\";
    auto add = [&](const wchar_t* file, bool merge) -> ImFont* {
        const std::wstring path = dir + file;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
        ImFontConfig cfg;
        cfg.MergeMode = merge;
        return io.Fonts->AddFontFromFileTTF(ToUtf8(path).c_str(), 0.0f, &cfg);
    };
    // Icons (Segoe Fluent Icons on Windows 11, MDL2 Assets on 10) and symbols (↑ ↓ →)
    // are merged into the last added font.
    auto addIcons = [&] {
        if (!add(L"SegoeIcons.ttf", true)) add(L"segmdl2.ttf", true);
        add(L"seguisym.ttf", true);
    };
    ImFont* main = nullptr;
    for (const wchar_t* f : {L"segoeui.ttf", L"arial.ttf", L"tahoma.ttf"})
        if ((main = add(f, false)) != nullptr) break;
    if (!main) {
        io.Fonts->AddFontDefault();
        theme::SetBoldFont(nullptr);
        return;
    }
    addIcons();
    ImFont* bold = add(L"seguisb.ttf", false);
    if (!bold) bold = add(L"segoeuib.ttf", false);
    if (bold) addIcons();
    theme::SetBoldFont(bold ? bold : main);
    theme::SetMonoFont(add(L"consola.ttf", false));
}

// Our own title bar: logo and name on the left (drag area), window buttons on the right.
void Ui::DrawTitleBar() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float sc = dpiScale_;
    const float h = 40 * sc, bw = 46 * sc;
    const ImVec2 o = vp->Pos;
    titleBarH_ = h;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = o.y + h * 0.5f;

    theme::Logo(dl, ImVec2(o.x + 25 * sc, cy), 11 * sc, false);
    ImFont* bold = theme::Bold() ? theme::Bold() : ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const ImVec2 ts = bold->CalcTextSizeA(fs, FLT_MAX, 0, kAppName);
    dl->AddText(bold, fs, ImVec2(o.x + 44 * sc, cy - ts.y * 0.5f), ImGui::GetColorU32(theme::kText), kAppName);

    const bool maximized = IsZoomed(hwnd_) != 0;
    const char* icons[3] = {theme::kIconChromeMinimize, maximized ? theme::kIconChromeRestore : theme::kIconChromeMaximize,
                            theme::kIconChromeClose};
    const char* tips[3] = {"Свернуть", maximized ? "Восстановить" : "Развернуть", "Закрыть"};
    float x = o.x + vp->Size.x - bw * 3;
    captionRight_ = x - o.x;
    for (int i = 0; i < 3; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(x, o.y));
        ImGui::PushID(i);
        const bool pressed = ImGui::InvisibleButton("##winbtn", ImVec2(bw, h));
        const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        ImGui::PopID();
        if (hovered) {
            const ImU32 bg = i == 2 ? IM_COL32(232, 17, 35, held ? 190 : 255) : ImGui::GetColorU32(theme::kHover);
            dl->AddRectFilled(ImVec2(x, o.y), ImVec2(x + bw, o.y + h), bg);
            ImGui::SetTooltip("%s", tips[i]);
        }
        const float ifs = fs * 0.72f;
        const ImVec2 is = ImGui::GetFont()->CalcTextSizeA(ifs, FLT_MAX, 0, icons[i]);
        dl->AddText(ImGui::GetFont(), ifs, ImVec2(x + (bw - is.x) * 0.5f, cy - is.y * 0.5f),
                    (hovered && i == 2) ? IM_COL32_WHITE : ImGui::GetColorU32(theme::kText), icons[i]);
        if (pressed) {
            if (i == 0) ShowWindow(hwnd_, SW_MINIMIZE);
            else if (i == 1) ShowWindow(hwnd_, maximized ? SW_RESTORE : SW_MAXIMIZE);
            else closeRequested_ = true;
        }
        x += bw;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x + 18 * sc, o.y + h));
}

}  // namespace et
