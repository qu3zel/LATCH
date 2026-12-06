#include "unlock_actions.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>

namespace lch {

namespace {

bool VerifyProcessIdentityAndSafety(HANDLE hp, const LockProcessInfo& proc) {
    // Check creation time if caller supplied a valid startTime (prevents PID-reuse TOCTOU)
    if (proc.startTime.dwLowDateTime != 0 || proc.startTime.dwHighDateTime != 0) {
        FILETIME ct{}, et{}, kt{}, ut{};
        if (!GetProcessTimes(hp, &ct, &et, &kt, &ut)) return false;
        if (ct.dwLowDateTime != proc.startTime.dwLowDateTime ||
            ct.dwHighDateTime != proc.startTime.dwHighDateTime) {
            return false;
        }
    }
    // Fail-closed: refuse if we cannot query the executable name
    wchar_t buf[MAX_PATH * 4];
    DWORD sz = MAX_PATH * 4;
    if (!QueryFullProcessImageNameW(hp, 0, buf, &sz) || sz == 0) return false;
    if (IsCriticalProcessName(PathFileName(std::wstring(buf, sz)))) return false;
    return true;
}

struct CloseEnumCtx {
    DWORD pid = 0;
    bool explorerOnlyFolders = false;
    int sent = 0;
};

BOOL CALLBACK EnumCloseProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<CloseEnumCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    if (ctx->explorerOnlyFolders) {
        wchar_t cls[64]{};
        if (GetClassNameW(hwnd, cls, 64) == 0 || _wcsicmp(cls, L"CabinetWClass") != 0) {
            return TRUE; // Never send WM_CLOSE to Progman / Shell_TrayWnd!
        }
    }
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    ++ctx->sent;
    return TRUE;
}

std::wstring KnownFolderNormalized(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p) return L"";
    std::wstring s = NormalizePath(p);
    CoTaskMemFree(p);
    return s;
}

} // namespace

CloseOutcome GracefulCloseProcess(const LockProcessInfo& proc, DWORD timeoutMs) {
    if (!proc.canSafelyClose || proc.kind == LockerKind::CriticalSystem ||
        proc.pid <= 4 || proc.pid == GetCurrentProcessId()) {
        return CloseOutcome::RefusedCritical;
    }
    HANDLE hp = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, proc.pid);
    if (!hp) {
        DWORD err = GetLastError();
        return err == ERROR_ACCESS_DENIED ? CloseOutcome::AccessDenied : CloseOutcome::NotFound;
    }
    if (!VerifyProcessIdentityAndSafety(hp, proc)) {
        CloseHandle(hp);
        return CloseOutcome::RefusedCritical;
    }
    CloseEnumCtx ctx{proc.pid, proc.kind == LockerKind::Explorer || _wcsicmp(proc.exeName.c_str(), L"explorer.exe") == 0, 0};
    EnumWindows(EnumCloseProc, reinterpret_cast<LPARAM>(&ctx));
    DWORD wait = ctx.sent > 0 ? WaitForSingleObject(hp, timeoutMs) : WAIT_TIMEOUT;
    CloseHandle(hp);
    return wait == WAIT_OBJECT_0 ? CloseOutcome::Closed : CloseOutcome::StillRunning;
}

