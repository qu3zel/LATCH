// LATCH — custom Direct2D Noir Forge themed modal dialogs.
#pragma once
#include "d2d_renderer.h"

namespace lch { namespace ui {

enum class DialogTone { Info, Success, Warning, Danger };

// Shows a themed informational modal dialog with a single OK button.
void ShowMessageDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, DialogTone tone = DialogTone::Info,
                       const std::wstring& okLabel = L"OK");

// Shows a themed confirmation modal dialog; returns true if confirmed.
bool ShowConfirmDialog(HWND owner, float uiScale, const std::wstring& title,
                       const std::wstring& message, const std::wstring& confirmLabel,
                       const std::wstring& cancelLabel, DialogTone tone = DialogTone::Warning);

}} // namespace lch::ui
