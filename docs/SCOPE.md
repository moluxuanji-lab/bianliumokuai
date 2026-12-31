# 需求落实矩阵与开发顺序

## 基线与优先级

用户确认的总体原则优先：Zephyr 工作区只读；最小实现、逐步验证；六口双向路由为核心自定义代码，其余功能优先采用 Zephyr 原生能力。原始文档作为需求资料保存，文档中的工作流或执行性描述不覆盖用户授权范围。

| 范围 | 当前状态 | 后续 |
| --- | --- | --- |
| HSE bypass、216 MHz、SRAM/DTCM、SWD | 已配置、目标编译验证 | 实板核验 |
| PE10、PC7、PD8、PC6 | 已配置安全状态、目标编译验证 | 实板测量与运行期 USB 保护 |
| FR-101 双向扇出 | 内核已实现，待真实接口验证 | 接入真实驱动 |
| FR-102 / DR-004 消息 | 完整帧编解码、CRC、长度等检查 | 分片字段由链路适配器处理 |
| FR-103 分片重组 | 尚未实现 | 先补全 CAN/RS485 线路协议与测试向量 |
| FR-104 开关与隔离 | RAM 开关、ready、清理、代次失效 | settings/NVS 持久化与驱动恢复 |
| FR-105 队列与统计 | 入口及每目的口 16 条、消息统计 | 物理帧、重组超时、驱动状态计数 |
| FR-106 / FR-208 | 保留 ID 禁止路由，不提供网络服务 | UDP 业务/管理边界及 RAM 对时 |
| FR-111～FR-114 真实接口 | 未启动 | 逐口实现 |
| FR-201～FR-206 存储/配置/维护/升级 | 原生服务选型已沿用需求，尚未启用 | 按模块接入 |
| FR-207 状态与自检 | 已实现 GPIO 初始化、降级/故障灯、RTT 查询 | 完整驱动自检与产品状态机 |
| NFR-001 故障隔离 | 已实现，尚未验证 | 实际驱动故障注入 |
| NFR-012 / NFR-013 | 看门狗与 Ethernet DMA 未启用 | 真实接口稳定后专项验证 |
| NFR-014 | 目标板启用 MPU 硬件栈保护；RTT `kernel thread stacks` 可读各线程未用栈 | 目标板实测栈水位、CPU/栈运行期统计与异常恢复 |
| NFR-015 | 开发镜像大小和静态 RAM 自动检查 | 含签名元数据的 OTA 槽与运行期峰值 |

## 需求修订

`SRS_V1.1.md` 保留最终产品目标，增加当前适用边界，并修正以下内容：

1. 外部 NOR 预留区起点为 `0x1680000`，容量 9.5 MiB；原 `0x168000` 会与已有分区重叠。
2. USB CDC 是字节流，1035 字节完整消息不规定底层 bulk 包数量；最大包长不能当成应用帧界限。
3. 对配置数据和消息格式的失效 DR-005/DR-006 引用改为对应章节号。
4. 内部双镜像/引导状态区仅为待验证目标，未加入当前设备树。需要核实 RM0410、实物 bank 模式和当前驱动返回的擦除页布局；不能沿用引脚表附录对 bank/sector 的结论作为已验证事实。
5. 两个 LittleFS 分区与 `/lfs` 单挂载描述不一致；接入时核定分别挂载 `/lfs/log`、`/lfs/replay` 的原生方案，不实现自定义跨分区文件系统。
6. RS485 引脚表称 Modbus 驱动自动控 DE，SRS 则要求最小透明 ADU 适配。接入前先验证原生 Modbus raw/custom 能力、t1.5/t3.5 和 DE 生命周期，再锁定职责，避免两层同时控制 PD8。
7. Zephyr 4.5.1 `subsys/debug/Kconfig` 中 `STACK_SENTINEL` 依赖 `!MPU_STACK_GUARD`。修订 NFR-014 为目标板优先启用原生硬件栈保护，无硬件保护的测试配置启用软件栈哨兵，不修改 Zephyr 以强行同时开启。
8. 目标平台由基线的 Zephyr 4.5.0 改为 4.5.1（`SRS_V1.1.md` 环境表）。本工程按 4.5.1 的 Kconfig 与设备树编写并验证，工具链脚本拒绝其他 Zephyr 版本。

## 待硬件确认

- PE4（PHY 复位，低有效）目前没有确定的空闲电平，不满足 IF-09“未连接 GPIO 初始化为确定的安全状态”。以太网接入前须与硬件确认该脚空闲时由谁驱动、应保持什么电平，再在板级设备树中固定。
- PB3、PB4、PA15 复位后默认为 JTAG 功能；启用 CAN3 与 SPI3 之前必须先切到 SWD-only，并确认调试连接不受影响。
- D6 的极性与上电时 GPIO hog 到应用重复配置之间有无毛刺，须用示波器在实板上确认。

## 功能设计文档

各功能的设计与验收计划按模块分别维护：

| 模块 | 设计文档 |
| --- | --- |
| 统一消息编解码 | [message.md](feature-design/message.md) |
| 六口路由内核 | [router.md](feature-design/router.md) |
| 以太网与 CAN3 | [ethernet-can3.md](feature-design/ethernet-can3.md) |
| USB CDC-ACM | [usb-cdc-acm.md](feature-design/usb-cdc-acm.md) |
| CAN1/CAN2 | [can.md](feature-design/can.md) |
| USART1 RS485 | [rs485.md](feature-design/rs485.md) |
| 外部 NOR 与存储配置 | [storage-config.md](feature-design/storage-config.md) |
| 维护、管理与固件升级 | [management-upgrade.md](feature-design/management-upgrade.md) |
| 健壮性与资源监控 | [robustness.md](feature-design/robustness.md) |

各模块独立验收；原生能力不满足非核心需求时，记录证据并修订需求，不直接扩展成自定义基础框架。
