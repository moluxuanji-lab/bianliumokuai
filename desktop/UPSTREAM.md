# 上游来源

本目录桌面端基于 GitHub 社区组件库 **ElaWidgetTools**（MIT License）构建最小空窗口工程：

- 上游仓库：https://github.com/Liniyous/ElaWidgetTools
- 上游提交：`d4893194681999b76f03769ff5e49ffd8d17469c`
- 引入时间：2026-12-27
- 存放路径：`third_party/ElaWidgetTools`
- 许可证：MIT（见 `third_party/ElaWidgetTools/LICENSE`）

`desktop/` 下除 `third_party/` 内第三方组件外的自有源码采用 GPL-3.0-or-later；当前 `third_party/ElaWidgetTools/` 以上游 MIT License 为主，个别文件（如 `qt6.natvis`）保留上游自身许可声明。

## 引入说明

- 已清空原 `FluentHMI-Studio` 相关源码、第三方库、示例与资源文件。
- 已以普通文件形式纳入 `Liniyous/ElaWidgetTools` 源码，并移除嵌套 `.git` 目录。
- `desktop/CMakeLists.txt` 直接 `add_subdirectory(third_party/ElaWidgetTools/ElaWidgetTools)`，绕过上游根 `CMakeLists.txt` 中硬编码的 `QT_SDK_DIR` 和旧版 Qt 上限检查（`< 6.7.0`），避免修改上游 CMake 文件。
- 针对本机 Qt 6.12.0 + MinGW 15.1.0 的最小兼容修改（3 处）：
  1. `ElaWidgetTools/private/ElaAppBarPrivate.h`：补充 `#include <QPoint>`。
  2. `ElaWidgetTools/private/ElaThemePrivate.cpp`：补充 `#include <QIODevice>`。
  3. 27 个 `.cpp` 文件中 50 处 `QChar(<ElaIconType::IconName>)` 显式改为 `QChar(static_cast<ushort>(...))`，以适配 Qt 6.9+ 收紧后的 `QChar` 模板构造函数。
