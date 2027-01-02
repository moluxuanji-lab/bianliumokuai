# 上游来源

本目录桌面端基于 GitHub 社区组件库 **Fluent-Qt**（MIT License）构建：

- 上游仓库：https://github.com/calvinhxx/Fluent-Qt
- 上游版本：`v1.14.3`
- 上游提交：`40e444b1dfebf9f32bab383f111b74d3621a7320`
- 引入时间：2026-12-31
- 存放路径：`third_party/Fluent-Qt`
- 许可证：MIT License（见 `third_party/Fluent-Qt/LICENSE`）

`desktop/` 下除 `third_party/` 内第三方组件外的自有源码采用 GPL-3.0-or-later；
`third_party/Fluent-Qt/` 为上游 Gallery 源码镜像，沿用上游 MIT License，个别文件保留上游自身许可声明。

## 引入说明

- 上游库源码不保存在本仓库；`desktop/CMakeLists.txt` 使用 `FetchContent` 按上述固定提交获取，
  构建时关闭上游示例、Gallery 目标、测试、插件和安装目标，仅链接
  `FluentQt::FluentQt`、`FluentQt::Particles`、`FluentQt::Spatial`。
- 上游 Gallery 应用源码完整镜像在 `desktop/third_party/Fluent-Qt/app/`（来自上游 `app/`），
  配套资源镜像在 `desktop/third_party/Fluent-Qt/tools/`：
  - `tools/gallery/artwork/` ← 上游 `tools/gallery/artwork/`（117 个 SVG）
  - `tools/site/release-history.json` ← 上游 `tools/site/release-history.json`
  - `tools/site/generate_playgrounds.py` ← 上游 `tools/site/generate_playgrounds.py`
    （配置阶段以 `--resource-dir` 生成 `playground_resources.qrc`）
- 保持上游目录相对关系（`app/gallery_resources.qrc` 中 `../tools/...` 路径无需修改，
  `generate_playgrounds.py` 的 `ROOT = parents[2]` 也指向 `desktop/third_party/Fluent-Qt`）。
- 上游 `LICENSE` 复制为 `desktop/third_party/Fluent-Qt/LICENSE`，供许可契约测试与分发时随附。

## 本地补丁（相对上游）

1. `app/platform/desktop/GalleryPlatform.cpp`：`FLUENT_QT_GALLERY_DISPLAY_NAME` 默认值改为
   `变流模块通讯板上位机`，`FLUENT_QT_GALLERY_ORGANIZATION_NAME` 默认值改为 `FireSystem`，
   `windowTitle` 与 `persistenceAvailable()` 使用上述宏（组织名也可由 CMake 定义覆盖）。
2. `app/view/shell/GalleryTitleBarController.cpp`、`app/view/shell/GalleryApplicationController.cpp`：
   标题栏文本、托盘提示与菜单文案改为读取 `platform::capabilities().windowTitle`。
3. `src/support/logging/Log.cpp`（不在上游镜像内）：上游日志后端依赖 spdlog，
   这里用 Qt 实现相同 API（`Log.h` 与 `DiagnosticSink.cpp` 复制自上游 MIT 源码，
   在本仓库中随自有源码以 GPL-3.0-or-later 发布）。
4. `desktop/CMakeLists.txt`：上游 `FLUENT_QT_BUILD_GALLERY` 保持 `OFF`，自行编译镜像源码、
   构建 `FluentQtSpatialRenderer` 并调用 `fluent_qt_add_interface_zoom_support()`。
5. 移除 Controls 与 Plugins 导航分支（做减法，仅保留 Home / Foundation / Settings）：
   - `app/viewmodel/GalleryNavigationViewModel.cpp`：删除 `Controls` 分区头、`all-controls`
     节点及其下所有分类/组件节点，删除 `plugins` 节点及其下插件分类/组件节点，并删除不再使用的
     `section()` 辅助函数。
   - `app/model/GalleryContentCatalog.cpp`：删除 `all-controls`、`plugins` 内容条目与描述；
     分类循环只保留 `foundation`；Home 的 `relatedRouteIds` 改为 6 个 Foundation 主题。
   - `app/view/pages/GalleryHomePage.cpp`：去掉 `all-controls` 卡片；精选区改名为
     “Featured topics”，无条目时隐藏精选区。
   - `app/view/shell/GalleryTopNavigationPane.cpp/.h`：删除分区头竖线分隔符与 `Controls` 分组判断。
   - `app/view/shell/GalleryWindow.cpp`：引导第 3 步文案不再提 Controls。
   - `tests/tst_main_window.cpp`：断言导航不再包含 `all-controls`/`basic-input`/`button`/
     `plugins`/`spatial`/`spatial-view`/`particles`/`web-bridge`，且 `plugins` 路由不可跳转。

## 同步上游时

1. 更新 `desktop/CMakeLists.txt` 中的 `GIT_TAG`。
2. 用上游 `app/` 覆盖 `desktop/third_party/Fluent-Qt/app/`，并同步 `tools/gallery/artwork/`、
   `tools/site/release-history.json`、`tools/site/generate_playgrounds.py`。
3. 用上游 `LICENSE` 覆盖 `desktop/third_party/Fluent-Qt/LICENSE`。
4. 重新应用上述 1、2、5 源码补丁；若上游新增了需要 spdlog 的日志 API，同步更新
   `desktop/src/support/logging/Log.cpp`。
5. 重新编译并运行 `desktop-test`，启动程序核对界面。
