// LATCH — main Direct2D window implementation (Noir Forge / Amber Steel).
#include "main_window.h"
#include "themed_dialogs.h"
#include <shellapi.h>
#include <algorithm>
#include <cmath>

namespace lch { namespace ui {

namespace {

constexpr UINT_PTR kTimerRefresh = 101;
constexpr UINT_PTR kTimerToast   = 102;

// Noir Forge / Amber Steel palette
constexpr Color kBgRoot      = Color::FromHex(0x0B0D12);
constexpr Color kBgRail      = Color::FromHex(0x0F1219);
constexpr Color kBgSurface   = Color::FromHex(0x141822);
constexpr Color kBgCard      = Color::FromHex(0x181D29);
constexpr Color kBgCardHover = Color::FromHex(0x1E2535);
constexpr Color kBgBtn       = Color::FromHex(0x1E2433);
constexpr Color kBgBtnHover  = Color::FromHex(0x273046);
constexpr Color kBorder      = Color::FromHex(0x252D3F);
constexpr Color kBorderHi    = Color::FromHex(0x36415A);
constexpr Color kText        = Color::FromHex(0xF1F5F9);
constexpr Color kTextMuted   = Color::FromHex(0x94A3B8);
constexpr Color kTextDim     = Color::FromHex(0x64748B);
constexpr Color kAmber       = Color::FromHex(0xF59E0B);
constexpr Color kAmberBright = Color::FromHex(0xFBBF24);
constexpr Color kEmerald     = Color::FromHex(0x22C55E);
constexpr Color kCrimson     = Color::FromHex(0xEF4444);
constexpr Color kSky         = Color::FromHex(0x38BDF8);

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

std::wstring KindLabel(LockerKind k, Lang lang) {
    switch (k) {
        case LockerKind::Application:    return T(lang, L"UYGULAMA", L"APP");
        case LockerKind::Service:        return T(lang, L"HİZMET", L"SERVICE");
        case LockerKind::Explorer:       return T(lang, L"EXPLORER", L"EXPLORER");
        case LockerKind::CriticalSystem: return T(lang, L"KRİTİK SİSTEM", L"CRITICAL SYSTEM");
        default:                         return T(lang, L"İŞLEM", L"PROCESS");
    }
}

Color KindColor(LockerKind k) {
    switch (k) {
        case LockerKind::Application:    return kAmber;
        case LockerKind::Service:        return kSky;
        case LockerKind::Explorer:       return Color::FromHex(0xA78BFA);
        case LockerKind::CriticalSystem: return kCrimson;
        default:                         return kTextMuted;
    }
}

} // namespace

MainWindow::MainWindow(const std::wstring& initialTarget) : initialTarget_(initialTarget) {}

MainWindow::~MainWindow() {
    if (Handle()) {
        KillTimer(Handle(), kTimerRefresh);
        KillTimer(Handle(), kTimerToast);
    }
    iconCache_.clear();
}

void MainWindow::Initialize() {
    settings_ = LoadSettings();
    lang_ = ResolveLang(settings_.language);
    SetUiScale(settings_.uiScale);
    SetCaptionHeight(46.0f);
    SetMinSize(860, 560);
    ctxInstalled_ = IsContextMenuInstalled();

    if (!initialTarget_.empty()) {
        InspectPath(initialTarget_, true);
    }
    if (!settings_.tutorialSeen && initialTarget_.empty()) {
        tourStep_ = 0;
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

void MainWindow::SetToast(const std::wstring& msg, Color accent) {
    toastText_ = msg;
    toastColor_ = accent;
    toastUntilTick_ = GetTickCount64() + 3400ULL;
    if (Handle()) SetTimer(Handle(), kTimerToast, 250, nullptr);
    Invalidate();
}

void MainWindow::StartQuickTour() {
    tourStep_ = 0;
    hoverId_.clear();
    hoverIndex_ = -1;
    Invalidate();
}

void MainWindow::FinishQuickTour() {
    tourStep_ = -1;
    hoverId_.clear();
    hoverIndex_ = -1;
    if (!settings_.tutorialSeen) {
        settings_.tutorialSeen = true;
        SaveSettings(settings_);
    }
    Invalidate();
}

void MainWindow::InspectPath(const std::wstring& path, bool recordRecent) {
    std::wstring norm = NormalizePath(path);
    if (norm.empty()) return;
    scan_ = ScanLocks(norm);
    scrollY_ = 0.0f;
    hoverId_.clear();
    hoverIndex_ = -1;
    RefreshIcons();
    if (recordRecent && scan_.exists) {
        AddRecentPath(settings_, norm);
    }
    SyncAutoRefreshTimer();
    Invalidate();
}

void MainWindow::RefreshScan() {
    if (scan_.targetPath.empty()) return;
    scan_ = ScanLocks(scan_.targetPath);
    hoverId_.clear();
    hoverIndex_ = -1;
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
        // Negative-cache misses as nullptr so live refresh does not re-read disk every 1.5s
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
    if (y > 46.0f) return false;
    if (tourStep_ >= 0) return true;
    const HitItem* h = HitAt(x, y);
    return h != nullptr;
}

void MainWindow::DrawPadlockMark(Graphics& g, float cx, float cy, float sz, Color accent, bool openShackle) {
    float r = sz * 0.24f;
    float shTop = cy - sz * 0.20f;
    D2D1_POINT_2F arc[13];
    for (int i = 0; i <= 12; ++i) {
        float ang = 3.14159265f + (3.14159265f * i) / 12.0f;
        arc[i] = D2D1::Point2F(cx + cosf(ang) * r, shTop + sinf(ang) * r);
    }
    float sw = std::max(1.8f, sz * 0.11f);
    g.DrawPolyline(arc, 13, accent, sw);
    g.DrawLine(cx - r, shTop, cx - r, cy + sz * 0.06f, accent, sw);
    g.DrawLine(cx + r, shTop, cx + r, openShackle ? (cy - sz * 0.05f) : (cy + sz * 0.06f), accent, sw);
    Rect body{cx - sz * 0.36f, cy - sz * 0.02f, sz * 0.72f, sz * 0.50f};
    g.FillRoundRect(body, sz * 0.13f, accent);
    g.FillCircle(cx, cy + sz * 0.18f, sz * 0.085f, kBgRoot);
    g.FillRoundRect({cx - sz * 0.04f, cy + sz * 0.20f, sz * 0.08f, sz * 0.16f}, sz * 0.03f, kBgRoot);
}

void MainWindow::OnPaint(Graphics& g) {
    PaintScene(g, Width(), Height(), true);
}

void MainWindow::PaintScene(Graphics& g, float w, float h, bool recordHits) {
    if (recordHits) hits_.clear();

    // When Quick Tour overlay is active, block all background hits!
    bool bgHits = recordHits && (tourStep_ < 0);

    g.Clear(kBgRoot);
    g.FillLinearGradient({0, 0, w, 130.0f}, 0.0f, kAmber.WithAlpha(0.06f), kBgRoot.WithAlpha(0.0f));

    PaintTitleBar(g, w, bgHits);

    float railW = 244.0f;
    Rect railRc{0, 46.0f, railW, h - 46.0f};
    Rect mainRc{railW, 46.0f, w - railW, h - 46.0f};

    PaintSidebar(g, railRc, bgHits);
    PaintMainArea(g, mainRc, bgHits);
    PaintToast(g, w, h);

    if (tourStep_ >= 0) {
        PaintQuickTour(g, w, h, recordHits);
    }

    g.DrawRoundRect({0, 0, w, h}, 0.0f, kBorder, 1.0f);
}

void MainWindow::PaintTitleBar(Graphics& g, float w, bool recordHits) {
    g.FillRect({0, 0, w, 46.0f}, kBgRail);
    g.DrawLine(0, 46.0f, w, 46.0f, kBorder, 1.0f);

    g.FillRoundRect({14.0f, 10.0f, 26.0f, 26.0f}, 7.0f, kBgCard);
    g.DrawRoundRect({14.0f, 10.0f, 26.0f, 26.0f}, 7.0f, kAmber.WithAlpha(0.45f), 1.0f);
    DrawPadlockMark(g, 27.0f, 23.0f, 17.0f, kAmberBright, true);

    g.DrawText(L"LATCH", {48.0f, 9.0f, 70.0f, 18.0f}, kText, 13.5f, Weight::Bold, Align::Left, VAlign::Center);
    g.DrawText(Tr(L"DOSYA KİLİDİ DENETÇİSİ", L"FILE LOCK INSPECTOR"),
               {48.0f, 24.0f, 170.0f, 15.0f}, kTextDim, 9.2f, Weight::SemiBold, Align::Left, VAlign::Center);

    float bx = w - 40.0f;
    auto drawWinBtn = [&](const std::string& id, const wchar_t* glyph, bool isClose) {
        Rect rc{bx, 7.0f, 32.0f, 32.0f};
        bool hov = (hoverId_ == id);
        if (hov) g.FillRoundRect(rc, 7.0f, isClose ? kCrimson : kBgBtnHover);
        g.DrawText(glyph, rc, hov ? Color::FromHex(0xFFFFFF) : kTextMuted, 11.5f, Weight::Medium, Align::Center, VAlign::Center);
        AddHit(recordHits, id, rc);
        bx -= 34.0f;
    };
    drawWinBtn("win_close", L"\u2715", true);
    drawWinBtn("win_max", Handle() && IsZoomed(Handle()) ? L"\u2750" : L"\u25A1", false);
    drawWinBtn("win_min", L"\u2013", false);

    bx -= 8.0f;
    Rect helpRc{bx, 10.0f, 28.0f, 26.0f};
    g.FillRoundRect(helpRc, 7.0f, hoverId_ == "tour" ? kBgBtnHover : kBgBtn);
    g.DrawRoundRect(helpRc, 7.0f, hoverId_ == "tour" ? kAmber : kBorder, 1.0f);
    g.DrawText(L"?", helpRc, hoverId_ == "tour" ? kAmberBright : kText, 12.0f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "tour", helpRc);

    float sRight = helpRc.x - 10.0f;
    Rect plusRc{sRight - 24.0f, 10.0f, 24.0f, 26.0f};
    Rect pctRc{plusRc.x - 42.0f, 10.0f, 42.0f, 26.0f};
    Rect minusRc{pctRc.x - 24.0f, 10.0f, 24.0f, 26.0f};
    Rect scaleGroup{minusRc.x, 10.0f, 90.0f, 26.0f};
    tourScaleRc_ = scaleGroup;

    g.FillRoundRect(scaleGroup, 7.0f, kBgBtn);
    g.DrawRoundRect(scaleGroup, 7.0f, kBorder, 1.0f);
    if (hoverId_ == "scale_down") g.FillRoundRect(minusRc, 6.0f, kBgBtnHover);
    if (hoverId_ == "scale_reset") g.FillRoundRect(pctRc, 5.0f, kBgBtnHover);
    if (hoverId_ == "scale_up") g.FillRoundRect(plusRc, 6.0f, kBgBtnHover);

    g.DrawText(L"-", minusRc, kTextMuted, 13.0f, Weight::Bold, Align::Center, VAlign::Center);
    g.DrawText(FormatScalePct(UiScale()), pctRc, kText, 10.8f, Weight::SemiBold, Align::Center, VAlign::Center, true);
    g.DrawText(L"+", plusRc, kTextMuted, 13.0f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "scale_down", minusRc);
    AddHit(recordHits, "scale_reset", pctRc);
    AddHit(recordHits, "scale_up", plusRc);

    Rect langRc{minusRc.x - 62.0f, 10.0f, 52.0f, 26.0f};
    g.FillRoundRect(langRc, 7.0f, hoverId_ == "lang" ? kBgBtnHover : kBgBtn);
    g.DrawRoundRect(langRc, 7.0f, hoverId_ == "lang" ? kAmber.WithAlpha(0.7f) : kBorder, 1.0f);
    g.DrawText(lang_ == Lang::Tr ? L"TR" : L"EN", langRc, kAmberBright, 11.0f, Weight::Bold, Align::Center, VAlign::Center, true);
    AddHit(recordHits, "lang", langRc);
}

void MainWindow::PaintSidebar(Graphics& g, Rect area, bool recordHits) {
    g.FillRect(area, kBgRail);
    g.DrawLine(area.Right(), area.y, area.Right(), area.Bottom(), kBorder, 1.0f);

    float pad = 14.0f;
    float x = area.x + pad;
    float bw = area.w - pad * 2;
    float y = area.y + 16.0f;

    g.DrawText(Tr(L"HEDEF SEÇ", L"INSPECT TARGET"), {x, y, bw, 16.0f}, kTextDim, 10.0f, Weight::Bold);
    y += 22.0f;

    Rect fileBtn{x, y, bw, 36.0f};
    bool fHov = (hoverId_ == "pick_file");
    g.FillLinearGradient(fileBtn, 9.0f, fHov ? kAmberBright : kAmber, fHov ? kAmber : Color::FromHex(0xD97706));
    g.DrawText(Tr(L"Dosya Seç...", L"Select File..."), fileBtn, Color::FromHex(0x0B0D12), 12.5f,
               Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "pick_file", fileBtn);
    y += 44.0f;

    Rect dirBtn{x, y, bw, 34.0f};
    bool dHov = (hoverId_ == "pick_folder");
    g.FillRoundRect(dirBtn, 9.0f, dHov ? kBgBtnHover : kBgCard);
    g.DrawRoundRect(dirBtn, 9.0f, dHov ? kAmber.WithAlpha(0.65f) : kBorder, 1.0f);
    g.DrawText(Tr(L"Klasör Tara...", L"Scan Folder..."), dirBtn, kText, 12.2f,
               Weight::SemiBold, Align::Center, VAlign::Center);
    AddHit(recordHits, "pick_folder", dirBtn);
    y += 50.0f;

    g.DrawText(Tr(L"OTOMASYON", L"AUTOMATION"), {x, y, bw, 16.0f}, kTextDim, 10.0f, Weight::Bold);
    y += 22.0f;

    auto drawToggleRow = [&](const std::string& id, const wchar_t* label, const wchar_t* sub, bool on, Rect* captureRc) {
        Rect rc{x, y, bw, 48.0f};
        if (captureRc) *captureRc = rc;
        bool hov = (hoverId_ == id);
        g.FillRoundRect(rc, 9.0f, hov ? kBgCardHover : kBgCard);
        g.DrawRoundRect(rc, 9.0f, on ? kAmber.WithAlpha(0.45f) : kBorder, 1.0f);
        g.DrawText(label, {rc.x + 11.0f, rc.y + 7.0f, rc.w - 58.0f, 17.0f}, kText, 11.8f, Weight::SemiBold);
        g.DrawText(sub, {rc.x + 11.0f, rc.y + 25.0f, rc.w - 58.0f, 15.0f}, kTextDim, 9.8f, Weight::Regular);
        Rect sw{rc.Right() - 44.0f, rc.y + 14.0f, 34.0f, 19.0f};
        g.FillRoundRect(sw, 9.5f, on ? kAmber : Color::FromHex(0x2A3244));
        float knobX = on ? (sw.Right() - 9.5f) : (sw.x + 9.5f);
        g.FillCircle(knobX, sw.Cy(), 6.8f, Color::FromHex(0x0B0D12));
        AddHit(recordHits, id, rc);
        y += 56.0f;
    };

    drawToggleRow("toggle_autorefresh",
                  Tr(L"Canlı İzleme", L"Live Watch"),
                  Tr(L"1.5 sn'de bir yenile", L"Auto-refresh 1.5s"),
                  settings_.autoRefresh, nullptr);

    drawToggleRow("toggle_ctx",
                  Tr(L"Sağ Tık Menüsü", L"Context Menu"),
                  ctxInstalled_ ? Tr(L"Explorer'a ekli (HKCU)", L"Added to Explorer (HKCU)")
                                : Tr(L"Yönetici gerektirmez", L"No admin required"),
                  ctxInstalled_, &tourCtxRc_);

    y += 6.0f;
    g.DrawLine(x, y, x + bw, y, kBorder, 1.0f);
    y += 14.0f;

    g.DrawText(Tr(L"SON HEDEFLER", L"RECENT TARGETS"), {x, y, bw, 16.0f}, kTextDim, 10.0f, Weight::Bold);
    y += 22.0f;

    if (settings_.recentPaths.empty()) {
        g.DrawText(Tr(L"Henüz taranan dosya yok.", L"No recent files yet."),
                   {x, y, bw, 22.0f}, kTextDim, 11.2f, Weight::Regular);
    } else {
        for (size_t i = 0; i < settings_.recentPaths.size(); ++i) {
            if (y + 38.0f > area.Bottom() - 12.0f) break;
            const auto& rp = settings_.recentPaths[i];
            Rect rc{x, y, bw, 36.0f};
            bool active = (!scan_.targetPath.empty() && _wcsicmp(scan_.targetPath.c_str(), rp.c_str()) == 0);
            bool hov = (hoverId_ == "recent" && hoverIndex_ == (int)i);
            if (active || hov) {
                g.FillRoundRect(rc, 8.0f, active ? kAmber.WithAlpha(0.14f) : kBgCard);
                if (active) g.DrawRoundRect(rc, 8.0f, kAmber.WithAlpha(0.5f), 1.0f);
            }
            g.DrawText(PathFileName(rp), {rc.x + 10.0f, rc.y + 4.0f, rc.w - 18.0f, 16.0f},
                       active ? kAmberBright : kText, 11.5f, Weight::Medium);
            g.DrawText(PathParent(rp), {rc.x + 10.0f, rc.y + 19.0f, rc.w - 18.0f, 14.0f},
                       kTextDim, 9.5f, Weight::Regular, Align::Left, VAlign::Center, true);
            AddHit(recordHits, "recent", rc, (int)i);
            y += 40.0f;
        }
    }
}

void MainWindow::PaintMainArea(Graphics& g, Rect area, bool recordHits) {
    Rect inner = area.Inset(20.0f, 18.0f);
    if (scan_.targetPath.empty()) {
        tourDropRc_ = inner;
        tourBannerRc_ = inner;
        PaintDropZone(g, inner, recordHits);
        return;
    }

    Rect bannerRc{inner.x, inner.y, inner.w, 134.0f};
    tourDropRc_ = bannerRc;
    tourBannerRc_ = bannerRc;
    PaintTargetBanner(g, bannerRc, recordHits);

    Rect listRc{inner.x, bannerRc.Bottom() + 14.0f, inner.w, std::max(60.0f, inner.Bottom() - (bannerRc.Bottom() + 14.0f))};
    listViewport_ = listRc;
    PaintProcessCards(g, listRc, recordHits);
}

void MainWindow::PaintDropZone(Graphics& g, Rect area, bool recordHits) {
    g.FillRoundRect(area, 16.0f, kBgSurface);
    g.DrawRoundRect(area, 16.0f, kAmber.WithAlpha(0.32f), 1.5f);

    float cx = area.Cx();
    float cy = area.Cy() - 34.0f;

    g.FillCircle(cx, cy, 46.0f, kAmber.WithAlpha(0.10f));
    g.DrawCircle(cx, cy, 46.0f, kAmber.WithAlpha(0.30f), 1.2f);
    g.FillCircle(cx, cy, 32.0f, kBgCard);
    DrawPadlockMark(g, cx, cy, 38.0f, kAmberBright, true);

    g.DrawText(Tr(L"Kilitli dosya veya klasörü buraya sürükleyin",
                  L"Drop a locked file or folder here"),
               {area.x + 30.0f, cy + 62.0f, area.w - 60.0f, 28.0f},
               kText, 19.0f, Weight::SemiBold, Align::Center, VAlign::Center);

    g.DrawText(Tr(L"\"Bu dosya başka bir programda açık\" hatasının kaynağını anında görün,\nuygulamayı güvenle kapatın ve dosyayı tek tıkla serbest bırakın.",
                  L"Instantly uncover which process locks your file or folder via Windows Restart Manager,\ngracefully close it, or safely move the unlocked file to Recycle Bin."),
               {area.x + 56.0f, cy + 94.0f, area.w - 112.0f, 44.0f},
               kTextMuted, 12.5f, Weight::Regular, Align::Center, VAlign::Top, false, true, false);

    float btnW = 148.0f, gap = 12.0f;
    float startX = cx - btnW - gap * 0.5f;
    float btnY = cy + 152.0f;

    Rect fBtn{startX, btnY, btnW, 38.0f};
    g.FillLinearGradient(fBtn, 9.0f, hoverId_ == "drop_file" ? kAmberBright : kAmber, Color::FromHex(0xD97706));
    g.DrawText(Tr(L"Dosya Seç", L"Browse File"), fBtn, Color::FromHex(0x0B0D12), 12.8f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "drop_file", fBtn);

    Rect dBtn{startX + btnW + gap, btnY, btnW, 38.0f};
    g.FillRoundRect(dBtn, 9.0f, hoverId_ == "drop_folder" ? kBgBtnHover : kBgCard);
    g.DrawRoundRect(dBtn, 9.0f, hoverId_ == "drop_folder" ? kAmber : kBorderHi, 1.0f);
    g.DrawText(Tr(L"Klasör Seç", L"Browse Folder"), dBtn, kText, 12.8f, Weight::SemiBold, Align::Center, VAlign::Center);
    AddHit(recordHits, "drop_folder", dBtn);
}

void MainWindow::PaintTargetBanner(Graphics& g, Rect area, bool recordHits) {
    bool isLocked = !scan_.lockers.empty() || scan_.probeLocked;
    Color accent = !scan_.exists ? kTextDim : (isLocked ? kAmber : kEmerald);

    g.FillRoundRect(area, 14.0f, kBgSurface);
    g.DrawRoundRect(area, 14.0f, accent.WithAlpha(0.45f), 1.2f);
    g.FillRoundRect({area.x + 1.0f, area.y + 12.0f, 4.0f, area.h - 24.0f}, 2.0f, accent);

    Rect iconBox{area.x + 18.0f, area.y + 18.0f, 44.0f, 44.0f};
    g.FillRoundRect(iconBox, 11.0f, accent.WithAlpha(0.14f));
    g.DrawRoundRect(iconBox, 11.0f, accent.WithAlpha(0.40f), 1.0f);
    DrawPadlockMark(g, iconBox.Cx(), iconBox.Cy(), 24.0f, accent, !isLocked);

    // Status pill (built with std::wstring — immune to MSVC/MinGW swprintf %s differences)
    std::wstring pillTxt;
    if (!scan_.exists) {
        pillTxt = Tr(L"ARTIK MEVCUT DEĞİL", L"NO LONGER EXISTS");
    } else if (!scan_.lockers.empty()) {
        std::wstring cnt = std::to_wstring(scan_.lockers.size());
        if (lang_ == Lang::Tr) {
            pillTxt = cnt + L" İŞLEM KİLİTLİYOR";
        } else {
            pillTxt = L"LOCKED BY " + cnt + (scan_.lockers.size() == 1 ? L" PROCESS" : L" PROCESSES");
        }
    } else if (scan_.probeLocked) {
        pillTxt = Tr(L"SİSTEM / YÖNETİCİ KİLİDİ", L"ELEVATED / KERNEL LOCK");
    } else {
        pillTxt = Tr(L"KİLİTSİZ — HAZIR", L"UNLOCKED — READY");
    }
    float pillW = Engine::Get().MeasureTextWidth(pillTxt, 10.2f, Weight::Bold, true) + 26.0f;
    Rect pillRc{area.Right() - 16.0f - pillW, area.y + 18.0f, pillW, 24.0f};
    g.FillRoundRect(pillRc, 12.0f, accent.WithAlpha(0.16f));
    g.DrawRoundRect(pillRc, 12.0f, accent.WithAlpha(0.55f), 1.0f);
    g.DrawText(pillTxt, pillRc, accent, 10.2f, Weight::Bold, Align::Center, VAlign::Center, true);

    float tx = iconBox.Right() + 14.0f;
    float tw = std::max(120.0f, pillRc.x - tx - 12.0f);
    g.DrawText(PathFileName(scan_.targetPath), {tx, area.y + 16.0f, tw, 24.0f},
               kText, 16.0f, Weight::Bold, Align::Left, VAlign::Center);
    g.DrawText(scan_.targetPath, {tx, area.y + 42.0f, area.Right() - tx - 18.0f, 18.0f},
               kTextMuted, 11.2f, Weight::Regular, Align::Left, VAlign::Center, true);

    // Meta line using safe std::wstring concatenation
    std::wstring meta = std::wstring(scan_.isDirectory ? Tr(L"Klasör", L"Folder") : Tr(L"Dosya", L"File")) +
                        L"  ·  " + std::to_wstring(scan_.filesScanned) +
                        Tr(L" dosya tarandı  ·  ", L" file(s) scanned  ·  ") +
                        FormatOneDecimal(scan_.durationMs) + L" ms";
    if (scan_.scanTruncated) {
        meta += Tr(L"  (ilk 2048 dosya)", L"  (first 2048 files)");
    }
    g.DrawText(meta, {tx, area.y + 62.0f, area.Right() - tx - 18.0f, 16.0f},
               kTextDim, 10.5f, Weight::Regular);

    // Compact action toolbar (fits cleanly even at min window width in TR & EN)
    float ay = area.Bottom() - 42.0f;
    float ax = area.x + 18.0f;
    float maxRight = area.Right() - 14.0f;
    auto drawToolbarBtn = [&](const std::string& id, const wchar_t* label, Color bg, Color fg, Color bd, bool enabled) {
        float bw = Engine::Get().MeasureTextWidth(label, 11.2f, Weight::SemiBold) + 22.0f;
        if (ax + bw > maxRight) return; // guard against clipping off right edge
        Rect rc{ax, ay, bw, 30.0f};
        bool hov = enabled && (hoverId_ == id);
        Color fill = !enabled ? kBgCard.WithAlpha(0.5f) : (hov ? bg.WithAlpha(std::min(1.0f, bg.a + 0.14f)) : bg);
        g.FillRoundRect(rc, 8.0f, fill);
        if (bd.a > 0.01f) g.DrawRoundRect(rc, 8.0f, enabled ? bd : kBorder.WithAlpha(0.5f), 1.0f);
        g.DrawText(label, rc, enabled ? fg : kTextDim, 11.2f, Weight::SemiBold, Align::Center, VAlign::Center);
        AddHit(recordHits, id, rc, -1, enabled);
        ax += bw + 7.0f;
    };

    drawToolbarBtn("refresh", Tr(L"Yenile", L"Refresh (F5)"), kBgBtn, kText, kBorderHi, true);

    bool hasClosable = false;
    for (const auto& p : scan_.lockers) if (p.canSafelyClose) { hasClosable = true; break; }
    if (hasClosable) {
        drawToolbarBtn("close_all", Tr(L"Tümünü Kapat", L"Close All Safely"),
                       kAmber, Color::FromHex(0x0B0D12), Color(0, 0, 0, 0), true);
    }

    drawToolbarBtn("recycle", Tr(L"Geri Dönüşüm", L"Move to Recycle Bin"),
                   kEmerald.WithAlpha(0.16f), kEmerald, kEmerald.WithAlpha(0.45f), scan_.exists);
    drawToolbarBtn("perm_delete", Tr(L"Kalıcı Sil", L"Delete Permanently"),
                   kCrimson.WithAlpha(0.14f), kCrimson, kCrimson.WithAlpha(0.45f), scan_.exists);
    drawToolbarBtn("reveal_target", Tr(L"Konum", L"Reveal"),
                   kBgBtn, kTextMuted, kBorder, scan_.exists);
    drawToolbarBtn("clear_target", Tr(L"Temizle", L"Clear"),
                   kBgBtn, kTextMuted, kBorder, true);
}

void MainWindow::PaintProcessCards(Graphics& g, Rect area, bool recordHits) {
    if (!scan_.exists) {
        g.FillRoundRect(area, 14.0f, kBgSurface);
        g.DrawRoundRect(area, 14.0f, kBorder, 1.0f);
        g.DrawText(Tr(L"Hedef dosya veya klasör artık diskte bulunmuyor.\nSilinmiş veya taşınmış olabilir.",
                      L"Target file or folder no longer exists on disk.\nIt may have been deleted or moved."),
                   area.Inset(24.0f), kTextMuted, 13.5f, Weight::Medium, Align::Center, VAlign::Center, false, true, false);
        return;
    }

    if (scan_.lockers.empty()) {
        g.FillRoundRect(area, 14.0f, kBgSurface);
        Color accent = scan_.probeLocked ? kAmber : kEmerald;
        g.DrawRoundRect(area, 14.0f, accent.WithAlpha(0.35f), 1.0f);
        float cx = area.Cx(), cy = area.Cy() - 18.0f;
        g.FillCircle(cx, cy, 28.0f, accent.WithAlpha(0.14f));
        DrawPadlockMark(g, cx, cy, 26.0f, accent, !scan_.probeLocked);

        std::wstring headline = scan_.probeLocked
            ? Tr(L"Kullanıcı oturumunda kilitleyen işlem bulunamadı — yükseltilmiş/çekirdek kilidi olabilir",
                 L"No user-session locker reported — may be held by an elevated or kernel handle")
            : Tr(L"Bu hedefi kilitleyen hiçbir işlem yok!", L"No processes are locking this target!");
        std::wstring detail = scan_.probeLocked
            ? Tr(L"Yönetici yetkili bir servis veya antivirüs tarayıcısı dosyayı geçici olarak tutuyor olabilir. Yenile (F5) ile tekrar kontrol edin.",
                 L"An elevated service or antivirus scanner may hold a transient handle. Press F5 to re-check.")
            : Tr(L"Dosyayı güvenle silebilir, yeniden adlandırabilir veya yukarıdan Geri Dönüşüm Kutusu'na taşıyabilirsiniz.",
                 L"You can safely delete, rename, or move this target to the Recycle Bin using the actions above.");

        g.DrawText(headline, {area.x + 24.0f, cy + 40.0f, area.w - 48.0f, 24.0f},
                   kText, 15.0f, Weight::SemiBold, Align::Center, VAlign::Center);
        g.DrawText(detail, {area.x + 48.0f, cy + 68.0f, area.w - 96.0f, 44.0f},
                   kTextMuted, 12.2f, Weight::Regular, Align::Center, VAlign::Top, false, true, false);
        return;
    }

    g.DrawText(Tr(L"KİLİTLEYEN İŞLEMLER", L"LOCKING PROCESSES"),
               {area.x + 2.0f, area.y, 260.0f, 18.0f}, kTextDim, 10.2f, Weight::Bold);
    g.DrawText(Tr(L"Önce Güvenle Kapat (WM_CLOSE) önerilir; zorla sonlandırma kaydedilmemiş verileri silebilir.",
                  L"Graceful Close (WM_CLOSE) is recommended first; Force Kill may discard unsaved work."),
               {area.x + 170.0f, area.y, area.w - 172.0f, 18.0f}, kTextDim, 10.2f, Weight::Regular, Align::Right);

    Rect clipRc{area.x, area.y + 24.0f, area.w, std::max(20.0f, area.h - 24.0f)};
    const float cardH = 88.0f;
    const float gap = 10.0f;
    float contentH = (float)scan_.lockers.size() * (cardH + gap) - gap;
    maxScroll_ = std::max(0.0f, contentH - clipRc.h + 8.0f);
    scrollY_ = std::max(0.0f, std::min(scrollY_, maxScroll_));

    g.PushClip(clipRc);
    float y = clipRc.y - scrollY_;
    for (size_t i = 0; i < scan_.lockers.size(); ++i) {
        const auto& p = scan_.lockers[i];
        Rect card{clipRc.x, y, clipRc.w - (maxScroll_ > 0 ? 10.0f : 0.0f), cardH};
        y += cardH + gap;
        if (card.Bottom() < clipRc.y - 4.0f || card.y > clipRc.Bottom() + 4.0f) continue;

        bool cardHover = (hoverId_.rfind("proc_", 0) == 0 && hoverIndex_ == (int)i);
        Color kc = KindColor(p.kind);

        g.FillRoundRect(card, 12.0f, cardHover ? kBgCardHover : kBgCard);
        g.DrawRoundRect(card, 12.0f, p.kind == LockerKind::CriticalSystem ? kCrimson.WithAlpha(0.50f) : kBorder, 1.0f);

        Rect icoRc{card.x + 14.0f, card.y + 22.0f, 42.0f, 42.0f};
        g.FillRoundRect(icoRc, 10.0f, kBgSurface);
        g.DrawRoundRect(icoRc, 10.0f, kBorder, 1.0f);
        auto it = iconCache_.find(p.exePath);
        if (it != iconCache_.end() && it->second && it->second->Valid()) {
            g.DrawImage(*it->second, icoRc.Inset(5.0f));
        } else {
            std::wstring mono = p.exeName.empty() ? L"P" : p.exeName.substr(0, 2);
            for (auto& ch : mono) ch = (wchar_t)towupper(ch);
            g.DrawText(mono, icoRc, kc, 14.0f, Weight::Bold, Align::Center, VAlign::Center, true);
        }

        float rx = card.Right() - 12.0f;
        float btnY = card.y + 29.0f;
        auto drawCardBtn = [&](const std::string& id, const wchar_t* lbl, float bw, Color bg, Color fg, Color bd, bool en) {
            rx -= bw;
            Rect brc{rx, btnY, bw, 30.0f};
            bool hov = en && (hoverId_ == id && hoverIndex_ == (int)i);
            g.FillRoundRect(brc, 8.0f, !en ? kBgSurface : (hov ? bg.WithAlpha(std::min(1.0f, bg.a + 0.16f)) : bg));
            if (bd.a > 0.01f) g.DrawRoundRect(brc, 8.0f, en ? bd : kBorder.WithAlpha(0.4f), 1.0f);
            g.DrawText(lbl, brc, en ? fg : kTextDim, 11.2f, Weight::SemiBold, Align::Center, VAlign::Center);
            Rect clipped = IntersectRectF(brc, clipRc);
            if (clipped.w > 0 && clipped.h > 0) {
                AddHit(recordHits, id, clipped, (int)i, en);
            }
            rx -= 6.0f;
        };

        drawCardBtn("proc_copy", Tr(L"Kopyala", L"Copy"), 64.0f, kBgBtn, kTextMuted, kBorder, true);
        drawCardBtn("proc_reveal", Tr(L"Aç", L"Path"), 52.0f, kBgBtn, kTextMuted, kBorder, !p.exePath.empty());
        if (p.canSafelyClose) {
            drawCardBtn("proc_kill", Tr(L"Zorla Bitir", L"Force Kill"), 86.0f,
                        kCrimson.WithAlpha(0.18f), kCrimson, kCrimson.WithAlpha(0.55f), true);
            drawCardBtn("proc_close", Tr(L"Kapat", L"Close"), 68.0f,
                        kAmber, Color::FromHex(0x0B0D12), Color(0, 0, 0, 0), true);
        } else {
            drawCardBtn("proc_protected", Tr(L"KORUMALI", L"PROTECTED"), 98.0f,
                        kCrimson.WithAlpha(0.10f), kCrimson, kCrimson.WithAlpha(0.35f), false);
        }

        float tx = icoRc.Right() + 14.0f;
        float maxTxW = std::max(80.0f, rx - tx - 8.0f);
        std::wstring title = p.displayName.empty() ? p.exeName : p.displayName;
        std::wstring kLbl = KindLabel(p.kind, lang_);
        float kW = Engine::Get().MeasureTextWidth(kLbl, 9.2f, Weight::Bold, true) + 16.0f;
        float titleW = std::min(maxTxW - kW - 8.0f, Engine::Get().MeasureTextWidth(title, 14.0f, Weight::SemiBold) + 4.0f);
        titleW = std::max(40.0f, titleW);

        g.DrawText(title, {tx, card.y + 13.0f, titleW, 21.0f}, kText, 14.0f, Weight::SemiBold);
        Rect kRc{tx + titleW + 8.0f, card.y + 15.0f, kW, 18.0f};
        g.FillRoundRect(kRc, 9.0f, kc.WithAlpha(0.16f));
        g.DrawText(kLbl, kRc, kc, 9.0f, Weight::Bold, Align::Center, VAlign::Center, true);

        // Line 2 using safe std::wstring concatenation (zero swprintf %s truncation!)
        std::wstring sub = p.exeName + L"  ·  PID " + std::to_wstring(p.pid);
        if (p.memoryBytes > 0) {
            sub += L"  ·  " + FormatBytes(p.memoryBytes);
        }
        g.DrawText(sub, {tx, card.y + 38.0f, maxTxW, 17.0f}, kTextMuted, 11.2f, Weight::Regular,
                   Align::Left, VAlign::Center, true);

        std::wstring line3 = !p.lockedSample.empty()
            ? (std::wstring(Tr(L"Kilitli alt dosya: ", L"Locked file: ")) + p.lockedSample)
            : p.exePath;
        if (!line3.empty()) {
            g.DrawText(line3, {tx, card.y + 58.0f, maxTxW, 16.0f}, kTextDim, 10.2f, Weight::Regular,
                       Align::Left, VAlign::Center, true);
        }
    }
    g.PopClip();

    if (maxScroll_ > 0.0f) {
        float ratio = clipRc.h / (clipRc.h + maxScroll_);
        float thumbH = std::max(28.0f, clipRc.h * ratio);
        float thumbY = clipRc.y + (scrollY_ / maxScroll_) * (clipRc.h - thumbH);
        g.FillRoundRect({clipRc.Right() - 5.0f, thumbY, 4.0f, thumbH}, 2.0f, kBorderHi);
    }
}

void MainWindow::PaintToast(Graphics& g, float w, float h) {
    if (toastText_.empty()) return;
    if (Handle() && GetTickCount64() > toastUntilTick_) return;
    float tw = std::min(w - 60.0f, Engine::Get().MeasureTextWidth(toastText_, 12.2f, Weight::SemiBold) + 42.0f);
    Rect rc{(w - tw) * 0.5f, h - 54.0f, tw, 36.0f};
    g.FillRoundRect(rc, 10.0f, Color::FromHex(0x161B26, 0.96f));
    g.DrawRoundRect(rc, 10.0f, toastColor_.WithAlpha(0.70f), 1.2f);
    g.FillCircle(rc.x + 16.0f, rc.Cy(), 4.5f, toastColor_);
    g.DrawText(toastText_, {rc.x + 28.0f, rc.y, rc.w - 36.0f, rc.h}, kText, 12.0f, Weight::SemiBold, Align::Left, VAlign::Center);
}

void MainWindow::PaintQuickTour(Graphics& g, float w, float h, bool recordHits) {
    g.FillRect({0, 0, w, h}, Color(0.03f, 0.04f, 0.06f, 0.72f));

    Rect spot{};
    const wchar_t* title = L"";
    const wchar_t* body = L"";
    switch (tourStep_) {
        case 0:
            spot = tourDropRc_.w > 10 ? tourDropRc_ : Rect{264, 64, w - 284, h - 84};
            title = Tr(L"1 / 4  ·  Kilitli Dosya veya Klasör Bırakın", L"1 / 4  ·  Drop Any Locked File or Folder");
            body = Tr(L"Silinmeyen veya taşınamayan bir dosyayı/klasörü pencereye sürükleyin ya da sol menüden seçin. LATCH, Windows Restart Manager API ile kilitleyen tüm işlemleri milisaniyeler içinde listeler.",
                      L"Drag any stubborn file or folder into this window, or pick it from the left rail. LATCH queries Windows Restart Manager to identify every locking process in milliseconds.");
            break;
        case 1:
            spot = tourCtxRc_.w > 10 ? tourCtxRc_ : Rect{14, 210, 216, 48};
            title = Tr(L"2 / 4  ·  Windows Sağ Tık Entegrasyonu", L"2 / 4  ·  One-Click Explorer Context Menu");
            body = Tr(L"Sağ Tık Menüsü anahtarını açarak herhangi bir dosya veya klasöre sağ tıklayıp \"LATCH ile Kilidi İncele\" diyebilirsiniz. HKCU kullanır, yönetici yetkisi gerekmez.",
                      L"Enable Context Menu to right-click any file or folder in File Explorer and choose \"Inspect Lock with LATCH\". Uses HKCU — no administrator elevation needed.");
            break;
        case 2:
            spot = tourBannerRc_.w > 10 ? tourBannerRc_ : Rect{264, 64, w - 284, 134};
            title = Tr(L"3 / 4  ·  Güvenli Kapatma & Korumalı Sistem Kalkanı", L"3 / 4  ·  Safe Close & Critical System Guard");
            body = Tr(L"Kilitli uygulamaları önce veri kaybı olmadan WM_CLOSE ile kapatabilir, gerekirse zorla bitirebilirsiniz. Kritik Windows işlemleri (csrss, lsass, svchost vb.) otomatik olarak kilitli kalır.",
                      L"Gracefully close apps with WM_CLOSE first to prevent data loss, or force-terminate stuck processes. Critical Windows processes (csrss, lsass, svchost, etc.) are always protected.");
            break;
        default:
            spot = tourScaleRc_.w > 10 ? tourScaleRc_ : Rect{w - 230, 10, 90, 26};
            title = Tr(L"4 / 4  ·  TR/EN Dil, Ölçekleme ve CLI", L"4 / 4  ·  TR/EN, UI Scale & Headless CLI");
            body = Tr(L"Üst çubuktan dili (TR/EN) ve arayüz ölçeğini (%80–%130) anında ayarlayabilirsiniz. Komut satırından --check ve --unlock ile otomasyon scriptlerinde de kullanılabilir.",
                      L"Switch TR/EN language and 80%–130% UI scale live from the top bar. You can also run LATCH headlessly in scripts with --check and --unlock.");
            break;
    }

    g.DrawRoundRect(spot, 12.0f, kAmberBright, 2.0f);

    float cw = 460.0f, ch = 186.0f;
    Rect card{(w - cw) * 0.5f, (h - ch) * 0.5f, cw, ch};
    g.FillRoundRect(card, 14.0f, kBgSurface);
    g.FillRect({card.x, card.y, card.w, 3.0f}, kAmber);
    g.DrawRoundRect(card, 14.0f, kAmber.WithAlpha(0.65f), 1.2f);

    g.DrawText(title, {card.x + 22.0f, card.y + 18.0f, card.w - 44.0f, 24.0f}, kAmberBright, 14.5f, Weight::Bold);
    g.DrawText(body, {card.x + 22.0f, card.y + 50.0f, card.w - 44.0f, 76.0f}, kText, 12.5f, Weight::Regular,
               Align::Left, VAlign::Top, false, true, false);

    Rect nextRc{card.Right() - 122.0f, card.Bottom() - 48.0f, 100.0f, 32.0f};
    Rect skipRc{nextRc.x - 94.0f, card.Bottom() - 48.0f, 84.0f, 32.0f};
    g.FillRoundRect(nextRc, 8.0f, hoverId_ == "tour_next" ? kAmberBright : kAmber);
    g.DrawText(tourStep_ < 3 ? Tr(L"İleri →", L"Next →") : Tr(L"Başla", L"Finish"),
               nextRc, Color::FromHex(0x0B0D12), 12.2f, Weight::Bold, Align::Center, VAlign::Center);
    AddHit(recordHits, "tour_next", nextRc);

    g.FillRoundRect(skipRc, 8.0f, hoverId_ == "tour_skip" ? kBgBtnHover : kBgBtn);
    g.DrawRoundRect(skipRc, 8.0f, kBorder, 1.0f);
    g.DrawText(Tr(L"Atla", L"Skip"), skipRc, kTextMuted, 12.0f, Weight::Medium, Align::Center, VAlign::Center);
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
        Invalidate();
    }
}

void MainWindow::OnMouseLeave() {
    if (!hoverId_.empty() || hoverIndex_ != -1) {
        hoverId_.clear();
        hoverIndex_ = -1;
        SetCursorHand(false);
        Invalidate();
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
        scrollY_ = std::max(0.0f, std::min(maxScroll_, scrollY_ - delta * 48.0f));
        Invalidate();
    }
}

void MainWindow::OnKeyDown(UINT vk) {
    if (tourStep_ >= 0) {
        if (vk == VK_ESCAPE) FinishQuickTour();
        else if (vk == VK_RETURN || vk == VK_SPACE || vk == VK_RIGHT) {
            if (tourStep_ < 3) { ++tourStep_; Invalidate(); }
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
            toastText_.clear();
            Invalidate();
        }
    }
}

void MainWindow::OnResize(float, float) {
    scrollY_ = std::max(0.0f, std::min(scrollY_, maxScroll_));
}

void MainWindow::OnFilesDropped(const std::vector<std::wstring>& files) {
    if (!files.empty()) {
        if (tourStep_ >= 0) FinishQuickTour();
        InspectPath(files[0], true);
        SetToast(Tr(L"Hedef tarandı.", L"Target scanned."), kAmber);
    }
}

void MainWindow::TriggerAction(const std::string& id, int index) {
    if (id == "win_close") { Close(); return; }
    if (id == "win_min") { ShowWindow(Handle(), SW_MINIMIZE); return; }
    if (id == "win_max") { ShowWindow(Handle(), IsZoomed(Handle()) ? SW_RESTORE : SW_MAXIMIZE); return; }
    if (id == "tour") { StartQuickTour(); return; }
    if (id == "tour_skip") { FinishQuickTour(); return; }
    if (id == "tour_next") {
        if (tourStep_ < 3) { ++tourStep_; Invalidate(); }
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
        Invalidate();
        return;
    }
    if (id == "toggle_ctx") {
        if (ctxInstalled_) {
            bool ok = UninstallContextMenu();
            ctxInstalled_ = IsContextMenuInstalled();
            SetToast(ok ? Tr(L"Sağ tık menüsü kaldırıldı.", L"Explorer context menu removed.")
                        : Tr(L"Sağ tık menüsü kaldırılamadı.", L"Could not remove context menu."),
                     ok ? kTextMuted : kCrimson);
        } else {
            ctxInstalled_ = InstallContextMenu(GetSelfPath(), lang_ == Lang::Tr);
            SetToast(ctxInstalled_ ? Tr(L"Sağ tık menüsü eklendi (HKCU).", L"Explorer context menu installed (HKCU).")
                                   : Tr(L"Sağ tık kaydı oluşturulamadı.", L"Could not register context menu."),
                     ctxInstalled_ ? kEmerald : kCrimson);
        }
        Invalidate();
        return;
    }
    if (id == "recent" && index >= 0 && index < (int)settings_.recentPaths.size()) {
        InspectPath(settings_.recentPaths[(size_t)index], false);
        return;
    }
    if (id == "refresh") {
        RefreshScan();
        SetToast(Tr(L"Tarama yenilendi.", L"Scan refreshed."), kSky);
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
        SetToast(msg, remaining == 0 ? kEmerald : kAmber);
        return;
    }
    if (id == "recycle" && scan_.exists) {
        std::wstring err;
        if (MoveToRecycleBin(scan_.targetPath, err)) {
            SetToast(Tr(L"Geri Dönüşüm Kutusu'na taşındı.", L"Moved to Recycle Bin."), kEmerald);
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
            SetToast(Tr(L"Kalıcı olarak silindi.", L"Permanently deleted."), kEmerald);
            RefreshScan();
        } else {
            ShowMessageDialog(Handle(), UiScale(),
                              Tr(L"Silinemedi", L"Delete Failed"), err,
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
        SetToast(Tr(L"İşlem bilgisi panoya kopyalandı.", L"Process info copied to clipboard."), kSky);
    } else if (id == "proc_close") {
        auto r = GracefulCloseProcess(proc, 2200);
        RefreshScan();
        if (r == CloseOutcome::Closed || r == CloseOutcome::NotFound) {
            SetToast(Tr(L"Uygulama güvenle kapatıldı.", L"Application closed gracefully."), kEmerald);
        } else {
            SetToast(Tr(L"Uygulama kapatma isteğine yanıt vermedi (kaydedilmemiş dosya olabilir).",
                        L"Process did not close on WM_CLOSE (may have unsaved changes)."), kAmber);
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
            SetToast(Tr(L"İşlem sonlandırıldı.", L"Process terminated."), kEmerald);
        } else if (r == CloseOutcome::AccessDenied) {
            ShowMessageDialog(Handle(), UiScale(),
                              Tr(L"Erişim Reddedildi", L"Access Denied"),
                              Tr(L"Bu işlem yönetici yetkisiyle çalışıyor. LATCH'ı Yönetici olarak çalıştırıp tekrar deneyin.",
                                 L"This process runs elevated. Re-launch LATCH as Administrator to terminate it."),
                              DialogTone::Warning, Tr(L"Tamam", L"OK"));
        } else {
            SetToast(Tr(L"Kritik sistem işlemi sonlandırılamaz.", L"Critical system process cannot be terminated."), kCrimson);
        }
    }
}

bool MainWindow::RenderDemoPreview(const std::wstring& outPngPath) {
    MainWindow demo;
    demo.lang_ = Lang::En;
    demo.settings_.autoRefresh = true;
    demo.ctxInstalled_ = true;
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
    p1.pid = 14820;
    p1.displayName = L"Visual Studio Code";
    p1.exeName = L"Code.exe";
    p1.exePath = L"C:\\Users\\Dev\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe";
    p1.memoryBytes = 412ull * 1024 * 1024;
    p1.kind = LockerKind::Application;
    p1.canSafelyClose = true;

    LockProcessInfo p2;
    p2.pid = 9104;
    p2.displayName = L"Windows PowerShell";
    p2.exeName = L"pwsh.exe";
    p2.exePath = L"C:\\Program Files\\PowerShell\\7\\pwsh.exe";
    p2.memoryBytes = 86ull * 1024 * 1024;
    p2.kind = LockerKind::Application;
    p2.canSafelyClose = true;

    LockProcessInfo p3;
    p3.pid = 4812;
    p3.displayName = L"Windows Search Indexer";
    p3.exeName = L"SearchProtocolHost.exe";
    p3.exePath = L"C:\\Windows\\System32\\SearchProtocolHost.exe";
    p3.memoryBytes = 34ull * 1024 * 1024;
    p3.kind = LockerKind::Service;
    p3.canSafelyClose = true;

    demo.scan_.lockers = {p1, p2, p3};
    demo.tourStep_ = -1;

    return Graphics::RenderToPng(outPngPath, 1120, 680, [&](Graphics& g, float w, float h) {
        demo.PaintScene(g, w, h, false);
    });
}

}} // namespace lch::ui
