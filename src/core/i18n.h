// LATCH — bilingual TR / EN localization and atomic persisted user settings.
#pragma once
#include "common.h"
#include "json.h"
#include <shlobj.h>
#include <cmath>
#include <algorithm>

namespace lch {

enum class Lang { Tr, En };

inline Lang DetectSystemLang() {
    LANGID id = GetUserDefaultUILanguage();
    return PRIMARYLANGID(id) == LANG_TURKISH ? Lang::Tr : Lang::En;
}

inline Lang ResolveLang(const std::wstring& code) {
    if (_wcsicmp(code.c_str(), L"tr") == 0) return Lang::Tr;
    if (_wcsicmp(code.c_str(), L"en") == 0) return Lang::En;
    return DetectSystemLang();
}

inline const wchar_t* T(Lang l, const wchar_t* tr, const wchar_t* en) {
    return l == Lang::Tr ? tr : en;
}

inline float ClampUiScale(float s) {
    if (!std::isfinite(s)) return 1.0f;
    if (s < 0.80f) return 0.80f;
    if (s > 1.30f) return 1.30f;
    return s;
}

struct LatchSettings {
    std::wstring language = L"auto";   // "auto", "tr", "en"
    float uiScale = 1.0f;              // 0.80 .. 1.30
    bool tutorialSeen = false;
    bool autoRefresh = true;
    std::vector<std::wstring> recentPaths;
};

inline std::wstring SettingsPath() {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        std::wstring base(p);
        CoTaskMemFree(p);
        return PathJoin(PathJoin(base, L"LATCH"), L"settings.json");
    }
    return PathJoin(PathJoin(GetTempDir(), L"LATCH"), L"settings.json");
}

inline LatchSettings LoadSettings() {
    LatchSettings st;
    std::vector<uint8_t> buf;
    if (!ReadWholeFile(SettingsPath(), buf)) return st;
    Json j;
    if (!Json::Parse(std::string(buf.begin(), buf.end()), j)) return st;
    std::wstring pref = j.Get("language").AsWString(L"auto");
    if (_wcsicmp(pref.c_str(), L"tr") == 0) st.language = L"tr";
    else if (_wcsicmp(pref.c_str(), L"en") == 0) st.language = L"en";
    else st.language = L"auto";
    st.uiScale = ClampUiScale((float)j.Get("uiScale").AsNumber(1.0));
    st.tutorialSeen = j.Get("tutorialSeen").AsBool(false);
    st.autoRefresh = j.Get("autoRefresh").AsBool(true);
    const Json& rec = j.Get("recentPaths");
    if (rec.IsArray()) {
        for (size_t i = 0; i < rec.Size() && st.recentPaths.size() < 8; ++i) {
            std::wstring p = rec.At(i).AsWString();
            if (!p.empty()) st.recentPaths.push_back(p);
        }
    }
    return st;
}

inline void SaveSettings(const LatchSettings& st) {
    std::wstring p = SettingsPath();
    CreateDirectoryTree(PathParent(p));
    Json j = Json::Object();
    j["language"] = st.language;
    j["uiScale"] = Json((double)ClampUiScale(st.uiScale));
    j["tutorialSeen"] = st.tutorialSeen;
    j["autoRefresh"] = st.autoRefresh;
    Json rec = Json::Array();
    for (size_t i = 0; i < st.recentPaths.size() && i < 8; ++i) rec.Push(Json(st.recentPaths[i]));
    j["recentPaths"] = rec;
    std::string s = j.Dump(true);
    std::wstring tmp = p + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if (WriteWholeFile(tmp, s.data(), s.size())) {
        if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
        }
    }
}

inline void AddRecentPath(LatchSettings& st, const std::wstring& path) {
    if (path.empty()) return;
    st.recentPaths.erase(std::remove_if(st.recentPaths.begin(), st.recentPaths.end(), [&](const std::wstring& s) {
        return _wcsicmp(s.c_str(), path.c_str()) == 0;
    }), st.recentPaths.end());
    st.recentPaths.insert(st.recentPaths.begin(), path);
    if (st.recentPaths.size() > 8) st.recentPaths.resize(8);
    SaveSettings(st);
}

} // namespace lch