int GracefulCloseAllProcesses(const std::vector<LockProcessInfo>& procs, DWORD timeoutMs) {
    std::vector<HANDLE> handles;
    for (const auto& proc : procs) {
        if (!proc.canSafelyClose || proc.kind == LockerKind::CriticalSystem ||
            proc.pid <= 4 || proc.pid == GetCurrentProcessId()) continue;
        HANDLE hp = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, proc.pid);
        if (!hp) continue;
        if (!VerifyProcessIdentityAndSafety(hp, proc)) {
            CloseHandle(hp);
            continue;
        }
        CloseEnumCtx ctx{proc.pid, proc.kind == LockerKind::Explorer || _wcsicmp(proc.exeName.c_str(), L"explorer.exe") == 0, 0};
        EnumWindows(EnumCloseProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.sent > 0 && handles.size() < MAXIMUM_WAIT_OBJECTS) {
            handles.push_back(hp);
        } else {
            CloseHandle(hp);
        }
    }
    if (handles.empty()) return 0;

    ULONGLONG deadline = GetTickCount64() + timeoutMs;
    int closed = 0;
    while (!handles.empty()) {
        ULONGLONG now = GetTickCount64();
        DWORD rem = now >= deadline ? 0 : (DWORD)(deadline - now);
        DWORD w = WaitForMultipleObjects((DWORD)handles.size(), handles.data(), FALSE, rem);
        if (w >= WAIT_OBJECT_0 && w < WAIT_OBJECT_0 + handles.size()) {
            size_t idx = (size_t)(w - WAIT_OBJECT_0);
            CloseHandle(handles[idx]);
            handles.erase(handles.begin() + (ptrdiff_t)idx);
            ++closed;
        } else {
            break;
        }
    }
    for (HANDLE h : handles) CloseHandle(h);
    return closed;
}

CloseOutcome ForceTerminateProcess(const LockProcessInfo& proc) {
    if (!proc.canSafelyClose || proc.kind == LockerKind::CriticalSystem ||
        proc.pid <= 4 || proc.pid == GetCurrentProcessId()) {
        return CloseOutcome::RefusedCritical;
    }
    HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, proc.pid);
    if (!hp) {
        DWORD err = GetLastError();
        return err == ERROR_ACCESS_DENIED ? CloseOutcome::AccessDenied : CloseOutcome::NotFound;
    }
    if (!VerifyProcessIdentityAndSafety(hp, proc)) {
        CloseHandle(hp);
        return CloseOutcome::RefusedCritical;
    }
    bool ok = TerminateProcess(hp, 1) != FALSE;
    if (ok) WaitForSingleObject(hp, 3000);
    CloseHandle(hp);
    return ok ? CloseOutcome::Closed : CloseOutcome::AccessDenied;
}

bool IsProtectedPath(const std::wstring& path) {
    std::wstring np = NormalizePath(path);
    if (np.empty()) return true;
    // Strip extended-length prefix for root checks
    std::wstring check = np;
    if (check.rfind(L"\\\\?\\", 0) == 0) check = check.substr(4);
    if (check.size() <= 3) return true; // X:\ or shorter
    if (check.size() == 2 && check[1] == L':') return true;
    // Block UNC server/share roots: \\server or \\server\share
    if (check.rfind(L"\\\\", 0) == 0) {
        size_t s1 = check.find(L'\\', 2);
        if (s1 == std::wstring::npos) return true;
        size_t s2 = check.find(L'\\', s1 + 1);
        if (s2 == std::wstring::npos) return true;
    }
    // Block canonical Windows system roots
    const KNOWNFOLDERID kProtected[] = {
        FOLDERID_Windows, FOLDERID_System, FOLDERID_SystemX86,
        FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86, FOLDERID_UserProfiles
    };
    for (const auto& fid : kProtected) {
        std::wstring kf = KnownFolderNormalized(fid);
        if (!kf.empty() && _wcsicmp(check.c_str(), kf.c_str()) == 0) return true;
    }
    return false;
}

bool MoveToRecycleBin(const std::wstring& path, std::wstring& error) {
    std::wstring np = NormalizePath(path);
    if (IsProtectedPath(np) || !PathExists(np)) { error = L"Invalid or protected target path."; return false; }
    std::wstring dbl = np;
    dbl.push_back(L'\0');
    dbl.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = dbl.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted) {
        error = L"Could not move to Recycle Bin (code " + std::to_wstring(rc) + L").";
        return false;
    }
    return true;
}

static bool DeleteTreeInternal(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(PathJoin(dir, L"*").c_str(), &fd);
    bool ok = true;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            std::wstring p = PathJoin(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                    if (!RemoveDirectoryW(p.c_str())) ok = false;
                } else {
                    if (!DeleteTreeInternal(p)) ok = false;
                }
            } else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (!DeleteFileW(p.c_str())) ok = false;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!RemoveDirectoryW(dir.c_str())) ok = false;
    return ok;
}

