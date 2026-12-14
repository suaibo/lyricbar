# Contributing to LyricBar

Thank you for your interest in contributing to **LyricBar**! Every bug report, feature idea, and pull request helps keep LyricBar fast, reliable, and crisp.

## Development Setup

### Prerequisites
- Windows 10 / 11 (x64)
- CMake 3.20+
- MinGW-w64 (GCC 13+ UCRT)

### Build & Test
```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
.\build\lyricbar_tests.exe
.\build\LyricBar.exe --demo
```

## Guidelines

- **Stay lightweight**: Avoid adding heavy third-party runtimes or dependencies. Prefer native Win32 / Direct2D / DirectWrite / WIC / WinHTTP APIs.
- **Protect CPU & RAM**: Cache D2D/DWrite resources, avoid unnecessary per-frame allocations, and preserve adaptive frame pacing.
- **Commit style**: Use clear Conventional Commit prefixes (`feat:`, `fix:`, `perf:`, `docs:`, `refactor:`, `chore:`).
- **Tests**: Add or update unit tests in `tests/` whenever modifying parsers, utilities, or matching logic, and verify `lyricbar_tests.exe` passes.
- **Never commit secrets**: Never include personal `sp_dc` cookies, local `config.json`, or `build/` artifacts in commits or PRs.

## Pull Request Process

1. Fork the repository and create a feature branch from `main`.
2. Make focused, well-tested changes.
3. Verify the Release build and unit tests pass locally (and CI passes on GitHub).
4. Open a Pull Request describing the motivation, changes, and screenshots if UI-related.
