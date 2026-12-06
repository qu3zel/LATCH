// LATCH — entry point (GUI, Explorer target arg, headless --check / --unlock / --selftest / --render-preview).
#include "core/common.h"
#include "core/i18n.h"
#include "core/lock_scanner.h"
#include "core/unlock_actions.h"
#include "core/selftest.h"
#include "ui/d2d_renderer.h"
#include "ui/main_window.h"
#include <shellapi.h>
#include <cstdio>

namespace {

void WriteCliOut(const std::string& text) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        if (GetConsoleMode(hOut, &mode)) {
            std::wstring w = lch::FromUtf8(text);
            DWORD written = 0;
            WriteConsoleW(hOut, w.c_str(), (DWORD)w.size(), &written, nullptr);
            return;
        }
        DWORD type = GetFileType(hOut);
        if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) {
            DWORD written = 0;
            WriteFile(hOut, text.data(), (DWORD)text.size(), &written, nullptr);
            return;
        }
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        HANDLE hCon = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hCon != INVALID_HANDLE_VALUE) {
            std::wstring w = lch::FromUtf8(text);
            DWORD written = 0;
            WriteConsoleW(hCon, w.c_str(), (DWORD)w.size(), &written, nullptr);
            CloseHandle(hCon);
        }
        FreeConsole();
    }
}

void PrintUsage() {
    WriteCliOut(
        "LATCH — Native Windows File Lock Inspector & Unlocker\n"
        "Usage:\n"
        "  LATCH.exe [path]                    Open GUI (optionally inspecting path)\n"
        "  LATCH.exe --check <path>            Check locks (exit 0=unlocked, 1=locked, 2=missing)\n"
        "  LATCH.exe --unlock <path>           Gracefully close non-critical locking apps\n"
        "  LATCH.exe --selftest <dir>          Run automated self-test suite\n"
        "  LATCH.exe --render-preview <png>    Render Direct2D preview screenshot\n");
}

int RunCheckCli(const std::wstring& path, bool unlock) {
    auto res = lch::ScanLocks(path);
    std::string out;
    if (!res.exists) {
        out = "[LATCH] Target not found: " + lch::ToUtf8(res.targetPath) + "\n";
        WriteCliOut(out);
        return 2;
    }
    out += "[LATCH] Target: " + lch::ToUtf8(res.targetPath) + "\n";
    out += "[LATCH] Files scanned: " + std::to_string(res.filesScanned) + "\n";
    out += "[LATCH] Locking processes: " + std::to_string(res.lockers.size()) + "\n";
    for (const auto& p : res.lockers) {
        out += "  - " + lch::ToUtf8(p.exeName) + " (PID " + std::to_string(p.pid) + ") " +
               lch::ToUtf8(p.displayName) + (p.canSafelyClose ? "" : " [CRITICAL-PROTECTED]") + "\n";
    }
    if (unlock && !res.lockers.empty()) {
        int closed = lch::GracefulCloseAllProcesses(res.lockers, 2200);
        out += "[LATCH] Gracefully closed: " + std::to_string(closed) + "\n";
        res = lch::ScanLocks(path);
    }
    WriteCliOut(out);
    return (res.lockers.empty() && !res.probeLocked) ? 0 : 1;
}

int RunHoldLockHelper(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 1;
    Sleep(15000);
    CloseHandle(h);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int nCmdShow) {
    lch::ui::Engine::Get().EnablePerMonitorDpi();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring targetPath;

    if (argv && argc >= 2) {
        std::wstring arg1 = argv[1];
        if (arg1 == L"--selftest") {
            std::wstring outDir = (argc >= 3) ? argv[2] : L".";
            int rc = lch::RunSelfTest(outDir);
            LocalFree(argv);
            lch::ui::Engine::Get().Shutdown();
            return rc;
        }
        if (arg1 == L"--hold-lock") {
            int rc = (argc >= 3) ? RunHoldLockHelper(argv[2]) : 2;
            LocalFree(argv);
            return rc;
        }
        if (arg1 == L"--render-preview") {
            bool ok = (argc >= 3) && lch::ui::MainWindow::RenderDemoPreview(argv[2]);
            LocalFree(argv);
            lch::ui::Engine::Get().Shutdown();
            return ok ? 0 : 2;
        }
        if (arg1 == L"--check" || arg1 == L"--unlock") {
            if (argc < 3) {
                PrintUsage();
                LocalFree(argv);
                return 2;
            }
            int rc = RunCheckCli(argv[2], arg1 == L"--unlock");
            LocalFree(argv);
            return rc;
        }
        if (arg1 == L"--help" || arg1 == L"-h" || arg1 == L"/?") {
            PrintUsage();
            LocalFree(argv);
            return 0;
        }
        if (arg1.rfind(L"--", 0) == 0) {
            WriteCliOut("[LATCH] Unknown option: " + lch::ToUtf8(arg1) + "\n");
            PrintUsage();
            LocalFree(argv);
            return 2;
        }
        targetPath = arg1;
    }
    if (argv) LocalFree(argv);

    if (!lch::ui::Engine::Get().Init()) return 1;

    // Scope MainWindow so all WIC/Direct2D resources release BEFORE Engine::Shutdown() / CoUninitialize()!
    {
        lch::ui::MainWindow win(targetPath);
        if (!win.Create(L"LATCH — File Lock Inspector", 1040, 660, nullptr, true, true)) {
            lch::ui::Engine::Get().Shutdown();
            return 1;
        }
        win.Initialize();
        win.Show(nCmdShow);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    lch::ui::Engine::Get().Shutdown();
    return 0;
}
