// LATCH — main Direct2D window (Noir Forge / Amber Steel file lock inspector).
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

    // Renders an authentic Direct2D screenshot of LATCH with realistic demo lock state.
    static bool RenderDemoPreview(const std::wstring& outPngPath);

protected:
    void OnPaint(Graphics& g) override;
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

private:
    struct HitItem {
        std::string id;
        Rect rc;
        int index = -1;
        bool enabled = true;
    };

    void PaintScene(Graphics& g, float w, float h, bool recordHits);
    void PaintTitleBar(Graphics& g, float w, bool recordHits);
    void PaintSidebar(Graphics& g, Rect area, bool recordHits);
    void PaintMainArea(Graphics& g, Rect area, bool recordHits);
    void PaintDropZone(Graphics& g, Rect area, bool recordHits);
    void PaintTargetBanner(Graphics& g, Rect area, bool recordHits);
    void PaintProcessCards(Graphics& g, Rect area, bool recordHits);
    void PaintToast(Graphics& g, float w, float h);
    void PaintQuickTour(Graphics& g, float w, float h, bool recordHits);
    void DrawPadlockMark(Graphics& g, float cx, float cy, float size, Color accent, bool openShackle);

    void AddHit(bool record, const std::string& id, Rect rc, int index = -1, bool enabled = true);
    const HitItem* HitAt(float x, float y) const;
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
    Rect titleBarInteractiveMax_{};
    Rect listViewport_{};
    float scrollY_ = 0.0f;
    float maxScroll_ = 0.0f;
    std::string hoverId_;
    int hoverIndex_ = -1;
    std::string pressedId_;
    int pressedIndex_ = -1;

    std::wstring toastText_;
    Color toastColor_ = Color::FromHex(0xF59E0B);
    ULONGLONG toastUntilTick_ = 0;

    int tourStep_ = -1; // -1 = inactive, 0..3 = active
    Rect tourDropRc_{}, tourCtxRc_{}, tourBannerRc_{}, tourScaleRc_{};
};

}} // namespace lch::ui
