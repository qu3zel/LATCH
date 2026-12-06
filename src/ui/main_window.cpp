// LATCH — main Direct2D window implementation (Swiss Machined Tool / Precision Caliper + Hz-synced springs).
#include "main_window.h"
#include "themed_dialogs.h"
#include <shellapi.h>
#include <algorithm>
#include <cmath>

namespace lch { namespace ui {

namespace {

constexpr UINT_PTR kTimerRefresh = 101;
constexpr UINT_PTR kTimerToast   = 102;

// Warm Charcoal Tungsten & Brushed Graphite palette (tactile, industrial, zero generic blue-slate/neon)
constexpr Color kBgChassis   = Color::FromHex(0x141312);
constexpr Color kBgPlate     = Color::FromHex(0x1B1A18);
constexpr Color kBgPlateAlt  = Color::FromHex(0x181715);
constexpr Color kBgWell      = Color::FromHex(0x100F0E);
constexpr Color kBgBtn       = Color::FromHex(0x23211E);
constexpr Color kBgBtnHover  = Color::FromHex(0x2E2B27);
constexpr Color kHairline    = Color::FromHex(0x2C2925);
constexpr Color kHairlineHi  = Color::FromHex(0x3D3933);
constexpr Color kText        = Color::FromHex(0xEDE9E2);
constexpr Color kTextMuted   = Color::FromHex(0x9A9389);
constexpr Color kTextDim     = Color::FromHex(0x6B655D);
constexpr Color kVermilion   = Color::FromHex(0xE04F2E); // industrial signal hazard / locked
constexpr Color kVermilionHi = Color::FromHex(0xEE6444);
constexpr Color kSage        = Color::FromHex(0x4AA36E); // oxide sage / clear / unlocked
constexpr Color kBrass       = Color::FromHex(0xC99A49); // machined brass accent

std::wstring FormatScalePct(float s) {
    return std::to_wstring((int)(s * 100.0f + 0.5f)) + L"%";
}

std::wstring FormatOneDecimal(double v) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%.1f", v);
    return buf;
}

Rect IntersectRectF(Rect a, Rect b) {
    float x1 = std::max(a.x, b.x);
    float y1 = std::max(a.y, b.y);
    float x2 = std::min(a.Right(), b.Right());
    float y2 = std::min(a.Bottom(), b.Bottom());
    if (x2 <= x1 || y2 <= y1) return {};
    return {x1, y1, x2 - x1, y2 - y1};
}

std::wstring KindStamp(LockerKind k, Lang lang) {
    switch (k) {
        case LockerKind::Application:    return T(lang, L"UYG", L"APP");
        case LockerKind::Service:        return T(lang, L"HİZ", L"SVC");
        case LockerKind::Explorer:       return L"EXP";
        case LockerKind::CriticalSystem: return T(lang, L"SİS", L"SYS");
        default:                         return L"PRC";
    }
}

Color KindColor(LockerKind k) {
    switch (k) {
        case LockerKind::Application:    return kBrass;
        case LockerKind::Service:        return Color::FromHex(0x7DA2B8);
        case LockerKind::Explorer:       return Color::FromHex(0xA892B8);
        case LockerKind::CriticalSystem: return kVermilion;
        default:                         return kTextMuted;
    }
}

} // namespace

MainWindow::MainWindow(const std::wstring& initialTarget) : initialTarget_(initialTarget) {}

MainWindow::~MainWindow() {
    iconCache_.clear();
}

void MainWindow::OnDestroy() {
    if (Handle()) {
        KillTimer(Handle(), kTimerRefresh);
        KillTimer(Handle(), kTimerToast);
    }
}

void MainWindow::Initialize() {
    settings_ = LoadSettings();
    lang_ = ResolveLang(settings_.language);
    SetCaptionHeight(42.0f);
    SetMinSize(840, 540);
    SetUiScale(settings_.uiScale);
    ctxInstalled_ = IsContextMenuInstalled();

    autoRefreshAnim_ = settings_.autoRefresh ? 1.0f : 0.0f;
    ctxAnim_ = ctxInstalled_ ? 1.0f : 0.0f;
    scanRevealAnim_ = 1.0f;

    if (!initialTarget_.empty()) {
        InspectPath(initialTarget_, true);
    }
    if (!settings_.tutorialSeen && initialTarget_.empty()) {
        tourStep_ = 0;
        tourFadeAnim_ = 0.0f;
        tourSpotInit_ = false;
        RequestAnimation();
    }
    SyncAutoRefreshTimer();
    Invalidate();
}

void MainWindow::SyncAutoRefreshTimer() {
    if (!Handle()) return;
    KillTimer(Handle(), kTimerRefresh);
    if (settings_.autoRefresh && !scan_.targetPath.empty()) {
        SetTimer(Handle(), kTimerRefresh, 1500, nullptr);
    }
}

std::string MainWindow::AnimKey(const std::string& id, int index) {
    return index < 0 ? id : (id + "#" + std::to_string(index));
}

float MainWindow::HoverT(const std::string& id, int index) const {
    auto it = hoverAnims_.find(AnimKey(id, index));
    return it != hoverAnims_.end() ? it->second : 0.0f;
}

bool MainWindow::OnAnimate(float dt) {
    bool more = false;

    // 1. Smooth hover spring transitions across all interactive controls
    std::string activeKey = hoverId_.empty() ? "" : AnimKey(hoverId_, hoverIndex_);
    if (!activeKey.empty() && hoverAnims_.find(activeKey) == hoverAnims_.end()) {
        hoverAnims_[activeKey] = 0.0f;
    }
    for (auto it = hoverAnims_.begin(); it != hoverAnims_.end(); ) {
        float target = (it->first == activeKey) ? 1.0f : 0.0f;
        float tau = target > it->second ? 0.045f : 0.075f;
        if (StepApproach(it->second, target, dt, tau, 0.004f)) {
            more = true;
            ++it;
        } else if (target == 0.0f) {
            it = hoverAnims_.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Smooth mechanical toggle thumb slides
    more |= StepApproach(autoRefreshAnim_, settings_.autoRefresh ? 1.0f : 0.0f, dt, 0.065f);
    more |= StepApproach(ctxAnim_, ctxInstalled_ ? 1.0f : 0.0f, dt, 0.065f);

    // 3. Smooth kinetic wheel scrolling
    scrollTargetY_ = std::max(0.0f, std::min(scrollTargetY_, maxScroll_));
    more |= StepApproach(scrollY_, scrollTargetY_, dt, 0.055f, 0.25f);

    // 4. Scan result entrance reveal
    more |= StepApproach(scanRevealAnim_, 1.0f, dt, 0.095f, 0.004f);

    // 5. Toast slide/fade animation
    bool toastVisible = !toastText_.empty() && (!Handle() || GetTickCount64() <= toastUntilTick_);
    more |= StepApproach(toastAnim_, toastVisible ? 1.0f : 0.0f, dt, toastVisible ? 0.065f : 0.095f, 0.005f);
    if (!toastVisible && toastAnim_ <= 0.006f) toastText_.clear();

    // 6. Quick Tour backdrop fade & smooth spotlight glide
    more |= StepApproach(tourFadeAnim_, tourStep_ >= 0 ? 1.0f : 0.0f, dt, 0.08f, 0.005f);
    if (tourStep_ >= 0) {
        Rect dest = tourStep_ == 0 ? tourTargetRc_ : (tourStep_ == 1 ? tourCtxRc_ : (tourStep_ == 2 ? tourTableRc_ : tourScaleRc_));
        if (dest.w > 4.0f && dest.h > 4.0f) {
            if (!tourSpotInit_) { tourSpotCur_ = dest; tourSpotInit_ = true; }
            else {
                more |= StepApproach(tourSpotCur_.x, dest.x, dt, 0.075f, 0.5f);
                more |= StepApproach(tourSpotCur_.y, dest.y, dt, 0.075f, 0.5f);
                more |= StepApproach(tourSpotCur_.w, dest.w, dt, 0.075f, 0.5f);
                more |= StepApproach(tourSpotCur_.h, dest.h, dt, 0.075f, 0.5f);
            }
        }
    }

    return more;
}

void MainWindow::SetToast(const std::wstring& msg, Color accent) {
    toastText_ = msg;
    toastColor_ = accent;
    toastUntilTick_ = GetTickCount64() + 3200ULL;
    if (Handle()) SetTimer(Handle(), kTimerToast, 200, nullptr);
    RequestAnimation();
}

void MainWindow::StartQuickTour() {
    tourStep_ = 0;
    tourSpotInit_ = false;
    hoverId_.clear();
    hoverIndex_ = -1;
    RequestAnimation();
}

void MainWindow::FinishQuickTour() {
    tourStep_ = -1;
    hoverId_.clear();
    hoverIndex_ = -1;
    if (!settings_.tutorialSeen) {
        settings_.tutorialSeen = true;
        SaveSettings(settings_);
    }
    RequestAnimation();
}

void MainWindow::InspectPath(const std::wstring& path, bool recordRecent) {
    std::wstring norm = NormalizePath(path);
    if (norm.empty()) return;
    scan_ = ScanLocks(norm);
    scrollY_ = 0.0f;
    scrollTargetY_ = 0.0f;
    hoverId_.clear();
    hoverIndex_ = -1;
    scanRevealAnim_ = 0.0f;
    RefreshIcons();
    if (recordRecent && scan_.exists) {
        AddRecentPath(settings_, norm);
    }
    SyncAutoRefreshTimer();
    RequestAnimation();
}

void MainWindow::RefreshScan() {
    if (scan_.targetPath.empty()) return;
    scan_ = ScanLocks(scan_.targetPath);
    RefreshIcons();
    Invalidate();
}

void MainWindow::RefreshIcons() {
    for (const auto& p : scan_.lockers) {
        if (p.exePath.empty()) continue;
        if (iconCache_.find(p.exePath) != iconCache_.end()) continue;
        HICON hIcon = nullptr;
        UINT extracted = ExtractIconExW(p.exePath.c_str(), 0, &hIcon, nullptr, 1);
        std::unique_ptr<Image> entry;
        if (extracted != (UINT)-1 && extracted > 0 && hIcon) {
            auto img = std::make_unique<Image>();
            if (img->LoadFromHIcon(hIcon)) entry = std::move(img);
            DestroyIcon(hIcon);
        }
        iconCache_[p.exePath] = std::move(entry);
    }
}

void MainWindow::OnDeviceLost() {
    for (auto& kv : iconCache_) {
        if (kv.second) kv.second->DropDeviceResource();
    }
}

void MainWindow::AddHit(bool record, const std::string& id, Rect rc, int index, bool enabled) {
    if (!record || rc.w <= 0.0f || rc.h <= 0.0f) return;
    hits_.push_back({id, rc, index, enabled});
}

const MainWindow::HitItem* MainWindow::HitAt(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (it->rc.Contains(x, y)) return &(*it);
    }
    return nullptr;
}

bool MainWindow::OnIsInteractiveCaptionPoint(float x, float y) const {
    if (y > 42.0f) return false;
    if (tourStep_ >= 0) return true;
    return HitAt(x, y) != nullptr;
}

void MainWindow::DrawLatchMark(Graphics& g, float cx, float cy, float sz, Color accent, bool unlocked) {
    // Crisp architectural mechanical latch bolt mark (geometric, not cartoonish)
    float r = sz * 0.24f;
    float shTop = cy - sz * 0.20f;
    D2D1_POINT_2F arc[11];
    for (int i = 0; i <= 10; ++i) {
        float ang = 3.14159265f + (3.14159265f * i) / 10.0f;
        arc[i] = D2D1::Point2F(cx + cosf(ang) * r, shTop + sinf(ang) * r);
    }
    float sw = std::max(1.6f, sz * 0.105f);
    g.DrawPolyline(arc, 11, accent, sw);
    g.DrawLine(cx - r, shTop, cx - r, cy + sz * 0.05f, accent, sw);
    g.DrawLine(cx + r, shTop, cx + r, unlocked ? (cy - sz * 0.06f) : (cy + sz * 0.05f), accent, sw);
    Rect body{cx - sz * 0.34f, cy - sz * 0.02f, sz * 0.68f, sz * 0.46f};
    g.FillRoundRect(body, sz * 0.08f, accent);
    g.FillRect({cx - sz * 0.05f, cy + sz * 0.11f, sz * 0.10f, sz * 0.22f}, kBgChassis);
}

void MainWindow::DrawHardwareSwitch(Graphics& g, Rect rc, float animT, Color activeColor) {
    Color track = Color::Lerp(Color::FromHex(0x2A2723), activeColor, animT);
    g.FillRoundRect(rc, rc.h * 0.5f, track);
    g.DrawRoundRect(rc, rc.h * 0.5f, Color::Lerp(kHairlineHi, activeColor, animT), 1.0f);
    float pad = 3.0f;
    float r = (rc.h - pad * 2.0f) * 0.5f;
    float kx = (rc.x + pad + r) + ((rc.w - pad * 2.0f - r * 2.0f) * animT);
    g.FillCircle(kx, rc.Cy(), r, Color::FromHex(0xEDE9E2));
}

void MainWindow::OnPaint(Graphics& g) {
    PaintScene(g, Width(), Height(), true);
}

void MainWindow::PaintScene(Graphics& g, float w, float h, bool recordHits) {
    if (recordHits) hits_.clear();
    bool bgHits = recordHits && (tourStep_ < 0);

    g.Clear(kBgChassis);

    PaintTitleBar(g, w, bgHits);

    const float cmdH = 98.0f;
    const float dockH = 48.0f;
    Rect cmdRc{0, 42.0f, w, cmdH};
    Rect mainRc{0, 42.0f + cmdH, w, std::max(80.0f, h - 42.0f - cmdH - dockH)};
    Rect dockRc{0, h - dockH, w, dockH};

    PaintCommandStrip(g, cmdRc, bgHits);
    if (scan_.targetPath.empty()) {
        PaintDropCanvas(g, mainRc, bgHits);
    } else {
        PaintProcessTable(g, mainRc, bgHits);
    }
    PaintFooterDock(g, dockRc, bgHits);
    PaintToast(g, w, h);

    if (tourFadeAnim_ > 0.01f || tourStep_ >= 0) {
        PaintQuickTour(g, w, h, recordHits);
    }

    // Crisp 1px machined chassis frame
    g.DrawRect({0, 0, w, h}, kHairline, 1.0f);
}

void MainWindow::PaintTitleBar(Graphics& g, float w, bool recordHits) {
    g.FillRect({0, 0, w, 42.0f}, kBgPlate);
    g.DrawLine(0, 42.0f, w, 42.0f, kHairline, 1.0f);

    // Engraved brand badge
    Rect markRc{14.0f, 9.0f, 24.0f, 24.0f};
    g.FillRoundRect(markRc, 4.0f, kBgWell);
    g.DrawRoundRect(markRc, 4.0f, kHairlineHi, 1.0f);
    DrawLatchMark(g, markRc.Cx(), markRc.Cy(), 15.0f, kVermilion, true);

    g.DrawText(L"LATCH", {46.0f, 0.0f, 64.0f, 42.0f}, kText, 13.0f, Weight::Bold, Align::Left, VAlign::Center, true);
    g.DrawLine(104.0f, 14.0f, 104.0f, 28.0f, kHairlineHi, 1.0f);
    g.DrawText(Tr(L"DOSYA KİLİDİ DENETÇİSİ", L"FILE LOCK INSPECTOR"),
               {114.0f, 0.0f, 180.0f, 42.0f}, kTextDim, 10.0f, Weight::SemiBold, Align::Left, VAlign::Center, true);

    // Window buttons (flat machined right edge)
    float bx = w - 38.0f;
    auto drawWinBtn = [&](const std::string& id, const wchar_t* glyph, bool isClose) {
        Rect rc{bx, 6.0f, 32.0f, 30.0f};
        float t = HoverT(id);
        if (t > 0.01f) g.FillRoundRect(rc, 4.0f, (isClose ? kVermilion : kBgBtnHover).WithAlpha(t));
        g.DrawText(glyph, rc, Color::Lerp(kTextMuted, Color::FromHex(0xFFFFFF), t), 11.0f, Weight::Medium, Align::Center, VAlign::Center);
        AddHit(recordHits, id, rc);
        bx -= 34.0f;
    };
    drawWinBtn("win_close", L"\u2715", true);
    drawWinBtn("win_max", Handle() && IsZoomed(Handle()) ? L"\u2750" : L"\u25A1", false);
    drawWinBtn("win_min", L"\u2013", false);

    bx -= 8.0f;
    // Quick tour "?"
    Rect helpRc{bx, 9.0f, 26.0f, 24.0f};
    float ht = HoverT("tour");
    g.FillRoundRect(helpRc, 4.0f, Color::Lerp(kBgBtn, kBgBtnHover, ht));
    g.DrawRoundRect(helpRc, 4.0f, Color::Lerp(kHairline, kBrass, ht), 1.0f);
    g.DrawText(L"?", helpRc, Color::Lerp(kTextMuted, kText, ht), 11.5f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "tour", helpRc);

    // Scale segmented control
    float sRight = helpRc.x - 8.0f;
    Rect plusRc{sRight - 22.0f, 9.0f, 22.0f, 24.0f};
    Rect pctRc{plusRc.x - 42.0f, 9.0f, 42.0f, 24.0f};
    Rect minusRc{pctRc.x - 22.0f, 9.0f, 22.0f, 24.0f};
    Rect scaleGroup{minusRc.x, 9.0f, 86.0f, 24.0f};
    tourScaleRc_ = scaleGroup;

    g.FillRoundRect(scaleGroup, 4.0f, kBgWell);
    g.DrawRoundRect(scaleGroup, 4.0f, kHairline, 1.0f);
    if (HoverT("scale_down") > 0.01f) g.FillRoundRect(minusRc, 3.0f, kBgBtnHover.WithAlpha(HoverT("scale_down")));
    if (HoverT("scale_reset") > 0.01f) g.FillRoundRect(pctRc, 3.0f, kBgBtnHover.WithAlpha(HoverT("scale_reset")));
    if (HoverT("scale_up") > 0.01f) g.FillRoundRect(plusRc, 3.0f, kBgBtnHover.WithAlpha(HoverT("scale_up")));
    g.DrawText(L"-", minusRc, kTextMuted, 12.5f, Weight::Bold, Align::Center, VAlign::Center);
    g.DrawText(FormatScalePct(UiScale()), pctRc, kText, 10.2f, Weight::SemiBold, Align::Center, VAlign::Center, true);
    g.DrawText(L"+", plusRc, kTextMuted, 12.5f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "scale_down", minusRc);
    AddHit(recordHits, "scale_reset", pctRc);
    AddHit(recordHits, "scale_up", plusRc);

    // Language switch
    Rect langRc{minusRc.x - 52.0f, 9.0f, 44.0f, 24.0f};
    float lt = HoverT("lang");
    g.FillRoundRect(langRc, 4.0f, Color::Lerp(kBgBtn, kBgBtnHover, lt));
    g.DrawRoundRect(langRc, 4.0f, Color::Lerp(kHairline, kHairlineHi, lt), 1.0f);
    g.DrawText(lang_ == Lang::Tr ? L"TR" : L"EN", langRc, kBrass, 10.5f, Weight::Bold, Align::Center, VAlign::Center, true);
    AddHit(recordHits, "lang", langRc);

    // Subtle monitor refresh rate readout (e.g., "144 Hz")
    std::wstring hzTxt = std::to_wstring((int)(RefreshHz() + 0.5f)) + L" Hz";
    g.DrawText(hzTxt, {langRc.x - 66.0f, 9.0f, 56.0f, 24.0f}, kTextDim, 10.0f, Weight::Medium, Align::Right, VAlign::Center, true);
}

void MainWindow::PaintCommandStrip(Graphics& g, Rect area, bool recordHits) {
    g.FillRect(area, kBgPlateAlt);
    g.DrawLine(0, area.Bottom(), area.Right(), area.Bottom(), kHairline, 1.0f);

    float pad = 18.0f;
    float y1 = area.y + 14.0f;

    // Right side of Row 1: [File...] [Folder...] [F5]
    float rx = area.Right() - pad;
    auto drawFlatBtn = [&](const std::string& id, const wchar_t* lbl, float bw, Color baseBg, Color hoverBg, Color fg, Color bd, bool en) {
        rx -= bw;
        Rect rc{rx, y1, bw, 34.0f};
        float t = en ? HoverT(id) : 0.0f;
        g.FillRoundRect(rc, 5.0f, en ? Color::Lerp(baseBg, hoverBg, t) : kBgPlate);
        if (bd.a > 0.01f) g.DrawRoundRect(rc, 5.0f, en ? Color::Lerp(bd, kHairlineHi, t) : kHairline, 1.0f);
        g.DrawText(lbl, rc, en ? fg : kTextDim, 11.5f, Weight::SemiBold, Align::Center, VAlign::Center);
        AddHit(recordHits, id, rc, -1, en);
        rx -= 8.0f;
    };

    drawFlatBtn("refresh", Tr(L"Yenile", L"Scan F5"), 74.0f, kBgBtn, kBgBtnHover, kText, kHairlineHi, !scan_.targetPath.empty());
    drawFlatBtn("pick_folder", Tr(L"Klasör...", L"Folder..."), 82.0f, kBgBtn, kBgBtnHover, kText, kHairlineHi, true);
    drawFlatBtn("pick_file", Tr(L"Dosya Seç...", L"Select File..."), 102.0f, kVermilion, kVermilionHi, Color::FromHex(0xFAF8F5), Color(0, 0, 0, 0), true);

    // Recessed technical path well (left to right)
    Rect pathWell{area.x + pad, y1, std::max(220.0f, rx - (area.x + pad) - 4.0f), 34.0f};
    tourTargetRc_ = pathWell;
    g.FillRoundRect(pathWell, 5.0f, kBgWell);
    bool isLocked = !scan_.lockers.empty() || scan_.probeLocked;
    Color stateCol = scan_.targetPath.empty() ? kTextDim : (!scan_.exists ? kTextDim : (isLocked ? kVermilion : kSage));
    g.DrawRoundRect(pathWell, 5.0f, scan_.targetPath.empty() ? kHairline : stateCol.WithAlpha(0.55f), 1.0f);

    // Mechanical LED dot + status tag inside right edge of path well
    if (!scan_.targetPath.empty()) {
        std::wstring statusTxt;
        if (!scan_.exists) statusTxt = Tr(L"YOK", L"MISSING");
        else if (!scan_.lockers.empty()) {
            statusTxt = std::to_wstring(scan_.lockers.size()) +
                        (lang_ == Lang::Tr ? L" KİLİT" : (scan_.lockers.size() == 1 ? L" LOCK" : L" LOCKS"));
        } else if (scan_.probeLocked) statusTxt = Tr(L"SİSTEM KİLİDİ", L"ELEVATED LOCK");
        else statusTxt = Tr(L"KİLİTSİZ", L"CLEAR");

        float sw = Engine::Get().MeasureTextWidth(statusTxt, 10.2f, Weight::Bold, true) + 28.0f;
        Rect sRc{pathWell.Right() - sw - 5.0f, pathWell.y + 5.0f, sw, 24.0f};
        g.FillRoundRect(sRc, 4.0f, stateCol.WithAlpha(0.14f));
        g.FillCircle(sRc.x + 10.0f, sRc.Cy(), 3.6f, stateCol);
        g.DrawText(statusTxt, {sRc.x + 17.0f, sRc.y, sRc.w - 22.0f, sRc.h}, stateCol, 10.0f, Weight::Bold, Align::Center, VAlign::Center, true);

        g.DrawText(scan_.targetPath, {pathWell.x + 12.0f, pathWell.y, sRc.x - pathWell.x - 18.0f, pathWell.h},
                   kText, 12.0f, Weight::Medium, Align::Left, VAlign::Center, true);
    } else {
        g.DrawText(Tr(L"Hedef dosya veya klasör yolunu seçin ya da pencereye sürükleyin...",
                      L"Select a locked file or folder, or drop it anywhere onto this window..."),
                   {pathWell.x + 12.0f, pathWell.y, pathWell.w - 24.0f, pathWell.h},
                   kTextDim, 11.8f, Weight::Regular, Align::Left, VAlign::Center, true);
    }

    // Row 2: Recent Targets strip (left) + Inline switches (right)
    float y2 = y1 + 44.0f;
    float swRight = area.Right() - pad;

    // Context Menu inline toggle
    std::wstring ctxLbl = Tr(L"Explorer Sağ Tık", L"Explorer Menu");
    float ctxLblW = Engine::Get().MeasureTextWidth(ctxLbl, 11.0f, Weight::Medium) + 6.0f;
    Rect ctxHit{swRight - ctxLblW - 40.0f, y2, ctxLblW + 40.0f, 26.0f};
    tourCtxRc_ = ctxHit;
    if (HoverT("toggle_ctx") > 0.01f) g.FillRoundRect(ctxHit, 4.0f, kBgBtn.WithAlpha(HoverT("toggle_ctx")));
    g.DrawText(ctxLbl, {ctxHit.x + 4.0f, ctxHit.y, ctxLblW, ctxHit.h},
               ctxInstalled_ ? kText : kTextMuted, 11.0f, Weight::Medium, Align::Left, VAlign::Center);
    DrawHardwareSwitch(g, {ctxHit.Right() - 34.0f, ctxHit.y + 4.0f, 32.0f, 18.0f}, ctxAnim_, kSage);
    AddHit(recordHits, "toggle_ctx", ctxHit);

    // Live Watch 1.5s inline toggle
    std::wstring watchLbl = Tr(L"Canlı 1.5s", L"Live 1.5s");
    float watchLblW = Engine::Get().MeasureTextWidth(watchLbl, 11.0f, Weight::Medium) + 6.0f;
    Rect watchHit{ctxHit.x - 16.0f - watchLblW - 40.0f, y2, watchLblW + 40.0f, 26.0f};
    if (HoverT("toggle_autorefresh") > 0.01f) g.FillRoundRect(watchHit, 4.0f, kBgBtn.WithAlpha(HoverT("toggle_autorefresh")));
    g.DrawText(watchLbl, {watchHit.x + 4.0f, watchHit.y, watchLblW, watchHit.h},
               settings_.autoRefresh ? kText : kTextMuted, 11.0f, Weight::Medium, Align::Left, VAlign::Center);
    DrawHardwareSwitch(g, {watchHit.Right() - 34.0f, watchHit.y + 4.0f, 32.0f, 18.0f}, autoRefreshAnim_, kBrass);
    AddHit(recordHits, "toggle_autorefresh", watchHit);

    // Recent chips on left
    float cx = area.x + pad;
    g.DrawText(Tr(L"SON:", L"RECENT:"), {cx, y2, 54.0f, 26.0f}, kTextDim, 9.8f, Weight::Bold, Align::Left, VAlign::Center, true);
    cx += 54.0f;
    float maxChipX = watchHit.x - 14.0f;
    if (settings_.recentPaths.empty()) {
        g.DrawText(Tr(L"—", L"—"), {cx, y2, 40.0f, 26.0f}, kTextDim, 11.0f, Weight::Regular, Align::Left, VAlign::Center);
    } else {
        for (size_t i = 0; i < settings_.recentPaths.size() && i < 5; ++i) {
            std::wstring name = PathFileName(settings_.recentPaths[i]);
            if (name.size() > 24) name.replace(21, std::wstring::npos, L"...");
            float cw = Engine::Get().MeasureTextWidth(name, 10.6f, Weight::Medium, true) + 18.0f;
            if (cx + cw > maxChipX) break;
            Rect rc{cx, y2 + 1.0f, cw, 24.0f};
            bool active = (!scan_.targetPath.empty() && _wcsicmp(scan_.targetPath.c_str(), settings_.recentPaths[i].c_str()) == 0);
            float t = HoverT("recent", (int)i);
            g.FillRoundRect(rc, 4.0f, active ? kBgBtnHover : Color::Lerp(kBgWell, kBgBtn, t));
            g.DrawRoundRect(rc, 4.0f, active ? kBrass : Color::Lerp(kHairline, kHairlineHi, t), 1.0f);
            g.DrawText(name, rc, active ? kText : Color::Lerp(kTextMuted, kText, t), 10.4f, Weight::Medium, Align::Center, VAlign::Center, true);
            AddHit(recordHits, "recent", rc, (int)i);
            cx += cw + 6.0f;
        }
    }
}

void MainWindow::PaintDropCanvas(Graphics& g, Rect area, bool recordHits) {
    tourTableRc_ = area.Inset(18.0f);
    listViewport_ = {};
    maxScroll_ = 0.0f;
    scrollY_ = 0.0f;
    scrollTargetY_ = 0.0f;
    Rect box = area.Inset(24.0f, 20.0f);
    g.FillRect(box, kBgWell);
    g.DrawRect(box, kHairline, 1.0f);

    // Architectural corner registration ticks (Swiss engineering blueprint feel)
    float tk = 14.0f;
    auto corner = [&](float x, float y, float dx, float dy) {
        g.DrawLine(x, y, x + dx * tk, y, kBrass, 1.6f);
        g.DrawLine(x, y, x, y + dy * tk, kBrass, 1.6f);
    };
    corner(box.x, box.y, 1, 1);
    corner(box.Right(), box.y, -1, 1);
    corner(box.x, box.Bottom(), 1, -1);
    corner(box.Right(), box.Bottom(), -1, -1);

    float cx = box.Cx(), cy = box.Cy() - 26.0f;
    Rect plate{cx - 32.0f, cy - 32.0f, 64.0f, 64.0f};
    g.FillRoundRect(plate, 8.0f, kBgPlate);
    g.DrawRoundRect(plate, 8.0f, kHairlineHi, 1.0f);
    DrawLatchMark(g, cx, cy, 34.0f, kVermilion, true);

    g.DrawText(Tr(L"Kilitli dosya veya klasörü bırakın", L"Drop a locked file or folder"),
               {box.x + 24.0f, cy + 48.0f, box.w - 48.0f, 26.0f},
               kText, 17.5f, Weight::SemiBold, Align::Center, VAlign::Center);

    g.DrawText(Tr(L"Windows Restart Manager API ile dosyayı tutan tüm uygulamaları listeleyin,\nWM_CLOSE ile veri kaybı olmadan kapatın ve dosyayı serbest bırakın.",
                  L"Inspect every process holding an open handle via Windows Restart Manager,\nclose applications gracefully with WM_CLOSE, and unlock or delete safely."),
               {box.x + 56.0f, cy + 78.0f, box.w - 112.0f, 40.0f},
               kTextMuted, 12.0f, Weight::Regular, Align::Center, VAlign::Top, false, true, false);

    float bw = 136.0f, gap = 10.0f;
    float bx = cx - bw - gap * 0.5f;
    float by = cy + 132.0f;

    Rect fBtn{bx, by, bw, 34.0f};
    g.FillRoundRect(fBtn, 5.0f, Color::Lerp(kVermilion, kVermilionHi, HoverT("drop_file")));
    g.DrawText(Tr(L"Dosya Seç", L"Browse File"), fBtn, Color::FromHex(0xFAF8F5), 12.2f, Weight::SemiBold, Align::Center, VAlign::Center);
    AddHit(recordHits, "drop_file", fBtn);

    Rect dBtn{bx + bw + gap, by, bw, 34.0f};
    float dt = HoverT("drop_folder");
    g.FillRoundRect(dBtn, 5.0f, Color::Lerp(kBgBtn, kBgBtnHover, dt));
    g.DrawRoundRect(dBtn, 5.0f, Color::Lerp(kHairlineHi, kBrass, dt), 1.0f);
    g.DrawText(Tr(L"Klasör Tara", L"Scan Folder"), dBtn, kText, 12.2f, Weight::SemiBold, Align::Center, VAlign::Center);
    AddHit(recordHits, "drop_folder", dBtn);
}

void MainWindow::PaintProcessTable(Graphics& g, Rect area, bool recordHits) {
    tourTableRc_ = area;
    if (!scan_.exists) {
        listViewport_ = {}; maxScroll_ = 0.0f; scrollY_ = 0.0f; scrollTargetY_ = 0.0f;
        g.DrawText(Tr(L"Hedef dosya veya klasör artık diskte bulunmuyor.", L"Target file or folder no longer exists on disk."),
                   area.Inset(24.0f), kTextMuted, 13.5f, Weight::Medium, Align::Center, VAlign::Center);
        return;
    }

    if (scan_.lockers.empty()) {
        listViewport_ = {}; maxScroll_ = 0.0f; scrollY_ = 0.0f; scrollTargetY_ = 0.0f;
        Rect box = area.Inset(24.0f, 20.0f);
        Color accent = scan_.probeLocked ? kBrass : kSage;
        g.FillRect(box, kBgWell);
        g.DrawRect(box, accent.WithAlpha(0.40f), 1.0f);
        float cx = box.Cx(), cy = box.Cy() - 20.0f;
        DrawLatchMark(g, cx, cy, 34.0f, accent, !scan_.probeLocked);
        std::wstring h = scan_.probeLocked
            ? Tr(L"Yükseltilmiş veya çekirdek düzeyinde kilit tespit edildi", L"Elevated or kernel-level handle detected")
            : Tr(L"Kilit bulunamadı — hedef serbest", L"No locks found — target is clear");
        std::wstring d = scan_.probeLocked
            ? Tr(L"Kullanıcı oturumunda kilitleyen uygulama görünmüyor; yönetici yetkili bir servis dosyayı tutuyor olabilir.",
                 L"No user-session application reported by Restart Manager; an elevated service may hold this handle.")
            : Tr(L"Alt çubuktan Geri Dönüşüm Kutusu'na taşıyabilir veya doğrudan silebilirsiniz.",
                 L"You can safely rename, move to Recycle Bin, or delete this target from the bottom dock.");
        g.DrawText(h, {box.x + 24.0f, cy + 32.0f, box.w - 48.0f, 24.0f}, kText, 15.0f, Weight::SemiBold, Align::Center, VAlign::Center);
        g.DrawText(d, {box.x + 48.0f, cy + 60.0f, box.w - 96.0f, 40.0f}, kTextMuted, 12.0f, Weight::Regular, Align::Center, VAlign::Top, false, true, false);
        return;
    }

    // Crisp technical column header bar
    const float hdrH = 30.0f;
    Rect hdrRc{area.x, area.y, area.w, hdrH};
    g.FillRect(hdrRc, kBgChassis);
    g.DrawLine(area.x, hdrRc.Bottom(), area.Right(), hdrRc.Bottom(), kHairline, 1.0f);

    float actionsW = 296.0f;
    float typeW = 54.0f;
    float memW = 86.0f;
    float pidW = 78.0f;
    float actX = area.Right() - 18.0f - actionsW;
    float typeX = actX - typeW - 10.0f;
    float memX = typeX - memW - 10.0f;
    float pidX = memX - pidW - 10.0f;
    float procX = area.x + 18.0f;
    float procW = std::max(140.0f, pidX - procX - 12.0f);

    g.DrawText(Tr(L"İŞLEM / YOL", L"PROCESS / IMAGE"), {procX, hdrRc.y, procW, hdrH}, kTextDim, 9.6f, Weight::Bold, Align::Left, VAlign::Center, true);
    g.DrawText(L"PID", {pidX, hdrRc.y, pidW, hdrH}, kTextDim, 9.6f, Weight::Bold, Align::Right, VAlign::Center, true);
    g.DrawText(Tr(L"BELLEK", L"MEMORY"), {memX, hdrRc.y, memW, hdrH}, kTextDim, 9.6f, Weight::Bold, Align::Right, VAlign::Center, true);
    g.DrawText(Tr(L"TÜR", L"TYPE"), {typeX, hdrRc.y, typeW, hdrH}, kTextDim, 9.6f, Weight::Bold, Align::Center, VAlign::Center, true);
    g.DrawText(Tr(L"EYLEMLER", L"ACTIONS"), {actX, hdrRc.y, actionsW, hdrH}, kTextDim, 9.6f, Weight::Bold, Align::Right, VAlign::Center, true);

    Rect clipRc{area.x, hdrRc.Bottom(), area.w, std::max(20.0f, area.Bottom() - hdrRc.Bottom())};
    listViewport_ = clipRc;

    const float rowH = 62.0f;
    float contentH = (float)scan_.lockers.size() * rowH;
    maxScroll_ = std::max(0.0f, contentH - clipRc.h + 4.0f);
    scrollTargetY_ = std::max(0.0f, std::min(scrollTargetY_, maxScroll_));
    scrollY_ = std::max(0.0f, std::min(scrollY_, maxScroll_));

    g.PushClip(clipRc);
    float slideOff = (1.0f - scanRevealAnim_) * 10.0f;
    float y = clipRc.y - scrollY_ + slideOff;

    for (size_t i = 0; i < scan_.lockers.size(); ++i) {
        const auto& p = scan_.lockers[i];
        Rect row{clipRc.x, y, clipRc.w, rowH};
        y += rowH;
        if (row.Bottom() < clipRc.y - 2.0f || row.y > clipRc.Bottom() + 2.0f) continue;

        float rowHov = (hoverId_.rfind("proc_", 0) == 0 && hoverIndex_ == (int)i) ? 1.0f : 0.0f;
        Color baseBg = (i % 2 == 0) ? kBgPlate : kBgPlateAlt;
        g.FillRect(row, Color::Lerp(baseBg, Color::FromHex(0x22201D), rowHov * 0.8f));
        g.DrawLine(row.x, row.Bottom(), row.Right(), row.Bottom(), kHairline, 1.0f);

        // Critical process left marker bar
        if (!p.canSafelyClose) g.FillRect({row.x, row.y, 3.0f, row.h}, kVermilion);

        // App Icon (32x32)
        Rect icoRc{procX, row.y + 15.0f, 32.0f, 32.0f};
        g.FillRoundRect(icoRc, 4.0f, kBgWell);
        g.DrawRoundRect(icoRc, 4.0f, kHairline, 1.0f);
        auto it = iconCache_.find(p.exePath);
        if (it != iconCache_.end() && it->second && it->second->Valid()) {
            g.DrawImage(*it->second, icoRc.Inset(4.0f));
        } else {
            std::wstring mono = p.exeName.empty() ? L"P" : p.exeName.substr(0, 2);
            for (auto& ch : mono) ch = (wchar_t)towupper(ch);
            g.DrawText(mono, icoRc, KindColor(p.kind), 11.5f, Weight::Bold, Align::Center, VAlign::Center, true);
        }

        // Process Name & Path
        float tx = icoRc.Right() + 11.0f;
        float tw = std::max(60.0f, pidX - tx - 10.0f);
        std::wstring title = p.displayName.empty() ? p.exeName : p.displayName;
        g.DrawText(title + L"  (" + p.exeName + L")", {tx, row.y + 11.0f, tw, 20.0f}, kText, 12.8f, Weight::SemiBold);
        std::wstring sub = !p.lockedSample.empty()
            ? (std::wstring(Tr(L"Alt dosya: ", L"Subfile: ")) + p.lockedSample)
            : p.exePath;
        g.DrawText(sub, {tx, row.y + 32.0f, tw, 17.0f}, kTextDim, 10.2f, Weight::Regular, Align::Left, VAlign::Center, true);

        // Monospaced PID & Memory columns
        g.DrawText(std::to_wstring(p.pid), {pidX, row.y, pidW, row.h}, kTextMuted, 11.5f, Weight::Medium, Align::Right, VAlign::Center, true);
        g.DrawText(p.memoryBytes > 0 ? FormatBytes(p.memoryBytes) : L"—",
                   {memX, row.y, memW, row.h}, kTextMuted, 11.2f, Weight::Regular, Align::Right, VAlign::Center, true);

        // Crisp rectangular Type Stamp
        Color kc = KindColor(p.kind);
        Rect stampRc{typeX + 6.0f, row.Cy() - 10.0f, typeW - 12.0f, 20.0f};
        g.FillRoundRect(stampRc, 3.0f, kc.WithAlpha(0.14f));
        g.DrawRoundRect(stampRc, 3.0f, kc.WithAlpha(0.45f), 1.0f);
        g.DrawText(KindStamp(p.kind, lang_), stampRc, kc, 9.2f, Weight::Bold, Align::Center, VAlign::Center, true);

        // Right-aligned tactile buttons
        float rx = area.Right() - 18.0f;
        float by = row.Cy() - 14.0f;
        auto drawRowBtn = [&](const std::string& id, const wchar_t* lbl, float bw, Color bg, Color hbg, Color fg, Color bd, bool en) {
            rx -= bw;
            Rect brc{rx, by, bw, 28.0f};
            float t = en ? HoverT(id, (int)i) : 0.0f;
            g.FillRoundRect(brc, 4.0f, en ? Color::Lerp(bg, hbg, t) : kBgWell);
            if (bd.a > 0.01f) g.DrawRoundRect(brc, 4.0f, en ? Color::Lerp(bd, kHairlineHi, t) : kHairline, 1.0f);
            g.DrawText(lbl, brc, en ? fg : kTextDim, 10.8f, Weight::SemiBold, Align::Center, VAlign::Center);
            Rect clipped = IntersectRectF(brc, clipRc);
            if (clipped.w > 0 && clipped.h > 0) AddHit(recordHits, id, clipped, (int)i, en);
            rx -= 6.0f;
        };

        drawRowBtn("proc_copy", Tr(L"Kopyala", L"Copy"), 58.0f, kBgBtn, kBgBtnHover, kTextMuted, kHairline, true);
        drawRowBtn("proc_reveal", Tr(L"Yol", L"Path"), 48.0f, kBgBtn, kBgBtnHover, kTextMuted, kHairline, !p.exePath.empty());
        if (p.canSafelyClose) {
            drawRowBtn("proc_kill", Tr(L"Zorla Bitir", L"Force Kill"), 78.0f,
                       kVermilion.WithAlpha(0.15f), kVermilion.WithAlpha(0.28f), kVermilionHi, kVermilion.WithAlpha(0.55f), true);
            drawRowBtn("proc_close", Tr(L"Kapat", L"Close"), 66.0f,
                       kBgBtnHover, Color::FromHex(0x3B3630), kText, kBrass.WithAlpha(0.65f), true);
        } else {
            drawRowBtn("proc_protected", Tr(L"KORUMALI", L"PROTECTED"), 92.0f,
                       kVermilion.WithAlpha(0.10f), kVermilion.WithAlpha(0.10f), kVermilion, kVermilion.WithAlpha(0.35f), false);
        }
    }
    g.PopClip();

    if (maxScroll_ > 0.0f) {
        float ratio = clipRc.h / (clipRc.h + maxScroll_);
        float thumbH = std::max(26.0f, clipRc.h * ratio);
        float thumbY = clipRc.y + (scrollY_ / maxScroll_) * (clipRc.h - thumbH);
        g.FillRect({clipRc.Right() - 4.0f, thumbY, 3.0f, thumbH}, kHairlineHi);
    }
}

void MainWindow::PaintFooterDock(Graphics& g, Rect area, bool recordHits) {
    g.FillRect(area, kBgPlate);
    g.DrawLine(0, area.y, area.Right(), area.y, kHairline, 1.0f);

    float pad = 18.0f;
    float rx = area.Right() - pad;

    if (!scan_.targetPath.empty()) {
        float by = area.y + 9.0f;
        auto drawDockBtn = [&](const std::string& id, const wchar_t* lbl, Color bg, Color hbg, Color fg, Color bd, bool en) {
            float bw = Engine::Get().MeasureTextWidth(lbl, 11.0f, Weight::SemiBold) + 22.0f;
            rx -= bw;
            Rect rc{rx, by, bw, 30.0f};
            float t = en ? HoverT(id) : 0.0f;
            g.FillRoundRect(rc, 4.0f, en ? Color::Lerp(bg, hbg, t) : kBgWell);
            if (bd.a > 0.01f) g.DrawRoundRect(rc, 4.0f, en ? Color::Lerp(bd, kHairlineHi, t) : kHairline, 1.0f);
            g.DrawText(lbl, rc, en ? fg : kTextDim, 11.0f, Weight::SemiBold, Align::Center, VAlign::Center);
            AddHit(recordHits, id, rc, -1, en);
            rx -= 7.0f;
        };

        drawDockBtn("clear_target", Tr(L"Temizle", L"Clear"), kBgBtn, kBgBtnHover, kTextMuted, kHairline, true);
        drawDockBtn("reveal_target", Tr(L"Konum", L"Reveal"), kBgBtn, kBgBtnHover, kTextMuted, kHairline, scan_.exists);
        drawDockBtn("perm_delete", Tr(L"Kalıcı Sil", L"Delete Permanently"),
                    kVermilion.WithAlpha(0.14f), kVermilion.WithAlpha(0.26f), kVermilionHi, kVermilion.WithAlpha(0.50f), scan_.exists);
        drawDockBtn("recycle", Tr(L"Geri Dönüşüm", L"Recycle Bin"),
                    kSage.WithAlpha(0.16f), kSage.WithAlpha(0.28f), kSage, kSage.WithAlpha(0.55f), scan_.exists);

        bool hasClosable = false;
        for (const auto& p : scan_.lockers) if (p.canSafelyClose) { hasClosable = true; break; }
        if (hasClosable) {
            drawDockBtn("close_all", Tr(L"Tümünü Güvenle Kapat", L"Close All Safely"),
                        kVermilion, kVermilionHi, Color::FromHex(0xFAF8F5), Color(0, 0, 0, 0), true);
        }
    }

    // Left telemetry clipped cleanly to remaining space before buttons
    std::wstring tel;
    if (scan_.targetPath.empty()) {
        tel = Tr(L"Restart Manager API hazır · Yönetici yetkisi gerekmez",
                 L"Restart Manager API ready · No kernel driver required");
    } else {
        tel = std::wstring(scan_.isDirectory ? Tr(L"Klasör", L"Folder") : Tr(L"Dosya", L"File")) +
              L" · " + std::to_wstring(scan_.filesScanned) + Tr(L" tarandı · ", L" scanned · ") +
              FormatOneDecimal(scan_.durationMs) + L" ms";
        if (scan_.scanTruncated) tel += Tr(L" (ilk 2048)", L" (first 2048)");
    }
    float telMaxW = std::max(60.0f, rx - (area.x + pad) - 8.0f);
    g.DrawText(tel, {area.x + pad, area.y, telMaxW, area.h}, kTextDim, 10.6f, Weight::Regular, Align::Left, VAlign::Center, true);
}

void MainWindow::PaintToast(Graphics& g, float w, float h) {
    if (toastAnim_ <= 0.01f || toastText_.empty()) return;
    float tw = std::min(w - 60.0f, Engine::Get().MeasureTextWidth(toastText_, 11.8f, Weight::SemiBold) + 40.0f);
    float yOff = (1.0f - toastAnim_) * 14.0f;
    Rect rc{(w - tw) * 0.5f, h - 90.0f + yOff, tw, 34.0f};
    g.FillRoundRect(rc, 5.0f, Color::FromHex(0x211F1C, 0.96f * toastAnim_));
    g.DrawRoundRect(rc, 5.0f, toastColor_.WithAlpha(0.75f * toastAnim_), 1.0f);
    g.FillCircle(rc.x + 15.0f, rc.Cy(), 4.0f, toastColor_.WithAlpha(toastAnim_));
    g.DrawText(toastText_, {rc.x + 26.0f, rc.y, rc.w - 34.0f, rc.h}, kText.WithAlpha(toastAnim_), 11.8f, Weight::SemiBold, Align::Left, VAlign::Center);
}

void MainWindow::PaintQuickTour(Graphics& g, float w, float h, bool recordHits) {
    float a = tourFadeAnim_;
    g.FillRect({0, 0, w, h}, Color(0.05f, 0.04f, 0.04f, 0.72f * a));
    if (tourStep_ < 0) return;

    const wchar_t* title = L"";
    const wchar_t* body = L"";
    switch (tourStep_) {
        case 0:
            title = Tr(L"01 / 04  —  Hedef Dosya veya Klasör", L"01 / 04  —  Target File or Folder");
            body = Tr(L"Silinmeyen bir dosyayı pencereye sürükleyin veya üst çubuktan seçin. LATCH, Windows Restart Manager ile kilitleyen tüm işlemleri milisaniyeler içinde listeler.",
                      L"Drop any locked file or folder anywhere in the window or browse from the top command strip. LATCH queries Windows Restart Manager to list every locking process.");
            break;
        case 1:
            title = Tr(L"02 / 04  —  Explorer Sağ Tık Menüsü", L"02 / 04  —  Explorer Right-Click Menu");
            body = Tr(L"Explorer Sağ Tık anahtarını açarak herhangi bir dosya veya klasöre sağ tıklayıp doğrudan LATCH ile inceleyebilirsiniz. HKCU kullanır, yönetici izni gerekmez.",
                      L"Toggle Explorer Menu to right-click any stubborn file or folder directly in File Explorer. Uses HKCU — zero administrator elevation required.");
            break;
        case 2:
            title = Tr(L"03 / 04  —  Güvenli Kapatma & Sistem Kalkanı", L"03 / 04  —  Safe Close & System Guard");
            body = Tr(L"Önce WM_CLOSE ile veri kaybı olmadan kapatabilir veya zorla sonlandırabilirsiniz. Kritik Windows işlemleri (csrss, lsass, svchost vb.) otomatik kilitli kalır.",
                      L"Close apps cleanly with WM_CLOSE first to protect unsaved work, or Force Kill frozen processes. Critical Windows processes are always locked against termination.");
            break;
        default:
            title = Tr(L"04 / 04  —  Ekran Hz Uyumlu & Headless CLI", L"04 / 04  —  Monitor-Hz Smooth & Headless CLI");
            body = Tr(L"Animasyonlar ekran tazeleme hızınıza (60–360 Hz) otomatik uyum sağlar. Üst çubuktan TR/EN ve ölçeği ayarlayabilir, scriptlerde --check / --unlock kullanabilirsiniz.",
                      L"All animations automatically adapt to your monitor's refresh rate (60–360 Hz) and drop to 0% CPU when idle. Use --check and --unlock for automation scripts.");
            break;
    }

    if (tourSpotCur_.w > 4.0f) {
        g.DrawRoundRect(tourSpotCur_, 5.0f, kBrass.WithAlpha(a), 1.8f);
    }

    float cw = 464.0f, ch = 182.0f;
    Rect card{(w - cw) * 0.5f, (h - ch) * 0.5f + (1.0f - a) * 10.0f, cw, ch};
    g.FillRoundRect(card, 6.0f, kBgPlate.WithAlpha(a));
    g.FillRect({card.x, card.y, 3.0f, card.h}, kVermilion.WithAlpha(a));
    g.DrawRoundRect(card, 6.0f, kHairlineHi.WithAlpha(a), 1.0f);

    g.DrawText(title, {card.x + 20.0f, card.y + 18.0f, card.w - 40.0f, 22.0f}, kBrass.WithAlpha(a), 13.5f, Weight::Bold, Align::Left, VAlign::Center, true);
    g.DrawText(body, {card.x + 20.0f, card.y + 48.0f, card.w - 40.0f, 74.0f}, kText.WithAlpha(a), 12.2f, Weight::Regular, Align::Left, VAlign::Top, false, true, false);

    Rect nextRc{card.Right() - 118.0f, card.Bottom() - 46.0f, 98.0f, 30.0f};
    Rect skipRc{nextRc.x - 90.0f, card.Bottom() - 46.0f, 80.0f, 30.0f};
    g.FillRoundRect(nextRc, 4.0f, Color::Lerp(kVermilion, kVermilionHi, HoverT("tour_next")).WithAlpha(a));
    g.DrawText(tourStep_ < 3 ? Tr(L"İleri →", L"Next →") : Tr(L"Başla", L"Finish"),
               nextRc, Color::FromHex(0xFAF8F5, a), 11.8f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "tour_next", nextRc);

    g.FillRoundRect(skipRc, 4.0f, Color::Lerp(kBgBtn, kBgBtnHover, HoverT("tour_skip")).WithAlpha(a));
    g.DrawRoundRect(skipRc, 4.0f, kHairlineHi.WithAlpha(a), 1.0f);
    g.DrawText(Tr(L"Atla", L"Skip"), skipRc, kTextMuted.WithAlpha(a), 11.5f, Weight::Medium, Align::Center, VAlign::Center);
    AddHit(recordHits, "tour_skip", skipRc);
}

void MainWindow::OnMouseMove(float x, float y) {
    const HitItem* h = HitAt(x, y);
    std::string nid = (h && h->enabled) ? h->id : "";
    int nidx = (h && h->enabled) ? h->index : -1;
    if (nid != hoverId_ || nidx != hoverIndex_) {
        hoverId_ = nid;
        hoverIndex_ = nidx;
        SetCursorHand(!hoverId_.empty());
        RequestAnimation();
    }
}

void MainWindow::OnMouseLeave() {
    if (!hoverId_.empty() || hoverIndex_ != -1) {
        hoverId_.clear();
        hoverIndex_ = -1;
        SetCursorHand(false);
        RequestAnimation();
    }
    pressedId_.clear();
    pressedIndex_ = -1;
}

void MainWindow::OnMouseDown(float x, float y, int) {
    const HitItem* h = HitAt(x, y);
    if (h && h->enabled) {
        pressedId_ = h->id;
        pressedIndex_ = h->index;
    } else {
        pressedId_.clear();
        pressedIndex_ = -1;
    }
}

void MainWindow::OnMouseUp(float x, float y, int) {
    std::string pid = pressedId_;
    int pidx = pressedIndex_;
    pressedId_.clear();
    pressedIndex_ = -1;
    if (pid.empty()) return;
    const HitItem* h = HitAt(x, y);
    if (h && h->enabled && h->id == pid && h->index == pidx) {
        TriggerAction(pid, pidx);
    }
}

void MainWindow::OnMouseWheel(float x, float y, float delta) {
    if (tourStep_ >= 0) return;
    if (listViewport_.Contains(x, y) && maxScroll_ > 0.0f) {
        scrollTargetY_ = std::max(0.0f, std::min(maxScroll_, scrollTargetY_ - delta * 56.0f));
        RequestAnimation();
    }
}

void MainWindow::OnKeyDown(UINT vk) {
    if (tourStep_ >= 0) {
        if (vk == VK_ESCAPE) FinishQuickTour();
        else if (vk == VK_LEFT && tourStep_ > 0) { --tourStep_; RequestAnimation(); }
        else if (vk == VK_RETURN || vk == VK_SPACE || vk == VK_RIGHT) {
            if (tourStep_ < 3) { ++tourStep_; RequestAnimation(); }
            else FinishQuickTour();
        }
        return;
    }
    if (vk == VK_F5) RefreshScan();
    else if (vk == VK_ESCAPE && !scan_.targetPath.empty()) {
        scan_ = ScanResult{};
        SyncAutoRefreshTimer();
        Invalidate();
    }
}

void MainWindow::OnTimer(UINT_PTR id) {
    if (id == kTimerRefresh) {
        if (Handle() && IsWindowEnabled(Handle()) && !scan_.targetPath.empty() && tourStep_ < 0) {
            RefreshScan();
        }
    } else if (id == kTimerToast) {
        if (GetTickCount64() > toastUntilTick_) {
            KillTimer(Handle(), kTimerToast);
            RequestAnimation();
        }
    }
}

void MainWindow::OnResize(float, float) {
    scrollTargetY_ = std::max(0.0f, std::min(scrollTargetY_, maxScroll_));
    scrollY_ = std::max(0.0f, std::min(scrollY_, maxScroll_));
    if (tourStep_ >= 0) RequestAnimation();
}

void MainWindow::OnFilesDropped(const std::vector<std::wstring>& files) {
    if (!files.empty()) {
        if (tourStep_ >= 0) FinishQuickTour();
        InspectPath(files[0], true);
        SetToast(Tr(L"Hedef tarandı.", L"Target scanned."), kBrass);
    }
}

void MainWindow::TriggerAction(const std::string& id, int index) {
    if (id == "win_close") { Close(); return; }
    if (id == "win_min") { ShowWindow(Handle(), SW_MINIMIZE); return; }
    if (id == "win_max") { ShowWindow(Handle(), IsZoomed(Handle()) ? SW_RESTORE : SW_MAXIMIZE); return; }
    if (id == "tour") { StartQuickTour(); return; }
    if (id == "tour_skip") { FinishQuickTour(); return; }
    if (id == "tour_next") {
        if (tourStep_ < 3) { ++tourStep_; RequestAnimation(); }
        else FinishQuickTour();
        return;
    }
    if (id == "lang") {
        lang_ = (lang_ == Lang::Tr) ? Lang::En : Lang::Tr;
        settings_.language = (lang_ == Lang::Tr) ? L"tr" : L"en";
        SaveSettings(settings_);
        if (ctxInstalled_) InstallContextMenu(GetSelfPath(), lang_ == Lang::Tr);
        Invalidate();
        return;
    }
    if (id == "scale_down" || id == "scale_up" || id == "scale_reset") {
        float ns = id == "scale_reset" ? 1.0f : (UiScale() + (id == "scale_up" ? 0.10f : -0.10f));
        ns = ClampUiScale(roundf(ns * 10.0f) / 10.0f);
        settings_.uiScale = ns;
        SaveSettings(settings_);
        SetUiScale(ns);
        return;
    }
    if (id == "pick_file" || id == "drop_file") {
        std::wstring chosen;
        if (PickTargetFile(Handle(), chosen, Tr(L"Kilitli Dosya Seç — LATCH", L"Select Locked File — LATCH"))) {
            InspectPath(chosen, true);
        }
        return;
    }
    if (id == "pick_folder" || id == "drop_folder") {
        std::wstring chosen;
        if (PickTargetFolder(Handle(), chosen, Tr(L"Kilitli Klasör Seç — LATCH", L"Select Locked Folder — LATCH"))) {
            InspectPath(chosen, true);
        }
        return;
    }
    if (id == "toggle_autorefresh") {
        settings_.autoRefresh = !settings_.autoRefresh;
        SaveSettings(settings_);
        SyncAutoRefreshTimer();
        RequestAnimation();
        return;
    }
    if (id == "toggle_ctx") {
        if (ctxInstalled_) {
            bool ok = UninstallContextMenu();
            ctxInstalled_ = IsContextMenuInstalled();
            SetToast(ok ? Tr(L"Sağ tık menüsü kaldırıldı.", L"Explorer context menu removed.")
                        : Tr(L"Sağ tık menüsü kaldırılamadı.", L"Could not remove context menu."),
                     ok ? kTextMuted : kVermilion);
        } else {
            ctxInstalled_ = InstallContextMenu(GetSelfPath(), lang_ == Lang::Tr);
            SetToast(ctxInstalled_ ? Tr(L"Sağ tık menüsü eklendi (HKCU).", L"Explorer context menu installed (HKCU).")
                                   : Tr(L"Sağ tık kaydı oluşturulamadı.", L"Could not register context menu."),
                     ctxInstalled_ ? kSage : kVermilion);
        }
        RequestAnimation();
        return;
    }
    if (id == "recent" && index >= 0 && index < (int)settings_.recentPaths.size()) {
        InspectPath(settings_.recentPaths[(size_t)index], false);
        return;
    }
    if (id == "refresh") {
        RefreshScan();
        SetToast(Tr(L"Tarama yenilendi.", L"Scan refreshed."), kBrass);
        return;
    }
    if (id == "clear_target") {
        scan_ = ScanResult{};
        SyncAutoRefreshTimer();
        Invalidate();
        return;
    }
    if (id == "reveal_target" && !scan_.targetPath.empty()) {
        RevealInExplorer(scan_.targetPath);
        return;
    }
    if (id == "close_all") {
        int totalClosable = 0;
        for (const auto& p : scan_.lockers) if (p.canSafelyClose) ++totalClosable;
        int closed = GracefulCloseAllProcesses(scan_.lockers, 2200);
        int remaining = std::max(0, totalClosable - closed);
        RefreshScan();
        std::wstring msg = (lang_ == Lang::Tr)
            ? (std::to_wstring(closed) + L" işlem güvenle kapatıldı (" + std::to_wstring(remaining) + L" hâlâ açık).")
            : (L"Closed " + std::to_wstring(closed) + L" process(es) safely (" + std::to_wstring(remaining) + L" still open).");
        SetToast(msg, remaining == 0 ? kSage : kBrass);
        return;
    }
    if (id == "recycle" && scan_.exists) {
        std::wstring err;
        if (MoveToRecycleBin(scan_.targetPath, err)) {
            SetToast(Tr(L"Geri Dönüşüm Kutusu'na taşındı.", L"Moved to Recycle Bin."), kSage);
            RefreshScan();
        } else {
            ShowMessageDialog(Handle(), UiScale(),
                              Tr(L"Taşınamadı", L"Could Not Move"),
                              Tr(L"Dosya hâlâ kilitli olabilir. Önce kilitleyen uygulamaları kapatın.\n\n",
                                 L"The target may still be locked. Close locking processes first.\n\n") + err,
                              DialogTone::Warning, Tr(L"Tamam", L"OK"));
            RefreshScan();
        }
        return;
    }
    if (id == "perm_delete" && scan_.exists) {
        std::wstring msg = std::wstring(Tr(L"Bu hedef Geri Dönüşüm Kutusu'na gitmeden KALICI olarak silinecek:\n\n",
                                           L"This target will be PERMANENTLY deleted (bypassing Recycle Bin):\n\n")) + scan_.targetPath;
        if (!ShowConfirmDialog(Handle(), UiScale(),
                               Tr(L"Kalıcı Silmeyi Onayla", L"Confirm Permanent Delete"),
                               msg, Tr(L"Kalıcı Sil", L"Delete Permanently"),
                               Tr(L"İptal", L"Cancel"), DialogTone::Danger)) return;
        std::wstring err;
        if (PermanentDeletePath(scan_.targetPath, err)) {
            SetToast(Tr(L"Kalıcı olarak silindi.", L"Permanently deleted."), kSage);
            RefreshScan();
        } else {
            ShowMessageDialog(Handle(), UiScale(), Tr(L"Silinemedi", L"Delete Failed"), err,
                              DialogTone::Danger, Tr(L"Tamam", L"OK"));
            RefreshScan();
        }
        return;
    }

    if (index < 0 || index >= (int)scan_.lockers.size()) return;
    const LockProcessInfo proc = scan_.lockers[(size_t)index];

    if (id == "proc_reveal" && !proc.exePath.empty()) {
        RevealInExplorer(proc.exePath);
    } else if (id == "proc_copy") {
        std::wstring info = proc.exeName + L" (PID " + std::to_wstring(proc.pid) + L") — " + proc.exePath;
        CopyTextToClipboard(Handle(), info);
        SetToast(Tr(L"İşlem bilgisi panoya kopyalandı.", L"Process info copied to clipboard."), kBrass);
    } else if (id == "proc_close") {
        auto r = GracefulCloseProcess(proc, 2200);
        RefreshScan();
        if (r == CloseOutcome::Closed || r == CloseOutcome::NotFound) {
            SetToast(Tr(L"Uygulama güvenle kapatıldı.", L"Application closed gracefully."), kSage);
        } else {
            SetToast(Tr(L"Uygulama kapatma isteğine yanıt vermedi (kaydedilmemiş dosya olabilir).",
                        L"Process did not close on WM_CLOSE (may have unsaved changes)."), kBrass);
        }
    } else if (id == "proc_kill") {
        std::wstring msg = (lang_ == Lang::Tr)
            ? (proc.exeName + L" (PID " + std::to_wstring(proc.pid) + L") zorla sonlandırılacak.\nKaydedilmemiş veriler kaybolabilir. Devam edilsin mi?")
            : (L"Force terminate " + proc.exeName + L" (PID " + std::to_wstring(proc.pid) + L")?\nAny unsaved data in this application will be lost.");
        if (!ShowConfirmDialog(Handle(), UiScale(),
                               Tr(L"Zorla Sonlandır", L"Force Terminate Process"),
                               msg, Tr(L"Zorla Bitir", L"Force Kill"),
                               Tr(L"İptal", L"Cancel"), DialogTone::Danger)) return;
        auto r = ForceTerminateProcess(proc);
        RefreshScan();
        if (r == CloseOutcome::Closed || r == CloseOutcome::NotFound) {
            SetToast(Tr(L"İşlem sonlandırıldı.", L"Process terminated."), kSage);
        } else if (r == CloseOutcome::AccessDenied) {
            ShowMessageDialog(Handle(), UiScale(),
                              Tr(L"Erişim Reddedildi", L"Access Denied"),
                              Tr(L"Bu işlem yönetici yetkisiyle çalışıyor. LATCH'ı Yönetici olarak çalıştırıp tekrar deneyin.",
                                 L"This process runs elevated. Re-launch LATCH as Administrator to terminate it."),
                              DialogTone::Warning, Tr(L"Tamam", L"OK"));
        } else {
            SetToast(Tr(L"Kritik sistem işlemi sonlandırılamaz.", L"Critical system process cannot be terminated."), kVermilion);
        }
    }
}

bool MainWindow::RenderDemoPreview(const std::wstring& outPngPath) {
    MainWindow demo;
    demo.lang_ = Lang::En;
    demo.settings_.autoRefresh = true;
    demo.ctxInstalled_ = true;
    demo.autoRefreshAnim_ = 1.0f;
    demo.ctxAnim_ = 1.0f;
    demo.scanRevealAnim_ = 1.0f;
    demo.settings_.recentPaths = {
        L"C:\\Projects\\Release\\build_artifacts.zip",
        L"D:\\Media\\render_master_4k.mp4",
        L"C:\\Users\\Dev\\Documents\\Q4_Report.xlsx",
        L"E:\\Workspace\\node_modules"
    };

    demo.scan_.targetPath = L"C:\\Projects\\Release\\build_artifacts.zip";
    demo.scan_.exists = true;
    demo.scan_.isDirectory = false;
    demo.scan_.probeLocked = true;
    demo.scan_.filesScanned = 1;
    demo.scan_.durationMs = 4.2;

    LockProcessInfo p1;
    p1.pid = 14820; p1.displayName = L"Visual Studio Code"; p1.exeName = L"Code.exe";
    p1.exePath = L"C:\\Users\\Dev\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe";
    p1.memoryBytes = 412ull * 1024 * 1024; p1.kind = LockerKind::Application; p1.canSafelyClose = true;

    LockProcessInfo p2;
    p2.pid = 9104; p2.displayName = L"Windows PowerShell"; p2.exeName = L"pwsh.exe";
    p2.exePath = L"C:\\Program Files\\PowerShell\\7\\pwsh.exe";
    p2.memoryBytes = 86ull * 1024 * 1024; p2.kind = LockerKind::Application; p2.canSafelyClose = true;

    LockProcessInfo p3;
    p3.pid = 4812; p3.displayName = L"Windows Search Indexer"; p3.exeName = L"SearchProtocolHost.exe";
    p3.exePath = L"C:\\Windows\\System32\\SearchProtocolHost.exe";
    p3.memoryBytes = 34ull * 1024 * 1024; p3.kind = LockerKind::Service; p3.canSafelyClose = true;

    LockProcessInfo p4;
    p4.pid = 684; p4.displayName = L"Windows System Kernel"; p4.exeName = L"lsass.exe";
    p4.exePath = L"C:\\Windows\\System32\\lsass.exe";
    p4.memoryBytes = 24ull * 1024 * 1024; p4.kind = LockerKind::CriticalSystem; p4.canSafelyClose = false;

    demo.scan_.lockers = {p1, p2, p3, p4};
    demo.tourStep_ = -1;

    return Graphics::RenderToPng(outPngPath, 1080, 620, [&](Graphics& g, float w, float h) {
        demo.PaintScene(g, w, h, false);
    });
}

}} // namespace lch::ui
