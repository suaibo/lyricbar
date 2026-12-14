# Changelog

All notable changes to **LyricBar** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.1] - 2026-12-14

### Fixed
- **Taskbar click flicker**: Embedded the widget directly as a `WS_CHILD | WS_EX_LAYERED` child of `Shell_TrayWnd` (with `TaskbarCreated` auto-reattach), so clicking anywhere on the taskbar or pinned apps no longer hides or flashes the lyrics
- **Menu-open freeze**: Routed `WM_TIMER` directly through `TaskbarWindow::wndProc`, keeping lyrics animating smoothly even while the tray/right-click context menu is open
- **Repeat shorthand (`(X4)`)**: Automatically strips trailing repeat-count tags like `(X4)`, `(x2)`, `(×3)`, `（X4）` from lyrics and translations, expanding multi-second LRC repeats into evenly timed repeated lines

### Added
- Custom multi-resolution Windows application icon (`assets/lyricbar.ico`, 16px–256px) embedded into `LyricBar.exe` and loaded natively by the system tray
- Embedded Windows `VERSIONINFO` metadata and `asInvoker` `trustInfo` manifest to reduce false heuristic security warnings
- Standard open-source community health files, GitHub Issue/PR templates, and automated Windows CI / Release workflows

## [0.1.0] - 2026-12-14

### Added
- Native C++20 + Direct2D / DirectWrite / WIC Windows 11 taskbar lyrics renderer with feathered word-by-word karaoke sweep and bilingual translation layout
- Spotify-first automatic connection via Windows SMTC `GetSessions()` priority, Spotify desktop window title fallback, and hybrid local timeline clock
- Optional Spotify Web API (`sp_dc` + TOTP) millisecond-exact sync and official lyrics fallback
- Multi-source lyric fetcher (NetEase YRC/LRC + translation, QQ Music LRC + translation, LRCLIB) with local disk cache
- System tray icon, rich context menu, `Alt+Drag` repositioning, mouse-wheel offset tuning, Light/Dark taskbar adaptation, and Demo Preview mode

### Performance
- Adaptive frame pacing (60fps transitions / 30fps karaoke / 4Hz paused / 2Hz idle) with visual-fingerprint dirty-frame skipping
- Cached DirectWrite layouts, reused Direct2D brushes, WIC Fant 96×96 cover downscaling, zero-copy DIB rendering, and working-set trimming (~8.4 MB private RAM / 0.00% CPU idle; ~10.8 MB / ~0.13% CPU active karaoke)
