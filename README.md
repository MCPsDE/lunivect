<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/branding/lockup-horizontal.svg">
    <img alt="Lunivect" src="assets/branding/lockup-horizontal-light.svg" height="72">
  </picture>
</p>

<p align="center"><b>Build native. Create freely.</b><br>
Cross-platform Native Graphics &amp; Multimedia Framework</p>

---

> **Status: Phase 4S (1.0 stabilization).** All Phase 1–4 development modules are implemented and tested in CI
> across Windows x64 (D3D11/Vulkan), Linux x64 (Vulkan, X11/Wayland), macOS arm64 (Metal, Core Text),
> and Android arm64 cross-builds: Core, Image, Platform, GPU, Render2D, Text, Animation, UI (20 built-in
> widgets + Windows UIA), Layout (`.lnvl` / `.lnvlb` / `layoutc` / `lnvl-ls`), App, Audio (playback, DSP,
> clock sync), plus `@stability experimental` Media (audio/video/subtitles) and Game2D.
> See [docs/status/feature-matrix.md](docs/status/feature-matrix.md) and [specs/1.0-stable-scope.md](specs/1.0-stable-scope.md).

## What Lunivect is

A modular native graphics and multimedia framework written in C17 (and clean C++17) with a frozen C ABI:

- **Standalone** — build complete native desktop applications (windows, retained-mode UI, themes, declarative `.lnvl` layouts, LSP tooling).
- **Embedded** — drop `Render2D` or the full `UI` into an existing D3D11, Vulkan, or Metal program, Dear ImGui style, without taking over its window, message loop, threads, or GPU device.
- **Multimedia first** — audio, media, and display clocks are mapped explicitly (`LnvClockMap`), so UI animation, rhythm games, and A/V playback stay in sync.
- **AI-native, correctness first** — one metadata source generates headers, schemas, widget docs, `SKILL.md`, `llms.txt`, and compiler checks so AI assistants build real native apps instead of web pages in a window.

## 中文简介

Lunivect 是跨平台原生图形与多媒体开发框架：C17 实现、稳定 C ABI 接口、模块化可裁剪；既能开发独立桌面原生应用，也能像 Dear ImGui 一样嵌入既有 D3D11 / Vulkan / Metal 程序。当前处于 **Phase 4S（1.0 稳定化阶段）**：Core、Image、Platform、GPU（D3D11/Vulkan/Metal）、Render2D、Text（多脚本 + 彩色 Emoji + DirectWrite/Core Text/fontconfig）、Animation、UI（20 种控件 + Windows UIA）、Layout（`.lnvl`/`.lnvlb`/`layoutc`/`lnvl-ls`）、App、Audio 及试验性 Media / Game2D 均已实现并接入三桌面 CI。详见证照与状态矩阵：[docs/status/feature-matrix.md](docs/status/feature-matrix.md)。

## Where to start

| You want to… | Read |
|---|---|
| Learn Lunivect 1.0 step by step | [docs/guides/README.md](docs/guides/README.md) |
| Browse the generated C API reference (14 modules) | [docs/api/reference/README.md](docs/api/reference/README.md) |
| Upgrade from 0.x to 1.0 | [docs/migration/0.x-to-1.0.md](docs/migration/0.x-to-1.0.md) |
| Use Lunivect with an AI coding assistant | [SKILL.md](SKILL.md) · [llms.txt](llms.txt) · [llms-full.txt](llms-full.txt) |
| Understand the architecture & 1.0 stable scope | [ARCHITECTURE.md](ARCHITECTURE.md) · [specs/1.0-stable-scope.md](specs/1.0-stable-scope.md) |
| See all design docs, ADRs, and RFCs | [docs/README.md](docs/README.md) · [DECISIONS.md](DECISIONS.md) |
| See roadmap & task status | [ROADMAP.md](ROADMAP.md) · [TASKS.md](TASKS.md) · [KNOWN_ISSUES.md](KNOWN_ISSUES.md) |
| Contribute (humans or AI agents) | [AGENTS.md](AGENTS.md) · [CONTRIBUTING.md](CONTRIBUTING.md) |
| Use the brand & trademark | [assets/branding/BRAND.md](assets/branding/BRAND.md) · [TRADEMARK.md](TRADEMARK.md) |

## Building

Requirements: CMake ≥ 3.25, Ninja, and MSVC 2022 / clang / gcc.

```sh
# Windows (from an "x64 Native Tools" developer prompt)
cmake --preset win-msvc-release && cmake --build --preset win-msvc-release && ctest --preset win-msvc-release --output-on-failure
# Linux
cmake --preset linux-gcc-release && cmake --build --preset linux-gcc-release && ctest --preset linux-gcc-release --output-on-failure
# macOS (arm64)
cmake --preset macos-clang-debug && cmake --build --preset macos-clang-debug && ctest --preset macos-clang-debug --output-on-failure
```

Using Lunivect from your own CMake project after `cmake --install`:

```cmake
find_package(Lunivect REQUIRED)
# Single shared library covering all 1.0 stable modules (recommended if your app also uses SDL3):
target_link_libraries(my_app PRIVATE Lunivect::Lunivect)
# Or link individual static modules:
# target_link_libraries(my_app PRIVATE Lunivect::App Lunivect::Layout)
```

For no-CMake single-file integration (`core`, `render2d`, `ui`, `full` profiles), see [docs/guides/01-getting-started.md](docs/guides/01-getting-started.md).

## License & Trademark

Code and assets are licensed under [MIT](LICENSE) ([ADR-0009](docs/adr/0009-project-license.md)); third-party dependency licenses (including Unicode License v3) are collected in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt). Brand and trademark boundaries are documented in [TRADEMARK.md](TRADEMARK.md).
