// LATCH — main Direct2D window (Swiss Machined Tool / Precision Caliper UI with Hz-synced animations).
#pragma once
#include "d2d_renderer.h"
#include "../core/i18n.h"
#include "../core/lock_scanner.h"
#include "../core/unlock_actions.h"
#include <unordered_map>

namespace lch { namespace ui {

class MainWindow : public FramelessWindow {
public:
    explicit MainWindow(const std::wstring& initialTarget = L"");
    ~MainWindow() override;

    void Initialize();
    static bool RenderDemoPreview(const std::wstring& outPngPath);

protected:
    void OnPaint(Graphics& g) override;
    bool OnAnimate(float dt) override;
    void OnMouseMove(float x, float y) override;
    void OnMouseLeave() override;
    void OnMouseDown(float x, float y, int btn) override;
    void OnMouseUp(float x, float y, int btn) override;
    void OnMouseWheel(float x, float y, float delta) override;
    void OnKeyDown(UINT vk) override;
    void OnTimer(UINT_PTR id) override;
    void OnResize(float w, float h) override;
    void OnFilesDropped(const std::vector<std::wstring>& files) override;
    bool OnIsInteractiveCaptionPoint(float x, float y) const override;
    void OnDeviceLost() override;
    void OnDestroy() override;

private:
    struct HitItem {
        std::string id;
        Rect rc;
        int index = -1;
        bool enabled = true;
    };

    void PaintScene(Graphics& g, float w, float h, bool recordHits);
    void PaintTitleBar(Graphics& g, float w, bool recordHits);
    void PaintCommandStrip(Graphics& g, Rect area, bool recordHits);
    void PaintDropCanvas(Graphics& g, Rect area, bool recordHits);
    void PaintProcessTable(Graphics& g, Rect area, bool recordHits);
    void PaintFooterDock(Graphics& g, Rect area, bool recordHits);
    void PaintToast(Graphics& g, float w, float h);
    void PaintQuickTour(Graphics& g, float w, float h, bool recordHits);
    void DrawLatchMark(Graphics& g, float cx, float cy, float size, Color accent, bool unlocked);
    void DrawHardwareSwitch(Graphics& g, Rect rc, float animT, Color activeColor);

    void AddHit(bool record, const std::string& id, Rect rc, int index = -1, bool enabled = true);
    const HitItem* HitAt(float x, float y) const;
    float HoverT(const std::string& id, int index = -1) const;
    static std::string AnimKey(const std::string& id, int index);
    void TriggerAction(const std::string& id, int index);

    void InspectPath(const std::wstring& path, bool recordRecent = true);
    void RefreshScan();
    void RefreshIcons();
    void SetToast(const std::wstring& msg, Color accent);
    void StartQuickTour();
    void FinishQuickTour();
    void SyncAutoRefreshTimer();
    const wchar_t* Tr(const wchar_t* tr, const wchar_t* en) const { return T(lang_, tr, en); }

    LatchSettings settings_;
    Lang lang_ = Lang::En;
    bool ctxInstalled_ = false;
    std::wstring initialTarget_;
    ScanResult scan_;
    std::unordered_map<std::wstring, std::unique_ptr<Image>> iconCache_;

    std::vector<HitItem> hits_;
    Rect listViewport_{};
    float scrollY_ = 0.0f;
    float scrollTargetY_ = 0.0f;
    float maxScroll_ = 0.0f;
    std::string hoverId_;
    int hoverIndex_ = -1;
    std::string pressedId_;
    int pressedIndex_ = -1;

    // Hz-synced smooth animation states
    std::unordered_map<std::string, float> hoverAnims_;
    float autoRefreshAnim_ = 1.0f;
    float ctxAnim_ = 0.0f;
    float scanRevealAnim_ = 1.0f;
    float toastAnim_ = 0.0f;
    float tourFadeAnim_ = 0.0f;
    Rect tourSpotCur_{};
    bool tourSpotInit_ = false;

    std::wstring toastText_;
    Color toastColor_ = Color::FromHex(0xC99A49);
    ULONGLONG toastUntilTick_ = 0;

    int tourStep_ = -1;
    Rect tourTargetRc_{}, tourCtxRc_{}, tourTableRc_{}, tourScaleRc_{};
};

}} // namespace lch::ui
