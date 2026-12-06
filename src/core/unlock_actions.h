// LATCH — safe process closing, termination, Recycle Bin / delete, Explorer context menu & shell dialogs.
#pragma once
#include "lock_scanner.h"

namespace lch {

enum class CloseOutcome { Closed, StillRunning, RefusedCritical, AccessDenied, NotFound };

// Verifies target process identity (PID + startTime) and sends WM_CLOSE to visible top-level windows.
CloseOutcome GracefulCloseProcess(const LockProcessInfo& proc, DWORD timeoutMs = 2500);

// Posts WM_CLOSE to all non-critical processes and waits concurrently (avoids N*timeout UI freeze).
int GracefulCloseAllProcesses(const std::vector<LockProcessInfo>& procs, DWORD timeoutMs = 2200);

// Terminates a non-critical process via TerminateProcess (verifies PID + startTime, refuses critical processes).
CloseOutcome ForceTerminateProcess(const LockProcessInfo& proc);

// Returns true if `path` is a drive root, UNC share root, or canonical Windows system folder.
bool IsProtectedPath(const std::wstring& path);

// Moves a file or folder to the Windows Recycle Bin (undoable).
bool MoveToRecycleBin(const std::wstring& path, std::wstring& error);

// Permanently deletes a file or directory tree (refuses protected paths; unlinks junctions safely).
bool PermanentDeletePath(const std::wstring& path, std::wstring& error);

// Explorer right-click context menu registration in HKCU (no admin required).
bool IsContextMenuInstalled();
bool InstallContextMenu(const std::wstring& exePath, bool turkish);
bool UninstallContextMenu();

// Shell helpers.
bool PickTargetFile(HWND owner, std::wstring& out, const std::wstring& title);
bool PickTargetFolder(HWND owner, std::wstring& out, const std::wstring& title);
void RevealInExplorer(const std::wstring& path);
bool CopyTextToClipboard(HWND owner, const std::wstring& text);

} // namespace lch
