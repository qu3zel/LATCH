#include "lock_scanner.h"
#include <restartmanager.h>
#include <psapi.h>
#include <algorithm>
#include <map>

#ifdef _MSC_VER
#pragma comment(lib, "rstrtmgr.lib")
#pragma comment(lib, "psapi.lib")
#endif

namespace lch {

static const size_t kMaxFolderFiles = 2048;
static const size_t kMaxFolderDirs  = 1024;
static const int    kMaxFolderDepth = 32;
static const size_t kRmBatchSize    = 256;

bool IsCriticalProcessName(const std::wstring& exeName) {
    static const wchar_t* const kCrit[] = {
        L"System", L"Registry", L"smss.exe", L"csrss.exe", L"wininit.exe", L"services.exe",
        L"lsass.exe", L"LsaIso.exe", L"winlogon.exe", L"fontdrvhost.exe", L"dwm.exe",
        L"svchost.exe", L"sihost.exe", L"Memory Compression"
    };
    for (const wchar_t* c : kCrit)
        if (_wcsicmp(exeName.c_str(), c) == 0) return true;
    return false;
}

static void CollectFolderFiles(const std::wstring& dir, std::vector<std::wstring>& out,
                               bool& truncated, int depth, size_t& dirsVisited) {
    if (out.size() >= kMaxFolderFiles || depth > kMaxFolderDepth || dirsVisited >= kMaxFolderDirs) {
        truncated = true;
        return;
    }
    ++dirsVisited;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(PathJoin(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> subdirs;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        std::wstring full = PathJoin(dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            subdirs.push_back(full);
        } else {
            out.push_back(full);
            if (out.size() >= kMaxFolderFiles) { truncated = true; break; }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const auto& sd : subdirs) {
        if (out.size() >= kMaxFolderFiles || dirsVisited >= kMaxFolderDirs) { truncated = true; break; }
        CollectFolderFiles(sd, out, truncated, depth + 1, dirsVisited);
    }
}

static bool ProbeFileLocked(const std::wstring& path, bool isDir) {
    if (isDir) return false;
    HANDLE h = CreateFileW(path.c_str(), DELETE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return false;
    }
    DWORD err = GetLastError();
    return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION;
}

static void EnrichProcess(LockProcessInfo& info) {
    DWORD selfPid = GetCurrentProcessId();
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, info.pid);
    if (!hp) hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, info.pid);
    if (hp) {
        wchar_t pathBuf[MAX_PATH * 4];
        DWORD sz = MAX_PATH * 4;
        if (QueryFullProcessImageNameW(hp, 0, pathBuf, &sz) && sz > 0) {
            info.exePath.assign(pathBuf, sz);
            info.exeName = PathFileName(info.exePath);
        }
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof pmc;
        if (GetProcessMemoryInfo(hp, &pmc, sizeof pmc)) info.memoryBytes = pmc.WorkingSetSize;
        CloseHandle(hp);
    }
    if (info.exeName.empty() && !info.displayName.empty()) info.exeName = info.displayName;
    if (info.displayName.empty()) info.displayName = info.exeName.empty() ? (L"PID " + std::to_wstring(info.pid)) : info.exeName;

    bool allowedPid = (info.pid > 4 && info.pid != selfPid);
    if (!allowedPid || info.kind == LockerKind::CriticalSystem || IsCriticalProcessName(info.exeName)) {
        info.kind = LockerKind::CriticalSystem;
        info.canSafelyClose = false;
    } else if (_wcsicmp(info.exeName.c_str(), L"explorer.exe") == 0) {
        info.kind = LockerKind::Explorer;
        info.canSafelyClose = true;
    } else if (info.kind == LockerKind::Service) {
        info.canSafelyClose = true;
    } else {
        info.canSafelyClose = true;
    }
}

static LockerKind MapRmType(RM_APP_TYPE t) {
    switch (t) {
        case RmMainWindow:
        case RmOtherWindow:
        case RmConsole:
            return LockerKind::Application;
        case RmService:
            return LockerKind::Service;
        case RmExplorer:
            return LockerKind::Explorer;
        case RmCritical:
            return LockerKind::CriticalSystem;
        default:
            return LockerKind::Unknown;
    }
}

ScanResult ScanLocks(const std::wstring& rawPath) {
    LARGE_INTEGER t0{}, t1{}, freq{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    ScanResult res;
    res.targetPath = NormalizePath(rawPath);
    if (res.targetPath.empty() || !PathExists(res.targetPath)) {
        res.exists = false;
        res.error = L"Target path not found.";
        return res;
    }
    res.exists = true;
    res.isDirectory = DirExists(res.targetPath);

    std::vector<std::wstring> files;
    if (res.isDirectory) {
        size_t dirsVisited = 0;
        CollectFolderFiles(res.targetPath, files, res.scanTruncated, 0, dirsVisited);
    } else {
        files.push_back(res.targetPath);
        res.probeLocked = ProbeFileLocked(res.targetPath, false);
    }
    res.filesScanned = (uint32_t)files.size();

    std::map<DWORD, LockProcessInfo> byPid;
    DWORD selfPid = GetCurrentProcessId();

    for (size_t offset = 0; offset < files.size(); offset += kRmBatchSize) {
        size_t count = std::min(kRmBatchSize, files.size() - offset);
        std::vector<LPCWSTR> ptrs;
        ptrs.reserve(count);
        for (size_t i = 0; i < count; ++i) ptrs.push_back(files[offset + i].c_str());

        DWORD session = 0;
        WCHAR key[CCH_RM_SESSION_KEY + 1]{};
        if (RmStartSession(&session, 0, key) != ERROR_SUCCESS) {
            res.error = L"RmStartSession failed.";
            break;
        }
        DWORD r = RmRegisterResources(session, (UINT)ptrs.size(), ptrs.data(), 0, nullptr, 0, nullptr);
        if (r == ERROR_SUCCESS) {
            UINT needed = 0, procCount = 0;
            DWORD reason = RmRebootReasonNone;
            std::vector<RM_PROCESS_INFO> list;
            for (int attempt = 0; attempt < 4; ++attempt) {
                procCount = (UINT)list.size();
                r = RmGetList(session, &needed, &procCount, list.empty() ? nullptr : list.data(), &reason);
                if (r == ERROR_MORE_DATA && needed > 0) {
                    list.resize(needed + 8);
                    continue;
                }
                break;
            }
            if (r == ERROR_SUCCESS) {
                for (UINT i = 0; i < procCount; ++i) {
                    const RM_PROCESS_INFO& p = list[i];
                    if (p.Process.dwProcessId == 0 || p.Process.dwProcessId == selfPid) continue;
                    auto it = byPid.find(p.Process.dwProcessId);
                    if (it == byPid.end()) {
                        LockProcessInfo info;
                        info.pid = p.Process.dwProcessId;
                        info.startTime = p.Process.ProcessStartTime;
                        info.displayName = p.strAppName;
                        info.serviceName = p.strServiceShortName;
                        info.kind = MapRmType(p.ApplicationType);
                        info.restartable = (p.bRestartable != FALSE);
                        if (res.isDirectory && count == 1) info.lockedSample = PathFileName(files[offset]);
                        EnrichProcess(info);
                        byPid[info.pid] = std::move(info);
                    }
                }
            }
        }
        RmEndSession(session);
    }

    for (auto& kv : byPid) res.lockers.push_back(std::move(kv.second));
    std::sort(res.lockers.begin(), res.lockers.end(), [](const LockProcessInfo& a, const LockProcessInfo& b) {
        if (a.canSafelyClose != b.canSafelyClose) return a.canSafelyClose > b.canSafelyClose;
        return _wcsicmp(a.displayName.c_str(), b.displayName.c_str()) < 0;
    });

    QueryPerformanceCounter(&t1);
    res.durationMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    return res;
}

} // namespace lch