bool PermanentDeletePath(const std::wstring& path, std::wstring& error) {
    std::wstring np = NormalizePath(path);
    if (IsProtectedPath(np) || !PathExists(np)) { error = L"Invalid or protected path."; return false; }
    DWORD attrs = GetFileAttributesW(np.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) { error = L"Target not found."; return false; }
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        // Never recurse into top-level directory junctions or symlinks!
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            if (!RemoveDirectoryW(np.c_str())) {
                error = L"Could not remove directory link.";
                return false;
            }
            return true;
        }
        if (!DeleteTreeInternal(np)) {
            error = L"Some files in the folder are still locked or inaccessible.";
            return false;
        }
        return true;
    }
    SetFileAttributesW(np.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!DeleteFileW(np.c_str())) {
        error = L"File could not be deleted (still locked or access denied).";
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ HKCU Explorer Context Menu
static const wchar_t* kCtxKeys[2] = {
    L"Software\\Classes\\*\\shell\\LATCH_Inspect",
    L"Software\\Classes\\Directory\\shell\\LATCH_Inspect"
};

bool IsContextMenuInstalled() {
    for (const wchar_t* base : kCtxKeys) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, base, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
        RegCloseKey(k);
    }
    return true;
}

bool InstallContextMenu(const std::wstring& exePath, bool turkish) {
    std::wstring label = turkish ? L"LATCH ile Kilidi İncele" : L"Inspect Lock with LATCH";
    std::wstring cmd = L"\"" + exePath + L"\" \"%1\"";
    std::wstring icon = L"\"" + exePath + L"\",0";
    for (const wchar_t* base : kCtxKeys) {
        HKEY k = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, base, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) {
            UninstallContextMenu();
            return false;
        }
        bool ok = (RegSetValueExW(k, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(label.c_str()),
                                  (DWORD)((label.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS) &&
                  (RegSetValueExW(k, L"Icon", 0, REG_SZ, reinterpret_cast<const BYTE*>(icon.c_str()),
                                  (DWORD)((icon.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        HKEY ck = nullptr;
        if (ok && RegCreateKeyExW(k, L"command", 0, nullptr, 0, KEY_WRITE, nullptr, &ck, nullptr) == ERROR_SUCCESS) {
            ok = (RegSetValueExW(ck, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                                 (DWORD)((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
            RegCloseKey(ck);
        } else {
            ok = false;
        }
        RegCloseKey(k);
        if (!ok) {
            UninstallContextMenu();
            return false;
        }
    }
    return true;
}

bool UninstallContextMenu() {
    bool ok = true;
    for (const wchar_t* base : kCtxKeys) {
        LSTATUS st = RegDeleteTreeW(HKEY_CURRENT_USER, base);
        if (st != ERROR_SUCCESS && st != ERROR_FILE_NOT_FOUND) ok = false;
    }
    return ok;
}

// ------------------------------------------------------------------ Shell pickers & helpers
static bool ItemPath(IShellItem* item, std::wstring& out) {
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return false;
    out = p;
    CoTaskMemFree(p);
    return true;
}

bool PickTargetFile(HWND owner, std::wstring& out, const std::wstring& title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) { ok = ItemPath(it, out); it->Release(); }
    }
    dlg->Release();
    return ok;
}

bool PickTargetFolder(HWND owner, std::wstring& out, const std::wstring& title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) { ok = ItemPath(it, out); it->Release(); }
    }
    dlg->Release();
    return ok;
}

void RevealInExplorer(const std::wstring& path) {
    if (path.empty()) return;
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
    if (pidl) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
        return;
    }
    ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) { CloseClipboard(); return false; }
    void* dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); CloseClipboard(); return false; }
    memcpy(dst, text.c_str(), bytes);
    GlobalUnlock(mem);
    bool ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
    if (!ok) GlobalFree(mem);
    CloseClipboard();
    return ok;
}

} // namespace lch
