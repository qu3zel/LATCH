// LATCH — Windows Restart Manager file & folder lock scanner.
#pragma once
#include "common.h"

namespace lch {

enum class LockerKind {
    Application,
    Service,
    Explorer,
    CriticalSystem,
    Unknown
};

struct LockProcessInfo {
    DWORD pid = 0;
    FILETIME startTime{};
    std::wstring displayName;   // friendly app/service name from Restart Manager
    std::wstring serviceName;   // non-empty if Windows service
    std::wstring exeName;       // e.g. "Code.exe"
    std::wstring exePath;       // full executable path if queryable
    uint64_t memoryBytes = 0;   // working set bytes
    LockerKind kind = LockerKind::Application;
    bool restartable = false;
    bool canSafelyClose = true; // false for critical system processes
    std::wstring lockedSample;  // first locked file inside a folder target (for context)
};

struct ScanResult {
    std::wstring targetPath;
    bool exists = false;
    bool isDirectory = false;
    bool probeLocked = false;       // true if DELETE/exclusive probe indicates lock
    uint32_t filesScanned = 0;
    bool scanTruncated = false;     // true if folder exceeded file batch cap
    double durationMs = 0.0;
    std::vector<LockProcessInfo> lockers;
    std::wstring error;
};

// Returns true if the process name is a protected Windows critical process (never auto-kill).
bool IsCriticalProcessName(const std::wstring& exeName);

// Scans a file or folder (recursively) using the Windows Restart Manager API.
ScanResult ScanLocks(const std::wstring& path);

} // namespace lch
