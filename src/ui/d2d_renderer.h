// LATCH — Direct2D / DirectWrite / WIC rendering engine + Hz-synced smooth animation framework.
#pragma once
#include "../core/common.h"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <memory>

namespace lch { namespace ui {

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_, float a_ = 1.0f) : r(r_), g(g_), b(b_), a(a_) {}
    static constexpr Color FromHex(uint32_t rgb, float alpha = 1.0f) {
        return Color(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, alpha);
    }
    Color WithAlpha(float alpha) const { return Color(r, g, b, alpha); }
    static Color Lerp(Color a, Color b, float t) {
        if (t <= 0.0f) return a;
        if (t >= 1.0f) return b;
        return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                     a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
    }
    D2D1_COLOR_F ToD2D() const { return D2D1::ColorF(r, g, b, a); }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool Contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    Rect Inset(float dx, float dy) const { return {x + dx, y + dy, w - dx * 2, h - dy * 2}; }
    Rect Inset(float d) const { return Inset(d, d); }
    D2D1_RECT_F ToD2D() const { return D2D1::RectF(x, y, x + w, y + h); }
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    float Cx() const { return x + w * 0.5f; }
    float Cy() const { return y + h * 0.5f; }
};

// Frame-rate-independent exponential smoothing helper (consistent feel across 60Hz, 120Hz, 144Hz, 240Hz+).
inline bool StepApproach(float& value, float target, float dtSec, float tauSec, float eps = 0.002f) {
    if (!std::isfinite(value)) value = target;
    float diff = target - value;
    if (fabsf(diff) <= eps) {
        value = target;
        return false;
    }
    float alpha = 1.0f - expf(-dtSec / (tauSec > 0.001f ? tauSec : 0.001f));
    value += diff * alpha;
    if (fabsf(target - value) <= eps) {
        value = target;
        return false;
    }
    return true;
}

// Queries the active monitor's refresh rate (Hz) for `hwnd` (supports 60 / 75 / 120 / 144 / 165 / 240 / 360 Hz).
float QueryMonitorRefreshHz(HWND hwnd);

enum class Align { Left, Center, Right };
enum class VAlign { Top, Center, Bottom };
enum class Weight { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };

class Engine {
public:
    static Engine& Get();
    bool Init();
    void Shutdown();
    ID2D1Factory* D2D() const { return d2d_; }
    IDWriteFactory* DW() const { return dw_; }
    IWICImagingFactory* WIC() const { return wic_; }
    IDWriteTextFormat* TextFormat(float size, Weight w = Weight::Regular, Align ha = Align::Left,
                                  VAlign va = VAlign::Top, bool mono = false, bool wrap = false);
    float MeasureTextWidth(const std::wstring& text, float size, Weight w = Weight::Regular, bool mono = false);
    void EnablePerMonitorDpi();

    // True DWM VSync message pump (0% CPU when idle, exact 60-360Hz with zero WM_TIMER starvation).
    void RunMessageLoop();
    void RegisterAnimatedWindow(class FramelessWindow* w);
    void UnregisterAnimatedWindow(class FramelessWindow* w);
    bool HasAnimatedWindows() const { return !animWindows_.empty(); }
    void TickAnimatedWindows();
private:
    Engine() = default;
    ~Engine() { Shutdown(); }
    ID2D1Factory* d2d_ = nullptr;
    IDWriteFactory* dw_ = nullptr;
    IWICImagingFactory* wic_ = nullptr;
    std::unordered_map<uint64_t, IDWriteTextFormat*> formats_;
    std::vector<class FramelessWindow*> animWindows_;
    bool comOwned_ = false;
};

class Image {
public:
    Image() = default;
    ~Image() { Reset(); }
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    Image(Image&& o) noexcept : wic_(o.wic_), bmp_(o.bmp_), w_(o.w_), h_(o.h_) { o.wic_ = nullptr; o.bmp_ = nullptr; }
    Image& operator=(Image&& o) noexcept {
        if (this != &o) { Reset(); wic_ = o.wic_; bmp_ = o.bmp_; w_ = o.w_; h_ = o.h_; o.wic_ = nullptr; o.bmp_ = nullptr; }
        return *this;
    }
    bool LoadFromHIcon(HICON hicon);
    bool Valid() const { return wic_ != nullptr; }
    int Width() const { return w_; }
    int Height() const { return h_; }
    void DropDeviceResource() { if (bmp_) { bmp_->Release(); bmp_ = nullptr; } }
    ID2D1Bitmap* Bitmap(ID2D1RenderTarget* rt);
    void Reset() { DropDeviceResource(); if (wic_) { wic_->Release(); wic_ = nullptr; } w_ = h_ = 0; }
private:
    IWICFormatConverter* wic_ = nullptr;
    ID2D1Bitmap* bmp_ = nullptr;
    int w_ = 0, h_ = 0;
};

