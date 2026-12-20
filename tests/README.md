# 模块测试

测试按固件模块组织，每个目录包含独立的 `CMakeLists.txt`、`prj.conf` 和 `src/`：

- `message/`：统一消息编解码
- `router/`：六口路由内核

新增测试时使用模块名作为目录名，不使用里程碑或阶段编号。测试源不绑定固定仿真平台，运行环境由目标板或使用者指定。

开发工具与发布脚本的离线回归测试位于 `tools/test_*.py`，通过 `python tools/dev.py test` 运行。
