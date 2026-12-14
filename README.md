# LyricBar

**Featherweight native Windows 11 taskbar lyrics widget** — inspired by Lyricify's Taskbar Lyrics, distilled into a single ~1.5 MB native C++20 / Direct2D executable with zero heavy runtime and zero account setup.

**轻量级 Windows 11 任务栏逐字歌词小组件** —— 受 Lyricify 任务栏歌词启发，只保留你每天真正在用的底部任务栏歌词体验：原生 C++20 + Direct2D/DirectWrite 渲染，单文件免依赖，极低内存占用，支持所有接入 Windows SMTC 的音乐播放器。

<p align="center">
  <img src="docs/preview_dark.png" alt="LyricBar Dark Taskbar Preview" width="460" />
  <br />
  <img src="docs/preview_light.png" alt="LyricBar Light Taskbar Preview" width="460" />
</p>

## 特性 · Features

- **极简原生架构 (Ultra-Lightweight Native)**：纯 C++20 + Win32 + Direct2D / DirectWrite / WIC，无需 Electron / .NET / WebView2，单文件运行。
- **逐字卡拉 OK 柔光扫字 (Pixel-Accurate Karaoke Sweep)**：基于 DirectWrite `HitTestTextPosition` 精确计算每个音节/词组的像素位置，配合羽化线性渐变实现顺滑的逐字高亮。
- **双语歌词与自动排版 (Bilingual Layout)**：支持原文 + 译文双行显示；无译文或关闭译文时自动单行垂直居中；超长歌词自动平滑横向滚动并带边缘羽化遮罩。
- **专辑封面与氛围微光 (Album Art + Ambient Glow)**：自动提取封面主色调渲染柔和背光，圆角抗锯齿裁切 + 1px 玻璃高光描边；悬停封面即可一键播放/暂停。
- **通用媒体接入 (Universal SMTC)**：通过原生 Windows SMTC（WinRT COM ABI）自动适配 Spotify、Apple Music、网易云音乐、QQ 音乐、酷狗、Foobar2000、YesPlayMusic、Chrome/Edge 网页播放等所有现代播放器。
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