class Graphics {
public:
    explicit Graphics(ID2D1RenderTarget* rt);
    ~Graphics();
    ID2D1RenderTarget* Target() const { return rt_; }

    void Clear(Color c);
    void FillRect(Rect r, Color c);
    void DrawRect(Rect r, Color c, float stroke = 1.0f);
    void FillRoundRect(Rect r, float radius, Color c);
    void DrawRoundRect(Rect r, float radius, Color c, float stroke = 1.0f);
    void FillLinearGradient(Rect r, float radius, Color topColor, Color bottomColor, bool horizontal = false);
    void FillCircle(float cx, float cy, float radius, Color c);
    void DrawCircle(float cx, float cy, float radius, Color c, float stroke = 1.5f);
    void DrawLine(float x1, float y1, float x2, float y2, Color c, float stroke = 1.0f);
    void DrawPolyline(const D2D1_POINT_2F* pts, size_t count, Color c, float stroke = 1.5f);

    void DrawText(const std::wstring& text, Rect r, Color c, float size,
                  Weight w = Weight::Regular, Align ha = Align::Left, VAlign va = VAlign::Center,
                  bool mono = false, bool wrap = false, bool ellipsis = true);
    void DrawImage(Image& img, Rect dst, float opacity = 1.0f);

    void PushClip(Rect r);
    void PopClip();
    void PushLayer(Rect r, float opacity);
    void PopLayer();

    static bool RenderToPng(const std::wstring& path, int widthPx, int heightPx,
                            const std::function<void(Graphics&, float, float)>& drawFn);

private:
    ID2D1SolidColorBrush* Solid(Color c);
    ID2D1RenderTarget* rt_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    std::vector<ID2D1Layer*> layerStack_;
    std::vector<D2D1_TEXT_ANTIALIAS_MODE> aaStack_;
};

class FramelessWindow {
public:
    FramelessWindow();
    virtual ~FramelessWindow();

    bool Create(const std::wstring& title, int widthDip, int heightDip,
                HWND owner = nullptr, bool resizable = true, bool acceptDrop = false);
    void Show(int cmd = SW_SHOW);
    void Close();
    void Invalidate();
    void RequestAnimation(); // wakes DwmFlush VSync loop; auto-idles at 0% CPU when OnAnimate returns false
    bool StepAnimationFrame();
    void SetMinSize(int wDip, int hDip) { minW_ = wDip; minH_ = hDip; }
    void SetCaptionHeight(float hDip) { captionH_ = hDip; }
    void SetUiScale(float s);
    float UiScale() const { return uiScale_; }
    float RefreshHz() const { return refreshHz_; }
    HWND Handle() const { return hwnd_; }
    float Width() const { return logicalW_; }
    float Height() const { return logicalH_; }
    float Dpi() const { return dpi_; }
    int RunModal(HWND owner);

protected:
    virtual void OnPaint(Graphics& g) = 0;
    virtual bool OnAnimate(float) { return false; } // return true to keep ticking at monitor Hz
    virtual void OnMouseMove(float, float) {}
    virtual void OnMouseLeave() {}
    virtual void OnMouseDown(float, float, int) {}
    virtual void OnMouseUp(float, float, int) {}
    virtual void OnMouseWheel(float, float, float) {}
    virtual void OnKeyDown(UINT) {}
    virtual void OnTimer(UINT_PTR) {}
    virtual void OnResize(float, float) {}
    virtual void OnFilesDropped(const std::vector<std::wstring>&) {}
    virtual bool OnIsInteractiveCaptionPoint(float, float) const { return false; }
    virtual void OnDeviceLost() {}
    virtual void OnDestroy() {}

    void SetCursorHand(bool hand);
    void EndModal(int code);

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    bool EnsureRenderTarget();
    void DiscardRenderTarget();
    void Paint();
    void UpdateLogicalSize();
    void RefreshMonitorHz();
    void StopAnimationLoop();
    float ToDip(int px) const { return px * 96.0f / (dpi_ * uiScale_); }
    int FromDip(float dip) const { return (int)(dip * dpi_ * uiScale_ / 96.0f + 0.5f); }

    HWND hwnd_ = nullptr;
    HWND modalOwner_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    float dpi_ = 96.0f;
    float uiScale_ = 1.0f;
    float refreshHz_ = 60.0f;
    float logicalW_ = 900.0f;
    float logicalH_ = 620.0f;
    float captionH_ = 44.0f;
    int minW_ = 820, minH_ = 540;
    bool resizable_ = true;
    bool trackingMouse_ = false;
    bool cursorHand_ = false;
    bool releasingCapture_ = false;
    bool isModal_ = false;
    bool animActive_ = false;
    HMONITOR lastMonitor_ = nullptr;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER lastAnimQpc_{};
    int modalResult_ = 0;
};

}} // namespace lch::ui
