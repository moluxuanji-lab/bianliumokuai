# 开发约束

- `C:\Users\JINGJINGPENG\zephyr_workspace` 整个目录只读。不要修改其中任何代码、依赖、manifest、配置或生成构建产物，也不要写入 Python 字节码缓存。
- 所有应用、自定义板、适配层、测试、需求修订、缓存和构建产物位于本独立工程。不要修改原始 SRS、引脚表或原理图；基线保存在 `docs/baseline`。
- 仓库固定布局为 `docs/`、`firmware/`、`tests/`、`desktop/`（Qt 上位机源码，基于 calvinhxx/Fluent-Qt，来源见 `desktop/UPSTREAM.md`）、`tools/`，不在仓库内按阶段保存多份源码快照；测试与设计文档按模块组织。`main` 为集成分支，保存最新通过验证的版本；后续改动从 `main` 创建分支，验证通过后合并回 `main`（默认需当前提交的实板验收通过，例外见 `.github/CONTRIBUTING.md`），未通过不得合并。构建输出写入根目录 `build/` 及 `firmware/build/`，由 `.gitignore` 忽略，不提交。
- 先做最小实现，独立验证通过后逐步扩展。六口双向路由是核心定制功能；其余优先使用 Zephyr 原生能力，不匹配时记录证据并修订 SRS。
- 在仓库根目录使用 `python tools/dev.py firmware` 验证 STM32 编译；构建缓存应保持在本工程内。运行脚本的 Windows 执行策略可只对当前进程设置，不改变系统配置。
- 不得将编译或桌面端测试结果描述为真实接口或实板验收结果。
- 不自行修改 MCU option bytes 或烧录硬件；实际烧录前先完成可审查的镜像及验证报告，并遵循用户当次授权。
- 沿用 Zephyr 的 C、Kconfig 和设备树风格，检查错误返回值。路由回调/临界区内不访问文件系统或执行阻塞驱动操作。
