// LATCH — Direct2D / DirectWrite / WIC rendering engine + true DWM VSync monitor-Hz animation loop.
#include "d2d_renderer.h"
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace lch { namespace ui {

namespace {
float QueryWindowDpi(HWND hwnd) {
    if (hwnd) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            using Fn = UINT(WINAPI*)(HWND);
            auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
            if (fn) {
                UINT d = fn(hwnd);
                if (d >= 48) return (float)d;
            }
        }
    }
    HDC hdc = GetDC(nullptr);
    float d = hdc ? (float)GetDeviceCaps(hdc, LOGPIXELSX) : 96.0f;
    if (hdc) ReleaseDC(nullptr, hdc);
    return d;
}
}

float QueryMonitorRefreshHz(HWND hwnd) {
    float hz = 0.0f;
    HMONITOR mon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
                        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (mon) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30) {
                hz = (float)dm.dmDisplayFrequency;
            }
        }
    }
    if (hz < 30.0f) {
        DWM_TIMING_INFO ti{};
        ti.cbSize = sizeof(ti);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &ti)) && ti.rateRefresh.uiDenominator > 0) {
            float dwmHz = (float)ti.rateRefresh.uiNumerator / (float)ti.rateRefresh.uiDenominator;
            if (dwmHz >= 30.0f && dwmHz <= 480.0f) hz = dwmHz;
        }
    }
    if (!std::isfinite(hz) || hz < 30.0f) return 60.0f;
    return std::min(360.0f, hz);
}

Engine& Engine::Get() {
    static Engine inst;
    return inst;
}

void Engine::EnablePerMonitorDpi() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using Fn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
    }
    SetProcessDPIAware();
}

bool Engine::Init() {
    if (d2d_ && dw_ && wic_) return true;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) comOwned_ = true;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dw_))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic_)))) {
        Shutdown();
        return false;
    }
    return true;
}

void Engine::RegisterAnimatedWindow(FramelessWindow* w) {
    if (!w) return;
    if (std::find(animWindows_.begin(), animWindows_.end(), w) == animWindows_.end()) {
        animWindows_.push_back(w);
    }
}

void Engine::UnregisterAnimatedWindow(FramelessWindow* w) {
    animWindows_.erase(std::remove(animWindows_.begin(), animWindows_.end(), w), animWindows_.end());
}

void Engine::TickAnimatedWindows() {
    auto snapshot = animWindows_;
    for (FramelessWindow* w : snapshot) {
        if (std::find(animWindows_.begin(), animWindows_.end(), w) == animWindows_.end()) continue;
        if (!w->StepAnimationFrame()) UnregisterAnimatedWindow(w);
    }
}

void Engine::RunMessageLoop() {
    MSG msg{};
    for (;;) {
        if (!HasAnimatedWindows()) {
            BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!HasAnimatedWindows()) continue;
            if (FAILED(DwmFlush())) Sleep(8);
            TickAnimatedWindows();
        }
    }
}

void Engine::Shutdown() {
    animWindows_.clear();
    for (auto& kv : formats_) if (kv.second) kv.second->Release();
    formats_.clear();
    if (wic_) { wic_->Release(); wic_ = nullptr; }
    if (dw_) { dw_->Release(); dw_ = nullptr; }
    if (d2d_) { d2d_->Release(); d2d_ = nullptr; }
    if (comOwned_) { CoUninitialize(); comOwned_ = false; }
}

