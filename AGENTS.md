# 开发约束

- `C:\Users\JINGJINGPENG\zephyr_workspace` 整个目录只读。不要修改其中任何代码、依赖、manifest、配置或生成构建产物，也不要写入 Python 字节码缓存。
- 所有应用、自定义板、适配层、测试、需求修订、缓存和构建产物位于本独立工程。不要修改原始 SRS、引脚表或原理图；基线保存在 `docs/baseline`。
- 仓库固定布局为 `docs/`、`firmware/`、`tests/`、`desktop/`（Qt 上位机源码，基于 FluentHMI-Studio，来源见 `desktop/UPSTREAM.md`），不在仓库内按阶段保存多份源码快照。`main` 保存最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支；分支内构建输出写入根目录 `build/`、`artifacts/`，由 `.gitignore` 忽略，不提交。
- 普通SRAM为384 KiB，独立DTCM为128 KiB。M5普通SRAM构建上限为384 KiB，320 KiB为资源审查预警值；历史256 KiB为M0预算。以map区域分配与实际栈水位共同核算。
- M5配置和文件操作在存储线程执行。LittleFS挂载使用NO_FORMAT，格式化仅通过明确维护命令执行。原生FS日志后端一旦启用，本次启动保持日志卷挂载，至重启后再进行日志卷格式化。
- 先做最小实现，独立验证通过后逐步扩展。六口双向路由是核心定制功能；其余优先使用 Zephyr 原生能力，不匹配时记录证据并修订 SRS。
- 在仓库根目录使用 `firmware/scripts/build.ps1 -Mode All`（或进入 `firmware/` 后使用 `.\scripts\build.ps1 -Mode All`）验证协议/路由和 STM32 编译；构建缓存应保持在本工程内。运行脚本的 Windows 执行策略可只对当前进程设置，不改变系统配置。
- 模拟端口和测试控制函数只允许存在于测试构建。不得将仿真结果描述为真实接口或实板验收结果。
- 不自行修改 MCU option bytes 或烧录硬件；实际烧录前先完成可审查的镜像及验证报告，并遵循用户当次授权。
- 沿用 Zephyr 的 C、Kconfig 和设备树风格，检查错误返回值。路由回调/临界区内不访问文件系统或执行阻塞驱动操作。
