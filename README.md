<p align="center">
  <img src="docs/preview.png" alt="LATCH — Native Windows File Lock Inspector & Unlocker" width="880" />
</p>

<h1 align="center">LATCH</h1>

<p align="center">
  <strong>Native Windows File Lock Inspector &amp; Unlocker</strong><br/>
  Instantly see which process is holding your file or folder, close it safely, and reclaim your file — in a single ~670 KB C++17 / Direct2D executable with zero external dependencies.
</p>

<p align="center">
  <a href="https://github.com/qu3zel/LATCH/releases/latest"><img src="https://img.shields.io/github/v/release/qu3zel/LATCH?style=flat-square&color=f59e0b" alt="Latest Release"/></a>
  <img src="https://img.shields.io/badge/C%2B%2B17-Win32%20%2B%20Direct2D-181d29?style=flat-square&logo=cplusplus&logoColor=f59e0b" alt="C++17 Direct2D"/>
  <img src="https://img.shields.io/badge/Dependencies-Zero-22c55e?style=flat-square" alt="Zero Dependencies"/>
  <img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011-38bdf8?style=flat-square" alt="Windows 10/11"/>
</p>

---

## Why LATCH?

Every Windows user has hit the frustrating wall:
> *"The action can't be completed because the file is open in another program."*

Windows won't tell you **which** process holds the lock, especially inside nested folders. **LATCH** queries the native **Windows Restart Manager API (`rstrtmgr.dll`)** plus an exclusive handle probe to pinpoint every locking application or service in milliseconds — without kernel drivers, bloat, Electron, or administrator prompts.

## Key Features

- **Instant File & Recursive Folder Scan:** Uses `RmStartSession` / `RmRegisterResources` / `RmGetList` to identify every locking process (up to 256 files per folder sweep) with real extracted app icons, PID, working-set RAM, executable path, and process type badges (`APP`, `SERVICE`, `EXPLORER`, `CRITICAL SYSTEM`).
- **Safe-First Unlocking:**
  - **Graceful Close (`WM_CLOSE`)** asks the locking app to close cleanly so it can prompt for unsaved work.
  - **Force Kill (`TerminateProcess`)** with a themed confirmation modal for frozen processes.
  - **Critical System Guard** automatically blocks termination of protected Windows processes (`System`, `csrss.exe`, `lsass.exe`, `wininit.exe`, `smss.exe`, `services.exe`, `dwm.exe`, etc.).
- **Post-Unlock File Actions:** Move the unlocked file/folder safely to the **Windows Recycle Bin** (`FOF_ALLOWUNDO`) or **Delete Permanently** (with drive-root protection and confirmation).
- **One-Click Explorer Right-Click Menu (No Admin Needed):** Registers directly under `HKCU\Software\Classes\*\shell\LATCH` and `Directory\shell\LATCH` so you can right-click any stubborn file or folder in File Explorer.
- **Drag & Drop + Live Watch:** Drop files/folders directly onto the window, browse recent targets, and watch locks disappear in real time with 1.5s auto-refresh.
- **Swiss Machined Direct2D UI & Monitor-Hz Smoothness:** Warm charcoal tungsten & signal vermilion precision engineering workbench (full-width target path well, structured monospace PID/RAM process ledger, grounded bottom action dock), Per-Monitor V2 DPI scaling (**80%–130%**), instant **Turkish / English (`TR`/`EN`)** toggle, true **DWM VSync monitor-Hz synced animations** (adapting automatically to 60–360 Hz displays and idling at 0% CPU), custom modal dialogs, and a 4-step interactive Quick Tour (`?`).
- **Scriptable Headless CLI:**
  ```powershell
  LATCH.exe "C:\path\to\locked_file.zip"    # Open GUI directly on target
  LATCH.exe --check "C:\path\to\file"       # Exit 0 = unlocked, 1 = locked, 2 = missing
  LATCH.exe --unlock "C:\path\to\file"      # Gracefully close non-critical locking apps
  LATCH.exe --selftest build                # Run full end-to-end automated self-test suite
  ```

## Download

Grab the standalone portable binary from [**Releases**](https://github.com/qu3zel/LATCH/releases/latest) — no installer, no runtime required.

## Building from Source

Requires either **MSVC (Visual Studio Build Tools)** or **MinGW-w64 (`g++` + `windres`)**:

```bat
build.bat          :: Builds standalone build\LATCH.exe
build.bat test     :: Builds and runs the end-to-end --selftest suite
```

Or with CMake:

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

## Architecture & Master Prompt

- Want to study or recreate LATCH from scratch? See the complete standalone specification in [`PROMPT.md`](PROMPT.md).
- Zero third-party libraries: links strictly against standard Windows system DLLs (`d2d1`, `dwrite`, `dwmapi`, `windowscodecs`, `ole32`, `shell32`, `rstrtmgr`, `psapi`, `advapi32`, `user32`, `gdi32`, `kernel32`) and UCRT.

## License

MIT License — feel free to use, modify, and distribute.