IDWriteTextFormat* Engine::TextFormat(float size, Weight w, Align ha, VAlign va, bool mono, bool wrap) {
    if (!dw_) return nullptr;
    uint32_t sz10 = (uint32_t)(std::max(6.0f, size) * 10.0f + 0.5f);
    uint64_t key = ((uint64_t)sz10 << 24) | ((uint64_t)(int)w << 10) | ((uint64_t)(int)ha << 6) |
                   ((uint64_t)(int)va << 3) | ((uint64_t)mono << 1) | (uint64_t)wrap;
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;

    const wchar_t* family = mono ? L"Cascadia Mono" : L"Segoe UI Variable Text";
    IDWriteFontCollection* sys = nullptr;
    UINT32 idx = 0; BOOL exists = FALSE;
    if (SUCCEEDED(dw_->GetSystemFontCollection(&sys, FALSE)) && sys) {
        sys->FindFamilyName(family, &idx, &exists);
        if (!exists) family = mono ? L"Consolas" : L"Segoe UI";
        sys->Release();
    } else {
        family = mono ? L"Consolas" : L"Segoe UI";
    }

    IDWriteTextFormat* fmt = nullptr;
    if (FAILED(dw_->CreateTextFormat(family, nullptr, static_cast<DWRITE_FONT_WEIGHT>(w),
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     size, L"", &fmt)) || !fmt) return nullptr;
    fmt->SetTextAlignment(ha == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                        : ha == Align::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                             : DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->SetParagraphAlignment(va == VAlign::Center ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                             : va == VAlign::Bottom ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                                    : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    formats_[key] = fmt;
    return fmt;
}

float Engine::MeasureTextWidth(const std::wstring& text, float size, Weight w, bool mono) {
    if (text.empty() || !dw_) return 0.0f;
    IDWriteTextFormat* fmt = TextFormat(size, w, Align::Left, VAlign::Top, mono, false);
    if (!fmt) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw_->CreateTextLayout(text.c_str(), (UINT32)text.size(), fmt, 10000.0f, 1000.0f, &layout)) || !layout)
        return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.widthIncludingTrailingWhitespace;
}

bool Image::LoadFromHIcon(HICON hicon) {
    Reset();
    if (!hicon) return false;
    IWICImagingFactory* wic = Engine::Get().WIC();
    if (!wic) return false;
    IWICBitmap* bmp = nullptr;
    if (FAILED(wic->CreateBitmapFromHICON(hicon, &bmp)) || !bmp) return false;
    UINT w = 0, h = 0;
    bmp->GetSize(&w, &h);
    IWICFormatConverter* conv = nullptr;
    bool ok = SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv &&
              SUCCEEDED(conv->Initialize(bmp, GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut));
    bmp->Release();
    if (!ok) { if (conv) conv->Release(); return false; }
    wic_ = conv;
    w_ = (int)w;
    h_ = (int)h;
    return true;
}

ID2D1Bitmap* Image::Bitmap(ID2D1RenderTarget* rt) {
    if (!rt || !wic_) return nullptr;
    if (!bmp_) rt->CreateBitmapFromWicBitmap(wic_, nullptr, &bmp_);
    return bmp_;
}

Graphics::Graphics(ID2D1RenderTarget* rt) : rt_(rt) {
    if (rt_) rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_);
}

Graphics::~Graphics() {
    while (!layerStack_.empty()) PopLayer();
    if (brush_) brush_->Release();
}

ID2D1SolidColorBrush* Graphics::Solid(Color c) {
    if (brush_) brush_->SetColor(c.ToD2D());
    return brush_;
}

void Graphics::Clear(Color c) { if (rt_) rt_->Clear(c.ToD2D()); }

void Graphics::FillRect(Rect r, Color c) {
    if (rt_ && brush_ && r.w > 0 && r.h > 0) rt_->FillRectangle(r.ToD2D(), Solid(c));
}

void Graphics::DrawRect(Rect r, Color c, float stroke) {
    if (!rt_ || !brush_ || r.w <= 0 || r.h <= 0) return;
    Rect half = r.Inset(stroke * 0.5f);
    rt_->DrawRectangle(half.ToD2D(), Solid(c), stroke);
}

void Graphics::FillRoundRect(Rect r, float radius, Color c) {
    if (rt_ && brush_ && r.w > 0 && r.h > 0)
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r.ToD2D(), radius, radius), Solid(c));
}

