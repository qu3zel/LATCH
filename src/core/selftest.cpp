// LATCH — end-to-end automated self-test suite (real child-process lock detection & unlock).
#include "selftest.h"
#include "json.h"
#include "i18n.h"
#include "lock_scanner.h"
#include "unlock_actions.h"
#include "../ui/d2d_renderer.h"
#include "../ui/main_window.h"
#include <sstream>
#include <cmath>

namespace lch {

namespace {

struct TestRunner {
    int passed = 0;
    int failed = 0;
    std::string log;

    void Check(bool cond, const char* name, const std::string& detail = "") {
        if (cond) {
            ++passed;
            log += std::string("[PASS] ") + name + "\n";
        } else {
            ++failed;
            log += std::string("[FAIL] ") + name + (detail.empty() ? "" : (" — " + detail)) + "\n";
        }
    }
};

} // namespace

int RunSelfTest(const std::wstring& reportDir) {
    TestRunner t;
    CreateDirectoryTree(reportDir);

    // 1. JSON round-trip, unicode, overflow protection
    {
        Json j = Json::Object();
        j["lang"] = std::wstring(L"Türkçe");
        j["scale"] = 1.2;
        j["flag"] = true;
        j["big"] = (uint64_t)9007199254740991ULL;
        j["port"] = 4242;
        Json arr = Json::Array();
        arr.Push(Json(std::wstring(L"C:\\Test\\Dosya ÖÇŞİĞÜ.txt")));
        j["arr"] = arr;
        std::string dumped = j.Dump(false);
        Json parsed;
        t.Check(Json::Parse(dumped, parsed), "json_roundtrip_parse");
        t.Check(parsed.Get("lang").AsWString() == L"Türkçe", "json_turkish_unicode");
        t.Check(parsed.Get("arr").At(0).AsWString() == L"C:\\Test\\Dosya ÖÇŞİĞÜ.txt", "json_array_unicode");
        t.Check(parsed.Get("port").AsInt() == 4242, "json_int_exact");
        t.Check(parsed.Get("big").AsInt(-7) == -7, "json_int_overflow_guard");
        Json bad;
        t.Check(!Json::Parse("{invalid", bad), "json_reject_malformed");
    }

    // 2. ClampUiScale edge cases (NaN, Inf, bounds)
    {
        t.Check(fabsf(ClampUiScale(NAN) - 1.0f) < 0.001f, "scale_clamp_nan");
        t.Check(fabsf(ClampUiScale(INFINITY) - 1.0f) < 0.001f, "scale_clamp_inf");
        t.Check(fabsf(ClampUiScale(0.2f) - 0.80f) < 0.001f, "scale_clamp_min");
        t.Check(fabsf(ClampUiScale(3.5f) - 1.30f) < 0.001f, "scale_clamp_max");
        t.Check(fabsf(ClampUiScale(1.1f) - 1.10f) < 0.001f, "scale_clamp_valid");
    }

    // 3. Critical system process guard
    {
        t.Check(IsCriticalProcessName(L"csrss.exe"), "critical_guard_csrss");
        t.Check(IsCriticalProcessName(L"LSASS.EXE"), "critical_guard_lsass_case");
        t.Check(IsCriticalProcessName(L"wininit.exe"), "critical_guard_wininit");
        t.Check(IsCriticalProcessName(L"svchost.exe"), "critical_guard_svchost");
        t.Check(IsCriticalProcessName(L"System"), "critical_guard_system");
        t.Check(!IsCriticalProcessName(L"notepad.exe"), "critical_guard_allows_notepad");
        t.Check(!IsCriticalProcessName(L"Code.exe"), "critical_guard_allows_vscode");
        LockProcessInfo crit;
        crit.pid = 4;
        crit.exeName = L"System";
        crit.canSafelyClose = false;
        t.Check(ForceTerminateProcess(crit) == CloseOutcome::RefusedCritical, "force_terminate_refuses_critical");
    }

    // 4. Protected path guard refuses drive roots, UNC roots, and Windows directory
    {
        std::wstring err;
        t.Check(IsProtectedPath(L"C:\\"), "protected_drive_root");
        t.Check(IsProtectedPath(L"\\\\server\\share"), "protected_unc_share_root");
        t.Check(IsProtectedPath(L"C:\\Windows"), "protected_windows_dir");
        t.Check(!PermanentDeletePath(L"C:\\", err), "delete_refuses_drive_root");
    }

    // 5. Real end-to-end file lock test using a real child process (`LATCH.exe --hold-lock <file>`)
    {
        std::wstring testDir = PathJoin(GetTempDir(), L"LATCH_selftest_" + std::to_wstring(GetCurrentProcessId()));
        CreateDirectoryTree(testDir);
        std::wstring lockedFile = PathJoin(testDir, L"locked_target.dat");
        const char payload[] = "LATCH lock verification payload";
        t.Check(WriteWholeFile(lockedFile, payload, sizeof(payload)), "create_temp_target_file");

        // Unlocked scan should report 0 lockers and exists == true
        ScanResult r0 = ScanLocks(lockedFile);
        t.Check(r0.exists && !r0.isDirectory && r0.lockers.empty() && !r0.probeLocked, "scan_unlocked_file_clean");

        // Spawn child LATCH.exe --hold-lock "<lockedFile>"
        std::wstring cmd = L"\"" + GetSelfPath() + L"\" --hold-lock \"" + lockedFile + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        BOOL spawned = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                                      CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        t.Check(spawned == TRUE, "spawn_locker_child_process");

        if (spawned) {
            // Wait up to 2s for child to open exclusive handle
            bool detected = false;
            ScanResult r1;
            for (int attempt = 0; attempt < 20; ++attempt) {
                Sleep(100);
                r1 = ScanLocks(lockedFile);
                for (const auto& lp : r1.lockers) {
                    if (lp.pid == pi.dwProcessId) { detected = true; break; }
                }
                if (detected) break;
            }
            t.Check(detected, "restart_manager_detects_child_lock",
                    "lockers=" + std::to_string(r1.lockers.size()));
            t.Check(r1.probeLocked, "exclusive_probe_detects_lock");

            // Folder recursive scan should also detect the locked file inside testDir
            ScanResult rDir = ScanLocks(testDir);
            bool detectedInDir = false;
            for (const auto& lp : rDir.lockers) {
                if (lp.pid == pi.dwProcessId) { detectedInDir = true; break; }
            }
            t.Check(rDir.isDirectory && detectedInDir, "recursive_folder_scan_detects_lock");

            // Force terminate our own test child via ForceTerminateProcess
            LockProcessInfo targetProc;
            targetProc.pid = pi.dwProcessId;
            targetProc.exeName = L"LATCH.exe";
            targetProc.canSafelyClose = true;
            auto killRes = ForceTerminateProcess(targetProc);
            t.Check(killRes == CloseOutcome::Closed, "force_terminate_unlocks_child");

            WaitForSingleObject(pi.hProcess, 2000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);

            // Re-scan: must now be completely unlocked
            ScanResult r2 = ScanLocks(lockedFile);
            t.Check(r2.lockers.empty() && !r2.probeLocked, "rescan_after_kill_is_unlocked");
        }

        // Permanent delete of unlocked test directory
        std::wstring delErr;
        t.Check(PermanentDeletePath(testDir, delErr) && !DirExists(testDir), "permanent_delete_cleans_test_dir",
                ToUtf8(delErr));
    }

    // 6. Explorer HKCU context menu register / query / unregister (preserving prior state)
    {
        bool wasInstalled = IsContextMenuInstalled();
        t.Check(InstallContextMenu(GetSelfPath(), false), "context_menu_install");
        t.Check(IsContextMenuInstalled(), "context_menu_detected_installed");
        t.Check(UninstallContextMenu(), "context_menu_uninstall");
        t.Check(!IsContextMenuInstalled(), "context_menu_detected_removed");
        if (wasInstalled) InstallContextMenu(GetSelfPath(), DetectSystemLang() == Lang::Tr);
    }

    // 7. Monitor Hz query & frame-rate-independent animation spring verification
    {
        float hz = ui::QueryMonitorRefreshHz(nullptr);
        t.Check(hz >= 30.0f && hz <= 360.0f, "monitor_refresh_hz_valid");
        float v60 = 0.0f, v240 = 0.0f;
        for (int i = 0; i < 6; ++i) ui::StepApproach(v60, 1.0f, 1.0f / 60.0f, 0.06f);
        for (int i = 0; i < 24; ++i) ui::StepApproach(v240, 1.0f, 1.0f / 240.0f, 0.06f);
        t.Check(fabsf(v60 - v240) < 0.005f, "animation_hz_invariance_60_vs_240");
    }

    // 8. Offscreen Direct2D preview rendering test
    {
        std::wstring tmpPng = PathJoin(reportDir, L"_selftest_preview.png");
        bool rendered = ui::MainWindow::RenderDemoPreview(tmpPng);
        std::vector<uint8_t> bytes;
        bool validPng = rendered && ReadWholeFile(tmpPng, bytes) && bytes.size() > 8000 &&
                        bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G';
        t.Check(validPng, "d2d_offscreen_preview_png");
        DeleteFileW(tmpPng.c_str());
    }

    std::string header = "LATCH Self-Test Report\n======================\nPassed: " +
                         std::to_string(t.passed) + "  Failed: " + std::to_string(t.failed) + "\n\n";
    std::string full = header + t.log;
    WriteWholeFile(PathJoin(reportDir, L"selftest_report.txt"), full.data(), full.size());
    return t.failed == 0 ? 0 : 1;
}

} // namespace lch
