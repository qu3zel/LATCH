// LATCH — custom Swiss Machined Tool modal dialogs (warm tungsten & vermilion).
#include "themed_dialogs.h"
#include <algorithm>

namespace lch { namespace ui {

namespace {

Color ToneAccent(DialogTone t) {
    switch (t) {
        case DialogTone::Success: return Color::FromHex(0x4AA36E);
        case DialogTone::Warning: return Color::FromHex(0xC99A49);
        case DialogTone::Danger:  return Color::FromHex(0xE04F2E);
        default:                  return Color::FromHex(0xA69F95);
    }
}

class ModalDialogWindow : public FramelessWindow {
public:
    ModalDialogWindow(std::wstring title, std::wstring msg, std::wstring okTxt,
                      std::wstring cancelTxt, DialogTone tone, bool hasCancel)
        : title_(std::move(title)), msg_(std::move(msg)), okTxt_(std::move(okTxt)),
          cancelTxt_(std::move(cancelTxt)), tone_(tone), hasCancel_(hasCancel) {}

protected:
    bool OnAnimate(float dt) override {
        bool more = false;
        more |= StepApproach(okAnim_, hover_ == 1 ? 1.0f : 0.0f, dt, 0.055f);
        more |= StepApproach(cancelAnim_, hover_ == 2 ? 1.0f : 0.0f, dt, 0.055f);
        more |= StepApproach(closeAnim_, hover_ == 3 ? 1.0f : 0.0f, dt, 0.055f);
        return more;
    }

    void OnPaint(Graphics& g) override {
        float w = Width(), h = Height();
        Color bg = Color::FromHex(0x191816);
        Color plate = Color::FromHex(0x211F1C);
        Color border = Color::FromHex(0x36322D);
        Color accent = ToneAccent(tone_);
        Color txt = Color::FromHex(0xEDE9E2);
        Color sub = Color::FromHex(0xA39C92);

        g.Clear(bg);
        g.FillRect({0, 0, w, 48.0f}, plate);
        g.FillRect({0, 0, 3.0f, h}, accent);
        g.DrawLine(0, 48.0f, w, 48.0f, border, 1.0f);
        g.DrawRect({0, 0, w, h}, border, 1.0f);

        // Status LED + title
        g.FillCircle(24.0f, 24.0f, 4.5f, accent);
        g.DrawText(title_, {38.0f, 10.0f, w - 78.0f, 28.0f}, txt, 14.2f, Weight::SemiBold);

        closeRc_ = {w - 36.0f, 11.0f, 26.0f, 26.0f};
        if (closeAnim_ > 0.01f) g.FillRoundRect(closeRc_, 4.0f, Color::FromHex(0x2F2B27, closeAnim_));
        g.DrawText(L"\u2715", closeRc_, Color::Lerp(sub, txt, closeAnim_), 11.0f, Weight::Medium, Align::Center, VAlign::Center);

        g.DrawText(msg_, {22.0f, 62.0f, w - 44.0f, h - 124.0f}, sub, 12.8f,
                   Weight::Regular, Align::Left, VAlign::Top, false, true, false);

        float btnH = 32.0f, btnY = h - 48.0f;
        float okW = std::max(96.0f, Engine::Get().MeasureTextWidth(okTxt_, 12.2f, Weight::SemiBold) + 30.0f);
        okRc_ = {w - 20.0f - okW, btnY, okW, btnH};

        Color okBg = Color::Lerp(accent, Color(std::min(1.0f, accent.r + 0.09f), std::min(1.0f, accent.g + 0.09f),
                                               std::min(1.0f, accent.b + 0.09f), 1.0f), okAnim_);
        g.FillRoundRect(okRc_, 5.0f, okBg);
        Color okText = (tone_ == DialogTone::Warning || tone_ == DialogTone::Info)
                     ? Color::FromHex(0x141312) : Color::FromHex(0xFAF8F5);
        g.DrawText(okTxt_, okRc_, okText, 12.2f, Weight::SemiBold, Align::Center, VAlign::Center);

        if (hasCancel_) {
            float cW = std::max(88.0f, Engine::Get().MeasureTextWidth(cancelTxt_, 12.2f, Weight::Medium) + 28.0f);
            cancelRc_ = {okRc_.x - 10.0f - cW, btnY, cW, btnH};
            g.FillRoundRect(cancelRc_, 5.0f, Color::Lerp(Color::FromHex(0x24221F), Color::FromHex(0x302D28), cancelAnim_));
            g.DrawRoundRect(cancelRc_, 5.0f, border, 1.0f);
            g.DrawText(cancelTxt_, cancelRc_, txt, 12.2f, Weight::Medium, Align::Center, VAlign::Center);
        } else {
            cancelRc_ = {};
        }
    }

    bool OnIsInteractiveCaptionPoint(float x, float y) const override { return closeRc_.Contains(x, y); }
    void OnMouseMove(float x, float y) override {
        int nh = okRc_.Contains(x, y) ? 1 : ((hasCancel_ && cancelRc_.Contains(x, y)) ? 2 : (closeRc_.Contains(x, y) ? 3 : 0));
        if (nh != hover_) { hover_ = nh; SetCursorHand(nh != 0); RequestAnimation(); }
    }
    void OnMouseLeave() override {
        if (hover_ != 0) { hover_ = 0; SetCursorHand(false); RequestAnimation(); }
        pressed_ = 0;
    }
    void OnMouseDown(float x, float y, int) override {
        pressed_ = okRc_.Contains(x, y) ? 1 : ((hasCancel_ && cancelRc_.Contains(x, y)) ? 2 : (closeRc_.Contains(x, y) ? 3 : 0));
    }
    void OnMouseUp(float x, float y, int) override {
        int p = pressed_; pressed_ = 0;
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
    float okAnim_ = 0.0f, cancelAnim_ = 0.0f, closeAnim_ = 0.0f;
};

} // namespace

void ShowMessageDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, DialogTone tone, const std::wstring& okLabel) {
    ModalDialogWindow dlg(title, message, okLabel, L"", tone, false);
    dlg.SetCaptionHeight(48.0f);
    dlg.SetUiScale(uiScale);
    if (dlg.Create(title, 448, 212, owner, false, false)) dlg.RunModal(owner);
}

bool ShowConfirmDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, const std::wstring& confirmLabel,
                       const std::wstring& cancelLabel, DialogTone tone) {
    ModalDialogWindow dlg(title, message, confirmLabel, cancelLabel, tone, true);
    dlg.SetCaptionHeight(48.0f);
    dlg.SetUiScale(uiScale);
    if (dlg.Create(title, 480, 248, owner, false, false)) return dlg.RunModal(owner) == 1;
    return false;
}

}} // namespace lch::ui