void Graphics::DrawRoundRect(Rect r, float radius, Color c, float stroke) {
    if (!rt_ || !brush_ || r.w <= 0 || r.h <= 0) return;
    Rect half = r.Inset(stroke * 0.5f);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(half.ToD2D(), radius, radius), Solid(c), stroke);
}

void Graphics::FillLinearGradient(Rect r, float radius, Color topColor, Color bottomColor, bool horizontal) {
    if (!rt_ || r.w <= 0 || r.h <= 0) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, topColor.ToD2D()}, {1.0f, bottomColor.ToD2D()}};
    ID2D1GradientStopCollection* col = nullptr;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, &col)) || !col) return;
    D2D1_POINT_2F p0 = D2D1::Point2F(r.x, r.y);
    D2D1_POINT_2F p1 = horizontal ? D2D1::Point2F(r.Right(), r.y) : D2D1::Point2F(r.x, r.Bottom());
    ID2D1LinearGradientBrush* gb = nullptr;
    if (SUCCEEDED(rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), col, &gb)) && gb) {
        if (radius > 0.0f) rt_->FillRoundedRectangle(D2D1::RoundedRect(r.ToD2D(), radius, radius), gb);
        else rt_->FillRectangle(r.ToD2D(), gb);
        gb->Release();
    }
    col->Release();
}

void Graphics::FillCircle(float cx, float cy, float radius, Color c) {
    if (rt_ && brush_ && radius > 0) rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), Solid(c));
}

void Graphics::DrawCircle(float cx, float cy, float radius, Color c, float stroke) {
    if (rt_ && brush_ && radius > 0) rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), Solid(c), stroke);
}

void Graphics::DrawLine(float x1, float y1, float x2, float y2, Color c, float stroke) {
    if (rt_ && brush_) rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), Solid(c), stroke);
}

void Graphics::DrawPolyline(const D2D1_POINT_2F* pts, size_t count, Color c, float stroke) {
    if (!rt_ || !brush_ || !pts || count < 2) return;
    auto* b = Solid(c);
    for (size_t i = 0; i + 1 < count; ++i) rt_->DrawLine(pts[i], pts[i + 1], b, stroke);
}

