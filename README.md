# Mochi Calc · 软乎乎计算器

<p align="center">
  <img src="assets/icon.png" width="128" alt="Mochi Calc 图标">
</p>

用 aino v0.5.8（C++17 单头文件 GUI 库）手写的 Q 弹糖果风计算器。

**一个 exe 就是全部**：`JellyCalc.exe`（约 0.9 MB）双击即用 —— 没有控制台黑窗口，字体和图标都已经内嵌在 exe 里，单独拷到任何地方都能跑。

![初始界面](screenshots/02_final_idle.png)

## 下载

- 到 [Releases](https://github.com/sudoevolve/mochi-calc/releases/latest) 下载 `JellyCalc.exe`（Windows 10/11 x64）。
- 或者克隆本仓库后自己构建，见[重新构建](#重新构建)。

## 使用

- 鼠标点按钮，或直接用键盘：
  `0-9` `.` `+` `-` `*`(或 `x`) `/`(或 `:`) `%` `Enter`/`=` `Backspace` `Esc`/`Delete`/`c`（AC）
- 功能：加减乘除、百分比、正负号、小数点、退格、AC；除零 / 溢出有表情 + 文案提示；长数字自动缩字号。
- 首次运行会把内嵌字体释放到系统临时目录（`%TEMP%\MochiCalcFont_<字节数>.ttf`，约 350 KB）缓存，
  之后启动直接复用，不再写盘。**不需要 `assets` 目录，exe 可以单独拷到任何地方运行。**

| 待机 | 按 `=` 撒花 | 除以 0 报错 |
| --- | --- | --- |
| ![](screenshots/02_final_idle.png) | ![](screenshots/03_celebrate_1plus2.png) | ![](screenshots/04_error_div0.png) |

更多截图在 `screenshots/`：长数字自适应（`05_long_digits.png`）、百分比（`06_percent.png`）、键盘输入（`07_keyboard.png`）。

## 图标

图标就是界面左上角的麻薯团子：圆耳朵 + 奶油渐变脸 + 豆豆眼 + 腮红，放在糖果粉的圆角方块里，配色与界面色板一致。

| 文件 | 说明 |
| --- | --- |
| `assets/icon.png` | 1024 × 1024 主图 |
| `assets/app.ico` | 多尺寸图标（16 / 20 / 24 / 32 / 40 / 48 / 64 / 128 / 256） |
| `tools/make_icon.py` | 图标生成脚本（Pillow + numpy 三倍超采样绘制，改完 `python tools/make_icon.py` 重新生成） |

`jellycalc.rc` 里用 `1 ICON "assets\app.ico"` 把图标编进 exe；`cfg.icon_path` 留空时 aino 会自动从资源 ID 1 加载标题栏 / 任务栏 / Alt+Tab 图标，资源管理器里的 exe 图标也用它。

## 目录说明

| 文件 / 目录 | 说明 |
| --- | --- |
| `main.cpp` | 全部界面、弹簧动效、计算逻辑、字体释放逻辑，带详细中文注释 |
| `aino.hpp` | aino v0.5.8（只有一处带注释的本地改动：阴影缓存槽位 4 → 32） |
| `jellycalc.rc` | Win32 资源脚本：`101 RCDATA` 内嵌字体 + `1 ICON` 应用图标 |
| `build.py` | 一键构建脚本（子集化字体 → 编译资源 → 编译链接） |
| `tools/subset_font.py` | 扫描 `main.cpp` 用到的全部字符，把 8.3 MB 原字体子集化成 ~350 KB |
| `tools/make_icon.py` | 生成 `assets/icon.png` 与多尺寸 `assets/app.ico` |
| `assets/` | 原字体 `ZCOOLQingKeHuangYou-Regular.ttf`、OFL 许可证、生成的 `font_subset.ttf`、图标文件 |
| `screenshots/` | 各功能状态的界面截图 |
| `third_party/` | aino 的 Apache-2.0 许可证全文 |

## 重新构建

```bat
pip install fonttools pillow numpy
python build.py
```

`build.py` 自动完成四步：

1. 扫描 `main.cpp`（含 `\xE8...` 转义）得到界面用到的全部字符，用 fontTools 生成 `assets/font_subset.ttf`；
2. 用 Windows SDK 的 `rc.exe` 把 `jellycalc.rc` 编成 `build\jellycalc.res`（字体 RCDATA 101 + 图标 ICON 1 一起嵌入）；
3. MSVC `cl /std:c++17 /utf-8 /O2 /MT` 编译 `main.cpp` 并链接资源与 `user32 gdi32 ole32 windowscodecs`；
4. `/link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup`：程序走 GUI 子系统（不弹黑窗口），入口仍是普通 `main()`。

改了界面文案后重新构建即可，子集字体会按源码自动重新生成；主字体里没有的字符会在构建时打印警告。
需要安装 Visual Studio（「使用 C++ 的桌面开发」工作负载）和 Windows SDK；脚本只依赖 Python 标准库来驱动 `vcvars64.bat` / `cl.exe` / `rc.exe`。

## 性能优化记录

优化前交互时单核 CPU 94–99%，优化后静置 0%、动画期间约 58–75%（随整机负载波动，进 16.7 ms 帧预算内）：

| 改动 | 作用 |
| --- | --- |
| `ui.clear()` 开启 aino 绘制命令记录 | 每帧只重放真正变化的区域；静置时完全不请求新帧（仅每 2–4 秒眨眼唤醒一次） |
| 所有投影几何固定、0.5px 对齐、画在屏幕空间 | 阴影掩膜首帧生成一次，之后全部缓存命中（帧内阴影计算 19 ms → 0.00 ms，只剩缓存掩膜的贴图混合） |
| `aino.hpp`：`ShadowCache::kSlots` 4 → 32（本地改动，已注释） | 20 个按钮 + 卡片 + 屏幕等 20 多张固定阴影不再互相顶掉、每帧重算掩膜 |
| 按钮 / 屏幕 / 卡片的小晃动用平移、挤压代替旋转 | 旋转会把圆角填充、渐变、文字全部赶去多边形 / 旋转文字慢路径 |
| `stroke_rect` → `stroke_rect_s`；`fill_crescent` → 自绘圆环多边形 | 避免个别调用打断命令记录、退化成整帧即时光栅化 |
| 标题胶囊、团子脑袋、爱心搭扣的小阴影改成几层半透明色片 | 少算模糊掩膜、也不再挤占缓存槽位，观感几乎无差 |
| 背景拆成卡片四周四条互不重叠的裁剪带 | 被不透明卡片盖住的中部（1.5× DPI 下约 50 万像素/帧）不再白画；与原来逐像素一致 |
| `cfg.anim_fps = 60` | 高刷屏 / 高 DPI 下不再按 120–144 Hz 空转 |

## 许可

- 本项目代码（`main.cpp`、`build.py`、`tools/` 等）采用 [MIT License](LICENSE)。
- 界面字体为 **站酷庆科黄油体（ZCOOL QingKe HuangYou）**，SIL Open Font License 1.1，
  许可证全文见 `assets/OFL-ZCOOLQingKeHuangYou.txt`。内嵌的是只含界面字符的子集（约 350 KB），
  如需增删文字重新运行 `python build.py` 会自动重做子集。
- `aino.hpp` 采用 Apache License 2.0，全文见 `third_party/aino-LICENSE-Apache-2.0.txt`。
