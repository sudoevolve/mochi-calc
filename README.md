# Mochi Calc · 软乎乎计算器

<img src="assets/icon.png" width="96" alt="Mochi Calc 图标">

用 aino v0.5.8（C++17 单头文件 GUI 库）写的 Q 弹糖果风计算器：按钮按下去会压扁回弹，屏幕里住着一只会眨眼、会做表情的麻薯团子，按下等号撒花。成品是单个 `JellyCalc.exe`（Windows），双击即用，无控制台窗口，字体和图标都已内嵌；另有 Android 手机版 `MochiCalc.apk`（竖屏触屏），都在 [Releases](https://github.com/sudoevolve/mochi-calc/releases/latest) 下载。

## 截图

![待机](screenshots/02_final_idle.png)

| `1 + 2 =` 撒花 | 除以 0 报错 |
| --- | --- |
| ![1+2=](screenshots/03_celebrate_1plus2.png) | ![除以 0](screenshots/04_error_div0.png) |

| 长数字自动缩字号 | 百分比 | 键盘输入 |
| --- | --- | --- |
| ![长数字](screenshots/05_long_digits.png) | ![百分比](screenshots/06_percent.png) | ![键盘输入](screenshots/07_keyboard.png) |

## 手机版（Android）

`MochiCalc.apk` 与桌面版是同一份 `main.cpp`：在 Android 上用 aino 的 NativeActivity 后端渲染，整个 420×644 的界面等比缩放后居中，按钮依旧是弹簧 Q 弹手感，触摸点按即可。

- 系统要求：Android 10（API 29）及以上，arm64-v8a
- 下载：[Releases](https://github.com/sudoevolve/mochi-calc/releases/latest) 里的 `MochiCalc.apk`
- 字体：手机版使用系统字体（桌面版内嵌的站酷庆科黄油体不随 APK 分发）
- 性能（v1.1.1）：手机渲染缓冲按「逻辑尺寸 × 1.5」分配（1080 宽手机约 590×1200，系统放大铺满），并跳过整卡摇摆、整屏缩放这类每次按键都要重绘整屏的动画；按钮弹簧回弹、大数字弹跳、团子表情与撒花都保留

自行构建（需要 Python 3.10+、JDK 17+、Android SDK Platform 35 / Build-Tools / NDK 26+ / CMake + Ninja）：

```sh
python android/build_apk.py          # 输出 android/build/MochiCalc.apk
```

APK 内含 FreeType 字体渲染代码（FTL 许可）：

This software is based in part on the work of the FreeType Team (https://freetype.org/).

## 许可

- 代码：[MIT License](LICENSE)
- 字体：站酷庆科黄油体（ZCOOL QingKe HuangYou），SIL OFL 1.1，见 [assets/OFL-ZCOOLQingKeHuangYou.txt](assets/OFL-ZCOOLQingKeHuangYou.txt)
- `aino.hpp`：Apache License 2.0，见 [third_party/aino-LICENSE-Apache-2.0.txt](third_party/aino-LICENSE-Apache-2.0.txt)