void Graphics::DrawText(const std::wstring& text, Rect r, Color c, float size,
                        Weight w, Align ha, VAlign va, bool mono, bool wrap, bool ellipsis) {
    if (!rt_ || !brush_ || text.empty() || r.w <= 1 || r.h <= 1) return;
    IDWriteFactory* dw = Engine::Get().DW();
    IDWriteTextFormat* fmt = Engine::Get().TextFormat(size, w, ha, va, mono, wrap);
    if (!dw || !fmt) return;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(text.c_str(), (UINT32)text.size(), fmt, r.w, r.h, &layout)) || !layout) return;
    if (ellipsis && !wrap) {
        IDWriteInlineObject* trimSign = nullptr;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &trimSign)) && trimSign) {
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            layout->SetTrimming(&trim, trimSign);
            trimSign->Release();
        }
    }
    rt_->DrawTextLayout(D2D1::Point2F(r.x, r.y), layout, Solid(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    layout->Release();
}

void Graphics::DrawImage(Image& img, Rect dst, float opacity) {
    if (!rt_ || !img.Valid() || dst.w <= 0 || dst.h <= 0) return;
    ID2D1Bitmap* b = img.Bitmap(rt_);
    if (b) rt_->DrawBitmap(b, dst.ToD2D(), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Graphics::PushClip(Rect r) { if (rt_) rt_->PushAxisAlignedClip(r.ToD2D(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
void Graphics::PopClip() { if (rt_) rt_->PopAxisAlignedClip(); }

void Graphics::PushLayer(Rect r, float opacity) {
    if (!rt_) return;
    ID2D1Layer* layer = nullptr;
    if (FAILED(rt_->CreateLayer(&layer)) || !layer) return;
    D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
        r.ToD2D(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(), opacity, nullptr,
        opacity >= 0.999f ? D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE : D2D1_LAYER_OPTIONS_NONE);
    aaStack_.push_back(rt_->GetTextAntialiasMode());
    if (opacity < 0.999f) rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->PushLayer(&lp, layer);
    layerStack_.push_back(layer);
}

void Graphics::PopLayer() {
    if (!rt_ || layerStack_.empty()) return;
    rt_->PopLayer();
    layerStack_.back()->Release();
    layerStack_.pop_back();
    if (!aaStack_.empty()) {
        rt_->SetTextAntialiasMode(aaStack_.back());
        aaStack_.pop_back();
    }
}

bool Graphics::RenderToPng(const std::wstring& path, int widthPx, int heightPx,
                           const std::function<void(Graphics&, float, float)>& drawFn) {
    if (!Engine::Get().Init()) return false;
    IWICImagingFactory* wic = Engine::Get().WIC();
    ID2D1Factory* d2d = Engine::Get().D2D();
    if (!wic || !d2d || widthPx <= 0 || heightPx <= 0) return false;

    IWICBitmap* wicBmp = nullptr;
    if (FAILED(wic->CreateBitmap((UINT)widthPx, (UINT)heightPx, GUID_WICPixelFormat32bppPBGRA,
                                 WICBitmapCacheOnDemand, &wicBmp)) || !wicBmp) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    ID2D1RenderTarget* rt = nullptr;
    bool ok = false;
    if (SUCCEEDED(d2d->CreateWicBitmapRenderTarget(wicBmp, props, &rt)) && rt) {
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->BeginDraw();
        {
            Graphics g(rt);
            drawFn(g, (float)widthPx, (float)heightPx);
        }
        HRESULT hr = rt->EndDraw();
        rt->Release();
        if (SUCCEEDED(hr)) {
            CreateDirectoryTree(PathParent(path));
            IWICStream* stream = nullptr;
            IWICBitmapEncoder* enc = nullptr;
            IWICBitmapFrameEncode* frame = nullptr;
            if (SUCCEEDED(wic->CreateStream(&stream)) &&
                SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) &&
                SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
                SUCCEEDED(frame->Initialize(nullptr)) &&
                SUCCEEDED(frame->SetSize((UINT)widthPx, (UINT)heightPx))) {
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                ok = SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                     SUCCEEDED(frame->WriteSource(wicBmp, nullptr)) &&
                     SUCCEEDED(frame->Commit()) &&
                     SUCCEEDED(enc->Commit());
            }
            if (frame) frame->Release();
            if (enc) enc->Release();
            if (stream) stream->Release();
        }
    }
    wicBmp->Release();
    return ok;
}

// ============================================================================
// FramelessWindow
// ============================================================================
static const wchar_t* kWndClass = L"LATCH_FramelessWindow_V2";

FramelessWindow::FramelessWindow() {
    QueryPerformanceFrequency(&qpcFreq_);
}

FramelessWindow::~FramelessWindow() {
    StopAnimationLoop();
    if (rt_) { rt_->Release(); rt_ = nullptr; }
    if (hwnd_) DestroyWindow(hwnd_);
}

void FramelessWindow::RefreshMonitorHz() {
    lastMonitor_ = hwnd_ ? MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST) : nullptr;
    float next = QueryMonitorRefreshHz(hwnd_);
    if (fabsf(next - refreshHz_) > 0.5f) {
        refreshHz_ = next;
    }
}

void FramelessWindow::RequestAnimation() {
    if (!hwnd_) return;
    if (!animActive_) {
        animActive_ = true;
        QueryPerformanceCounter(&lastAnimQpc_);
        Engine::Get().RegisterAnimatedWindow(this);
    }
}

void FramelessWindow::StopAnimationLoop() {
    if (animActive_) {
        animActive_ = false;
        Engine::Get().UnregisterAnimatedWindow(this);
    }
}

bool FramelessWindow::StepAnimationFrame() {
    if (!animActive_ || !hwnd_ || !IsWindow(hwnd_)) {
        animActive_ = false;
        return false;
    }
    if (IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) {
        animActive_ = false;
        return false;
    }
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    float dt = qpcFreq_.QuadPart > 0
        ? (float)((double)(now.QuadPart - lastAnimQpc_.QuadPart) / (double)qpcFreq_.QuadPart)
        : (1.0f / std::max(30.0f, refreshHz_));
    lastAnimQpc_ = now;
    dt = std::max(0.001f, std::min(0.05f, dt));
    bool more = OnAnimate(dt);
    Paint();
    if (!more) animActive_ = false;
    return more;
}

bool FramelessWindow::Create(const std::wstring& title, int widthDip, int heightDip,
                             HWND owner, bool resizable, bool acceptDrop) {
    if (!Engine::Get().Init()) return false;
    resizable_ = resizable;

    static bool registered = false;
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &FramelessWindow::WndProc;
        wc.hInstance = hInst;
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    dpi_ = QueryWindowDpi(owner);

    int pxW = FromDip((float)widthDip);
    int pxH = FromDip((float)heightDip);
    RECT wa{};
    HMONITOR initMon = owner ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
                             : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    if (initMon && GetMonitorInfoW(initMon, &mi)) wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + ((wa.right - wa.left) - pxW) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - pxH) / 2;
    if (owner && IsWindow(owner)) {
        RECT or_{};
        GetWindowRect(owner, &or_);
        x = std::max<int>(wa.left, std::min<int>(wa.right - pxW, or_.left + ((or_.right - or_.left) - pxW) / 2));
        y = std::max<int>(wa.top, std::min<int>(wa.bottom - pxH, or_.top + ((or_.bottom - or_.top) - pxH) / 2));
    }

    DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU;
    if (resizable) style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
    DWORD ex = owner ? WS_EX_DLGMODALFRAME : WS_EX_APPWINDOW;

    hwnd_ = CreateWindowExW(ex, kWndClass, title.c_str(), style, x, y, pxW, pxH, owner, nullptr, hInst, this);
    if (!hwnd_) return false;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    MARGINS m = {0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(hwnd_, &m);

    if (acceptDrop) DragAcceptFiles(hwnd_, TRUE);

    RefreshMonitorHz();
    UpdateLogicalSize();
    return true;
}

void FramelessWindow::Show(int cmd) {
    if (!hwnd_) return;
    ShowWindow(hwnd_, cmd);
    UpdateWindow(hwnd_);
}

void FramelessWindow::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void FramelessWindow::Invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FramelessWindow::SetUiScale(float s) {
    if (!std::isfinite(s)) s = 1.0f;
    s = std::max(0.80f, std::min(1.30f, s));
    if (fabsf(s - uiScale_) < 0.001f) return;
    uiScale_ = s;
    if (rt_) rt_->SetDpi(dpi_ * uiScale_, dpi_ * uiScale_);
    if (hwnd_ && resizable_ && !IsZoomed(hwnd_)) {
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        int curW = rc.right - rc.left, curH = rc.bottom - rc.top;
        int needW = FromDip((float)minW_), needH = FromDip((float)minH_);
        if (curW < needW || curH < needH) {
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            int maxW = needW, maxH = needH;
            if (GetMonitorInfoW(mon, &mi)) {
                maxW = mi.rcWork.right - mi.rcWork.left;
                maxH = mi.rcWork.bottom - mi.rcWork.top;
            }
            SetWindowPos(hwnd_, nullptr, 0, 0,
                         std::min(maxW, std::max(curW, needW)),
                         std::min(maxH, std::max(curH, needH)),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    UpdateLogicalSize();
    OnResize(logicalW_, logicalH_);
    Invalidate();
}

void FramelessWindow::EndModal(int code) {
    modalResult_ = code;
    if (modalOwner_ && IsWindow(modalOwner_)) {
        EnableWindow(modalOwner_, TRUE);
        SetForegroundWindow(modalOwner_);
    }
    Close();
}

void FramelessWindow::SetCursorHand(bool hand) {
    cursorHand_ = hand;
    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
}

int FramelessWindow::RunModal(HWND owner) {
    isModal_ = true;
    modalOwner_ = owner;
    if (owner && IsWindow(owner)) EnableWindow(owner, FALSE);
    Show(SW_SHOW);
    SetForegroundWindow(hwnd_);
    MSG msg{};
    bool gotQuit = false;
    int quitCode = 0;
    while (hwnd_ && IsWindow(hwnd_)) {
        if (!Engine::Get().HasAnimatedWindows()) {
            BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) {
                if (r == 0) { gotQuit = true; quitCode = (int)msg.wParam; }
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { gotQuit = true; quitCode = (int)msg.wParam; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (gotQuit || !hwnd_ || !IsWindow(hwnd_)) break;
            if (!Engine::Get().HasAnimatedWindows()) continue;
            if (FAILED(DwmFlush())) Sleep(8);
            Engine::Get().TickAnimatedWindows();
        }
    }
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    if (modalOwner_ && IsWindow(modalOwner_)) {
        EnableWindow(modalOwner_, TRUE);
        SetForegroundWindow(modalOwner_);
    }
    modalOwner_ = nullptr;
    isModal_ = false;
    if (gotQuit) PostQuitMessage(quitCode);
    return modalResult_;
}

bool FramelessWindow::EnsureRenderTarget() {
    if (rt_) return true;
    if (!hwnd_) return false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    UINT w = (UINT)std::max<LONG>(1, rc.right - rc.left);
    UINT h = (UINT)std::max<LONG>(1, rc.bottom - rc.top);
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties();
    rtp.dpiX = dpi_ * uiScale_;
    rtp.dpiY = dpi_ * uiScale_;
    // DwmFlush() handles thread-wide monitor VSync so Present runs immediately with zero double-blocking!
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
        hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_IMMEDIATELY);
    if (FAILED(Engine::Get().D2D()->CreateHwndRenderTarget(rtp, hp, &rt_)) || !rt_) return false;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    return true;
}

void FramelessWindow::DiscardRenderTarget() {
    if (rt_) {
        OnDeviceLost();
        rt_->Release();
        rt_ = nullptr;
    }
}

void FramelessWindow::UpdateLogicalSize() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    logicalW_ = std::max(1.0f, ToDip(rc.right - rc.left));
    logicalH_ = std::max(1.0f, ToDip(rc.bottom - rc.top));
}

void FramelessWindow::Paint() {
    if (!EnsureRenderTarget()) return;
    rt_->BeginDraw();
    {
        Graphics g(rt_);
        OnPaint(g);
    }
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardRenderTarget();
        Invalidate();
    }
}

LRESULT CALLBACK FramelessWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    FramelessWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<FramelessWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<FramelessWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT FramelessWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp == TRUE) {
                if (IsZoomed(hwnd)) {
                    auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{sizeof(mi)};
                    if (GetMonitorInfoW(mon, &mi)) p->rgrc[0] = mi.rcWork;
                }
                return 0;
            }
            break;
        case WM_GETMINMAXINFO:
            if (resizable_) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                int minPxW = FromDip((float)minW_);
                int minPxH = FromDip((float)minH_);
                HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{sizeof(mi)};
                if (mon && GetMonitorInfoW(mon, &mi)) {
                    minPxW = std::min<int>(minPxW, std::max<int>(320, mi.rcWork.right - mi.rcWork.left));
                    minPxH = std::min<int>(minPxH, std::max<int>(240, mi.rcWork.bottom - mi.rcWork.top));
                }
                mmi->ptMinTrackSize.x = minPxW;
                mmi->ptMinTrackSize.y = minPxH;
            }
            return 0;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT rc{};
            GetWindowRect(hwnd, &rc);
            int border = FromDip(6.0f);
            if (resizable_ && !IsZoomed(hwnd)) {
                bool L = pt.x < rc.left + border, R = pt.x >= rc.right - border;
                bool T = pt.y < rc.top + border, B = pt.y >= rc.bottom - border;
                if (T && L) return HTTOPLEFT;
                if (T && R) return HTTOPRIGHT;
                if (B && L) return HTBOTTOMLEFT;
                if (B && R) return HTBOTTOMRIGHT;
                if (L) return HTLEFT;
                if (R) return HTRIGHT;
                if (T) return HTTOP;
                if (B) return HTBOTTOM;
            }
            POINT cpt = pt;
            ScreenToClient(hwnd, &cpt);
            float lx = ToDip(cpt.x), ly = ToDip(cpt.y);
            if (ly >= 0 && ly < captionH_ && !OnIsInteractiveCaptionPoint(lx, ly)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_MOVE: {
            HMONITOR curMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            if (curMon != lastMonitor_) {
                RefreshMonitorHz();
                Invalidate();
            }
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_EXITSIZEMOVE:
            RefreshMonitorHz();
            Invalidate();
            return 0;
        case WM_DPICHANGED: {
            dpi_ = (float)HIWORD(wp);
            if (rt_) rt_->SetDpi(dpi_ * uiScale_, dpi_ * uiScale_);
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            RefreshMonitorHz();
            UpdateLogicalSize();
            OnResize(logicalW_, logicalH_);
            Invalidate();
            return 0;
        }
        case WM_SIZE: {
            if (wp == SIZE_MINIMIZED) return 0;
            UINT w = LOWORD(lp), h = HIWORD(lp);
            if (rt_ && w > 0 && h > 0) rt_->Resize(D2D1::SizeU(w, h));
            UpdateLogicalSize();
            OnResize(logicalW_, logicalH_);
            Invalidate();
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Paint();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, cursorHand_ ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            OnMouseMove(ToDip(GET_X_LPARAM(lp)), ToDip(GET_Y_LPARAM(lp)));
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (GetCapture() != hwnd) OnMouseLeave();
            return 0;
        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            SetCapture(hwnd);
            OnMouseDown(ToDip(GET_X_LPARAM(lp)), ToDip(GET_Y_LPARAM(lp)), 0);
            return 0;
        case WM_LBUTTONUP: {
            releasingCapture_ = true;
            if (GetCapture() == hwnd) ReleaseCapture();
            releasingCapture_ = false;
            OnMouseUp(ToDip(GET_X_LPARAM(lp)), ToDip(GET_Y_LPARAM(lp)), 0);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (!releasingCapture_) OnMouseLeave();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            float delta = (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
            OnMouseWheel(ToDip(pt.x), ToDip(pt.y), delta);
            return 0;
        }
        case WM_KEYDOWN:
            OnKeyDown((UINT)wp);
            return 0;
        case WM_TIMER:
            OnTimer((UINT_PTR)wp);
            return 0;
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wp);
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> files;
            for (UINT i = 0; i < count; ++i) {
                UINT len = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring p(len, L'\0');
                if (len > 0 && DragQueryFileW(drop, i, &p[0], len + 1) > 0) files.push_back(p);
            }
            DragFinish(drop);
            if (!files.empty()) OnFilesDropped(files);
            return 0;
        }
        case WM_DESTROY:
            StopAnimationLoop();
            OnDestroy();
            if (modalOwner_ && IsWindow(modalOwner_)) {
                EnableWindow(modalOwner_, TRUE);
                SetForegroundWindow(modalOwner_);
            }
            DiscardRenderTarget();
            if (!isModal_) PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}} // namespace lch::ui
