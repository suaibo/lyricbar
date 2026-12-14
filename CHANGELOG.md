# Changelog

All notable changes to **LyricBar** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- Standard open-source community health files (`CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, `SECURITY.md`, `CHANGELOG.md`)
- GitHub Issue forms, Pull Request template, and Windows MinGW GitHub Actions CI workflow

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
