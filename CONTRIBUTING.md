# Contributing to Score Scan Editor

- **Language & Standards:** C++20 (`CMAKE_CXX_STANDARD 20`), zero Qt, zero GPLv3 code copied from external scanners.
- **UI/UX Guideline:** Follow `Gauderio Tools` conventions (`guik::AppWindowShell`, `CustomStandard` `TitleBar`, `#22C55E` emerald green accent / `HarmonicWaves`, `348.0f` right Inspector, `DarkStudio` / `LightDaylight` OKLab fades, embedded `pt-BR` and `en-US` locales, `0%` idle CPU loop).
- **MinGW Shared Library Rule:** Keep `*_EXPORT` macros empty on MinGW and `SSS_STATIC`; use `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON`.
- **Testing:** Run `scripts/build.ps1 -Preset windows-clang-release -RunTests` before submitting changes. All Catch2 unit, engine geometry, core `.sse` roundtrip, and `OffscreenSdfRenderer` WCAG AA+ checks must pass.
