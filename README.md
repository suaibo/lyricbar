# LyricBar

[![Build & Test](https://github.com/suaibo/lyricbar/actions/workflows/ci.yml/badge.svg)](https://github.com/suaibo/lyricbar/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)
[![Platform: Windows 10/11](https://img.shields.io/badge/Platform-Windows%2010%2F11-0078D6.svg)](#)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](#)

**Featherweight native Windows 11 taskbar lyrics widget** — inspired by Lyricify's Taskbar Lyrics, distilled into a single ~1.5 MB native C++20 / Direct2D executable with zero heavy runtime and zero account setup.

**轻量级 Windows 11 任务栏逐字歌词小组件** —— 受 Lyricify 任务栏歌词启发，只保留你每天真正在用的底部任务栏歌词体验：原生 C++20 + Direct2D/DirectWrite 渲染，单文件免依赖，极低内存占用，支持所有接入 Windows SMTC 的音乐播放器。

<p align="center">
  <img src="docs/preview_dark.png" alt="LyricBar Dark Taskbar Preview" width="460" />
  <br />
  <img src="docs/preview_light.png" alt="LyricBar Light Taskbar Preview" width="460" />
</p>

## 特性 · Features

- **极简原生架构与极低占用 (Ultra-Lightweight Native)**：纯 C++20 + Win32 + Direct2D / DirectWrite / WIC，单文件 **1.53 MB**；实测待机 **8.4 MB 私有内存 / 0.00% CPU**，逐字卡拉 OK 动画播放时仅 **10.8 MB 私有内存 / ~0.13% CPU**。
- **逐字卡拉 OK 柔光扫字 (Pixel-Accurate Karaoke Sweep)**：基于 DirectWrite `HitTestTextPosition` 精确计算每个音节/词组的像素位置，配合羽化线性渐变实现顺滑的逐字高亮。
- **双语歌词与自动排版 (Bilingual Layout)**：支持原文 + 译文双行显示；无译文或关闭译文时自动单行垂直居中；超长歌词自动平滑横向滚动并带边缘羽化遮罩。
- **专辑封面与氛围微光 (Album Art + Ambient Glow)**：自动提取封面主色调渲染柔和背光，圆角抗锯齿裁切 + 1px 玻璃高光描边；悬停封面即可一键播放/暂停。
- **Spotify 优先自动连接 (Spotify-First Auto-Connect)**：
  - **免登录开箱即用**：自动遍历 Windows SMTC 所有会话，优先锁定 `Spotify.exe` / Microsoft Store 版 Spotify（不被浏览器标签抢占），内置 Spotify 桌面窗口标题回退与本地高精度混合时钟（解决 Spotify 桌面端 SMTC 不报进度的经典痛点）。
  - **可选 `sp_dc` 精准同步（类 Lyricify 4）**：在右键菜单「Spotify 连接 → 从剪贴板导入 `sp_dc`」粘贴 `open.spotify.com` 的 `sp_dc` Cookie 后，自动通过 TOTP 换取 Web Player Token，支持毫秒级进度同步（拖动进度条 / 手机端 Spotify Connect 切歌实时同步）及 Spotify 官方歌词回退。
- **极致性能调优 (Low CPU & Low Memory)**：
  - 自适应帧率调度（过渡动画 60fps → 逐字扫字 30fps → 静态逐行/暂停 4Hz → 待机 2Hz）+ 视觉指纹脏帧跳过（画面未变化时零渲染）
  - DirectWrite 文本布局缓存 + Direct2D 画刷复用 + 专辑封面 WIC Fant 降采样至 96×96（36 KB）+ 零拷贝直绘 DIB + 工作集内存自动回收
- **多源歌词聚合与本地缓存 (Multi-Source Lyrics + Cache)**：参考 `Lyricify-Lyrics-Helper` 思路，免登录自动依次匹配 **网易云音乐（支持 YRC 逐字 + 翻译）→ QQ 音乐（LRC + 翻译）→ LRCLIB**，并缓存至 `%LOCALAPPDATA%\LyricBar\cache\`。
- **贴合 Windows 11 任务栏 (Native Taskbar Integration)**：
  - 自动跟随系统深色 / 浅色任务栏主题与 Per-Monitor V2 DPI 缩放
  - 全屏应用 / 游戏时自动隐藏
  - 支持任务栏左侧停靠、托盘左侧停靠，或按住 `Alt` 键直接横向拖动到任意位置
  - 滚轮微调歌词时间偏移（`±100ms`），顶部实时弹出轻量化偏移提示胶囊

## 交互说明 · Controls

| 操作 | 效果 |
| --- | --- |
| 单击专辑封面 | 播放 / 暂停 |
| 双击歌词区域 | 切换下一曲 |
| 鼠标滚轮 | 微调歌词偏移 `±100 ms` |
| 按住 `Alt` + 左键拖动 | 在任务栏内自由调整水平位置 |
| 右键点击歌词或系统托盘图标 | 打开设置菜单（译文、逐字、封面、停靠、宽度、歌词源、演示模式、开机自启） |

## 下载与运行 · Download & Run

从 [Releases](https://github.com/suaibo/lyricbar/releases/latest) 下载 `LyricBar-*-windows-x64.zip`，解压后直接运行 `LyricBar.exe`。

> **关于 Windows 安全提示（SmartScreen / 解除锁定）**：由于个人开源项目未使用付费商业 CA 代码签名证书，从浏览器下载的压缩包会被 Windows 标记为网络来源（Mark-of-the-Web），首次运行可能弹出“是否运行此文件”或 SmartScreen 提示。可在解压后右键 `LyricBar.exe → 属性 → 勾选“解除锁定”`，或在 PowerShell 中执行一次：
> ```powershell
> Unblock-File .\LyricBar.exe
> ```
> 之后即可永久无提示直接运行。

## 命令行参数 · CLI Options

```powershell
# 正常启动（自动连接当前 Windows SMTC 播放器）
.\LyricBar.exe

# 以内置双语逐字演示模式启动（无需打开播放器即可预览效果）
.\LyricBar.exe --demo

# 导出高分 PNG 预览图（支持 --light 切换浅色主题）
.\LyricBar.exe --render-preview preview_dark.png
.\LyricBar.exe --render-preview preview_light.png --light
```

## 构建指南 · Build from Source

需要 Windows 10/11、CMake 3.20+ 与 MinGW-w64 (GCC 13+ / UCRT)：

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
.\build\lyricbar_tests.exe
.\build\LyricBar.exe
```

## 致谢 · Credits

- 灵感与歌词接口参考：[WXRIW/Lyricify-App](https://github.com/WXRIW/Lyricify-App) 与 [WXRIW/Lyricify-Lyrics-Helper](https://github.com/WXRIW/Lyricify-Lyrics-Helper)

## License

[MIT](LICENSE)
