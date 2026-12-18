# 上游来源

本目录为 Qt 上位机源码，基于 FluentHMI-Studio（GPL-3.0）：

- 上游仓库：https://github.com/txp666/FluentHMI-Studio
- 上游提交：`3843dbc11badc960bc8ca0abd819f4c92b22d6fd`
- 固化时间：2026-12-18
- 子模块内容已作为普通文件随源码纳入本仓库，未保留嵌套 `.git`：
  - `third_party/FluentQtWidgets`：https://github.com/txp666/FluentQtWidgets @ `630b78a3b3f57fbf8bfff283fb8856a3a6e7b18a`
  - `third_party/snap7`：https://github.com/davenardella/snap7 @ `30f37da3114024a71ba93f7fd855c680b97a406f`
- 修改说明：仅去除嵌套 `.git` 元数据、将子模块内容作为普通文件纳入，并在 `desktop/.gitignore` 末尾追加保留 `third_party/snap7/build/` 的例外规则；其余上游源码未修改。后续针对本项目的上位机改动直接在本目录进行。
