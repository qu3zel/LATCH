// LATCH — custom Direct2D Noir Forge themed modal dialogs implementation.
#include "themed_dialogs.h"
#include <algorithm>

namespace lch { namespace ui {

namespace {

Color ToneAccent(DialogTone t) {
    switch (t) {
        case DialogTone::Success: return Color::FromHex(0x22C55E);
        case DialogTone::Warning: return Color::FromHex(0xF59E0B);
        case DialogTone::Danger:  return Color::FromHex(0xEF4444);
        default:                  return Color::FromHex(0x38BDF8);
    }
}

class ModalDialogWindow : public FramelessWindow {
public:
    ModalDialogWindow(std::wstring title, std::wstring msg, std::wstring okTxt,
                      std::wstring cancelTxt, DialogTone tone, bool hasCancel)
        : title_(std::move(title)), msg_(std::move(msg)), okTxt_(std::move(okTxt)),
          cancelTxt_(std::move(cancelTxt)), tone_(tone), hasCancel_(hasCancel) {}

protected:
    void OnPaint(Graphics& g) override {
        float w = Width(), h = Height();
        Color bg = Color::FromHex(0x11141C);
        Color border = Color::FromHex(0x283044);
        Color accent = ToneAccent(tone_);
        Color txt = Color::FromHex(0xF1F5F9);
        Color sub = Color::FromHex(0x94A3B8);

        g.Clear(bg);
        g.FillRoundRect({0, 0, w, h}, 12.0f, bg);
        g.FillRect({0, 0, w, 3.0f}, accent);
        g.DrawRoundRect({0, 0, w, h}, 12.0f, border, 1.0f);

        // Badge dot + title
        g.FillCircle(26.0f, 31.0f, 5.5f, accent);
        g.DrawText(title_, {42.0f, 16.0f, w - 82.0f, 30.0f}, txt, 15.0f, Weight::SemiBold, Align::Left, VAlign::Center);

        // Close X
        closeRc_ = {w - 38.0f, 14.0f, 26.0f, 26.0f};
        if (hover_ == 3) g.FillRoundRect(closeRc_, 6.0f, Color::FromHex(0x23293A));
        g.DrawText(L"\u2715", closeRc_, hover_ == 3 ? txt : sub, 12.0f, Weight::Medium, Align::Center, VAlign::Center);

        g.DrawLine(18.0f, 52.0f, w - 18.0f, 52.0f, Color::FromHex(0x1F2534), 1.0f);

        // Message body
        g.DrawText(msg_, {22.0f, 64.0f, w - 44.0f, h - 128.0f}, sub, 13.0f,
                   Weight::Regular, Align::Left, VAlign::Top, false, true, false);

        // Footer buttons
        float btnH = 34.0f, btnY = h - 50.0f;
        float okW = std::max(96.0f, Engine::Get().MeasureTextWidth(okTxt_, 12.5f, Weight::SemiBold) + 32.0f);
        okRc_ = {w - 22.0f - okW, btnY, okW, btnH};

        Color okBg = hover_ == 1 ? Color(std::min(1.0f, accent.r + 0.08f), std::min(1.0f, accent.g + 0.08f),
                                         std::min(1.0f, accent.b + 0.08f), 1.0f)
                                 : accent;
        g.FillRoundRect(okRc_, 8.0f, okBg);
        Color okText = (tone_ == DialogTone::Warning || tone_ == DialogTone::Info)
                     ? Color::FromHex(0x0B0D12) : Color::FromHex(0xFFFFFF);
        g.DrawText(okTxt_, okRc_, okText, 12.5f, Weight::SemiBold, Align::Center, VAlign::Center);

        if (hasCancel_) {
            float cW = std::max(88.0f, Engine::Get().MeasureTextWidth(cancelTxt_, 12.5f, Weight::Medium) + 28.0f);
            cancelRc_ = {okRc_.x - 10.0f - cW, btnY, cW, btnH};
            g.FillRoundRect(cancelRc_, 8.0f, hover_ == 2 ? Color::FromHex(0x262E42) : Color::FromHex(0x1B2030));
            g.DrawRoundRect(cancelRc_, 8.0f, Color::FromHex(0x2F3950), 1.0f);
            g.DrawText(cancelTxt_, cancelRc_, txt, 12.5f, Weight::Medium, Align::Center, VAlign::Center);
        } else {
            cancelRc_ = {};
        }
    }

    bool OnIsInteractiveCaptionPoint(float x, float y) const override {
        return closeRc_.Contains(x, y);
    }

    void OnMouseMove(float x, float y) override {
        int nh = 0;
        if (okRc_.Contains(x, y)) nh = 1;
        else if (hasCancel_ && cancelRc_.Contains(x, y)) nh = 2;
        else if (closeRc_.Contains(x, y)) nh = 3;
        if (nh != hover_) { hover_ = nh; SetCursorHand(nh != 0); Invalidate(); }
    }

    void OnMouseLeave() override {
        if (hover_ != 0) { hover_ = 0; SetCursorHand(false); Invalidate(); }
        pressed_ = 0;
    }

    void OnMouseDown(float x, float y, int) override {
        pressed_ = 0;
        if (okRc_.Contains(x, y)) pressed_ = 1;
        else if (hasCancel_ && cancelRc_.Contains(x, y)) pressed_ = 2;
        else if (closeRc_.Contains(x, y)) pressed_ = 3;
    }

    void OnMouseUp(float x, float y, int) override {
        int p = pressed_;
        pressed_ = 0;
        if (p == 1 && okRc_.Contains(x, y)) EndModal(1);
        else if (p == 2 && hasCancel_ && cancelRc_.Contains(x, y)) EndModal(0);
        else if (p == 3 && closeRc_.Contains(x, y)) EndModal(0);
    }

    void OnKeyDown(UINT vk) override {
        if (vk == VK_RETURN && tone_ != DialogTone::Danger) EndModal(1);
        else if (vk == VK_ESCAPE) EndModal(0);
    }

private:
    std::wstring title_, msg_, okTxt_, cancelTxt_;
    DialogTone tone_;
    bool hasCancel_;
    Rect okRc_{}, cancelRc_{}, closeRc_{};
    int hover_ = 0, pressed_ = 0;
};

} // namespace

void ShowMessageDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, DialogTone tone, const std::wstring& okLabel) {
    ModalDialogWindow dlg(title, message, okLabel, L"", tone, false);
    dlg.SetCaptionHeight(50.0f);
    dlg.SetUiScale(uiScale);
    if (dlg.Create(title, 440, 210, owner, false, false)) dlg.RunModal(owner);
}

bool ShowConfirmDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, const std::wstring& confirmLabel,
                       const std::wstring& cancelLabel, DialogTone tone) {
    ModalDialogWindow dlg(title, message, confirmLabel, cancelLabel, tone, true);
    dlg.SetCaptionHeight(50.0f);
    dlg.SetUiScale(uiScale);
    if (dlg.Create(title, 480, 248, owner, false, false)) return dlg.RunModal(owner) == 1;
    return false;
}

}} // namespace lch::ui
