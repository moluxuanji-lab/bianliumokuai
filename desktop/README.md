# 变流模块通讯板上位机（桌面端）

基于 Qt Widgets 与 [ElaWidgetTools](UPSTREAM.md) 的最小空白窗口工程。

本目录下除 `third_party/` 内第三方组件外的自有源码采用 GPL-3.0-or-later；当前 `third_party/ElaWidgetTools/` 以上游 MIT License 为主，个别文件保留上游自身许可声明。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `CMakeLists.txt` | CMake 构建入口 |
| `CMakePresets.json` | 跨平台 `debug` / `release` 构建预设 |
| `src/` | 主程序入口与空白 `ElaWindow` 窗口 |
| `tests/` | 桌面端 `QTest` 冒烟测试 |
| `third_party/ElaWidgetTools/` | 上游 ElaWidgetTools 源码（MIT） |
| `UPSTREAM.md` | 上游仓库来源、提交与集成说明 |

## 本地构建与测试

在仓库根目录使用统一开发入口：

```powershell
python -B tools/dev.py desktop --profile Release
python -B tools/dev.py desktop-test --profile Release
```

构建产物位于 `desktop/build/release/`（或 `debug/`，已由 `.gitignore` 忽略）。如需独立运行 `CommBoardDesktop.exe`，请确保当前进程 `PATH` 包含 `C:\Qt\6.12.0\mingw_64\bin` 与 `C:\Qt\Tools\mingw1510_64\bin`（或使用 `windeployqt` 打包部署）。
