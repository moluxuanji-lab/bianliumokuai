# 变流模块通讯板上位机（桌面端）

基于 Qt Widgets 与 [Fluent-Qt](UPSTREAM.md) 的桌面端工程。界面复刻上游 Fluent-Qt Gallery 外壳
（Home、Foundation、Settings、What's new、首启引导等），并已将应用名、窗口标题、组织名与 App ID
改为本产品标识。导航已移除 `Controls` 与 `Plugins` 分支，仅保留 `Home`、`Foundation` 与 `Settings`。

本目录下除 `third_party/` 内第三方组件外的自有源码采用 GPL-3.0-or-later；
`third_party/Fluent-Qt/` 为上游 calvinhxx/Fluent-Qt 的 Gallery 源码镜像，沿用上游 MIT License
（见 `third_party/Fluent-Qt/LICENSE`）。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `CMakeLists.txt` | CMake 构建入口，按固定提交引入 Fluent-Qt，并构建 Gallery 核心 |
| `CMakePresets.json` | 跨平台 `debug` / `release` 构建预设 |
| `src/main.cpp` | 入口：`QLocale` 设置 + `platform::runApplication()` |
| `src/main_window.h` | `MainWindow` 薄封装（继承 `fluent::gallery::GalleryWindow`） |
| `third_party/Fluent-Qt/app/` | 上游 Gallery 应用源码镜像（`model/`、`view/`、`viewmodel/`、`platform/`、`assets/`、`data/`、qrc） |
| `third_party/Fluent-Qt/tools/` | Gallery 资源：`gallery/artwork/*.svg`、`site/release-history.json`、`site/generate_playgrounds.py` |
| `third_party/Fluent-Qt/LICENSE` | 上游 Fluent-Qt 许可证（MIT License） |
| `src/support/logging/` | 无 spdlog 的日志后端（保持上游 `support/logging/Log.h` API 与日志格式） |
| `tests/` | 桌面端 `QTest` 冒烟测试 |
| `UPSTREAM.md` | 上游仓库来源、版本与同步说明 |

## 与上游的差异

- 应用标识：`GalleryPlatform.cpp` 使用产品名 `变流模块通讯板上位机` 与组织名 `FireSystem`；
  `GalleryTitleBarController.cpp` / `GalleryApplicationController.cpp` 的标题与托盘文案改为读取
  `platform::capabilities().windowTitle`。
- 日志：上游 `support/logging/Log.cpp` 依赖 spdlog，本工程在 `src/support/logging/Log.cpp`
  中实现了同一 API（控制台 + 按大小轮转的文件日志、Qt 消息处理器）。
- 构建：上游 `FLUENT_QT_BUILD_GALLERY` 仍为 `OFF`（上游 Gallery 目标要求 spdlog）。
  `desktop/CMakeLists.txt` 直接编译镜像的 Gallery 源码，并自行构建上游内部的
  `FluentQtSpatialRenderer` 静态库；界面缩放通过上游
  `fluent_qt_add_interface_zoom_support()` 启用（需要 Qt 私有头，缺失时配置阶段会报错，
  可把 `REQUIRED` 去掉以退化为启动缩放）。
- 未启用可选模块：Chart tools 与 QML bridge 源码不参与编译（对应 `FLUENT_QT_HAS_*` 未定义，
  与上游关闭这些模块时一致）；Particles 与 Spatial 已启用。
- 导航精简：移除 `Controls`（含 `all-controls` 与各控件分类）和 `Plugins`（含插件分类）分支，
  仅保留 `Home`、`Foundation`（6 个设计主题 + FontIcon）与 `Settings`；首页精选区改为
  Foundation 主题，分类卡片只保留 Foundation。详见 `UPSTREAM.md` 本地补丁第 5 条。

## 本地构建与测试

在仓库根目录使用统一开发入口：

```powershell
python -B tools/dev.py desktop --profile Release --jobs 8
python -B tools/dev.py desktop-test --profile Release
```

首次配置会通过 CMake `FetchContent` 下载 Fluent-Qt `v1.14.3` 固定提交，需要网络访问。
构建产物位于 `desktop/build/release/`（或 `debug/`，已由 `.gitignore` 忽略）。如需独立运行
`CommBoardDesktop.exe`，请确保当前进程 `PATH` 包含 `C:\Qt\6.12.0\mingw_64\bin` 与
`C:\Qt\Tools\mingw1510_64\bin`（或使用 `windeployqt` 打包部署）。

应用设置、日志与单实例运行目录位于 `%LOCALAPPDATA%\FireSystem\变流模块通讯板上位机\`。
