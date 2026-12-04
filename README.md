# DownloadThat

A native Windows desktop download manager built around `yt-dlp`, written in C11 using Clay, Raylib, and SQLite.

## What it does

- Paste single links, multi-line URL batches, drag and drop `.txt` URL lists, or toggle clipboard watching to auto-queue copied links.
- Persists the queue and download archive in SQLite (`data/downloadthat.db`) so interrupted downloads recover on startup and duplicates are skipped.
- Supports per-site rules (quality preset, proxy override, cookies from file or browser, per-site concurrency) and a proxy pool with round-robin or failover cooldowns.
- Lets you inspect and pick exact `yt-dlp` video/audio streams for individual queued items.
- Includes search, site filtering, sorting, move-to-top priority, URL `.txt` export, and a searchable download history viewer.
- Stays running in the Windows system tray when minimized or closed, with live speed in the tray tooltip and optional quiet-hours or status-bar speed caps.
- Automatically downloads `yt-dlp`, `ffmpeg`, and `deno` into `bin/` on first run if they are missing.

## Building

Requires Windows 10/11, Visual Studio (MSVC C11 toolset), CMake 3.24+, and Ninja. `build.ps1` sets up the MSVC environment automatically:

```powershell
# GUI release build (no console window) + engine tests
.\build.ps1 -Config RelWithDebInfo -Test

# Debug build (keeps console output + CRT heap leak checks)
.\build.ps1 -Config Debug -Test
```

The built executable is written to `build\DownloadThat.exe`.

## Shortcuts

| Key | Action |
|---|---|
| `Ctrl+V` | Paste URLs from clipboard into queue |
| `Ctrl+F` | Focus queue search box |
| `Ctrl+,` | Toggle Settings |
| `Space` | Pause / resume / retry / open selected item |
| `Enter` | Open completed file in default media player |
| `Delete` | Remove selected inactive item |
| `R` | Retry all failed downloads |
| `Esc` | Close active popup / menu / settings |
