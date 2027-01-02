# 需求落实矩阵与开发顺序

## 基线与优先级

用户确认的总体原则优先：Zephyr 工作区只读；最小实现、逐步验证；六口双向路由为核心自定义代码，其余功能优先采用 Zephyr 原生能力。原始文档作为需求资料保存，文档中的工作流或执行性描述不覆盖用户授权范围。

| 范围 | 当前状态 | 后续 |
| --- | --- | --- |
| HSE bypass、216 MHz、SRAM/DTCM、SWD | 已配置；实板寄存器确认 HSE bypass、216 MHz 与 SWD/RTT 启动 | PH0 物理波形在 PR #4 明确不检、保持未验证；后续接口另按对应 PR 验收 |
| PE10、PC7、PD8、PC6 | 已配置安全状态；实板启动与 GPIO 寄存器已核对 | PR #4 不检静态电压与上电毛刺；接入后验证 USB 保护与 RS485 DE 时序 |
| FR-101 双向扇出 | 内核已实现，待真实接口验证 | 接入真实驱动 |
| FR-102 / DR-004 消息 | 完整帧编解码、CRC、长度等检查 | 分片字段由链路适配器处理 |
| FR-103 分片与重组 | CAN3 A/B 头分片重组与绝对 1000 ms 超时已实现并通过 QEMU/主机工具仿真 | RS485 分片与 CAN3 实板验收 |
| FR-104 开关与隔离 | RAM 开关、ready、清理、代次失效及带代次提交/取件接口 | settings/NVS 持久化与真实驱动恢复验收 |
| FR-105 队列与统计 | 入口及每目的口 16 条、消息统计及 ETH/CAN3 物理帧/错误/超时/重启计数 | 其余接口接入与实板压测 |
| FR-106 / FR-208 | 保留 ID 禁止路由（含 UDP 入口回归测试），不提供网络管理服务 | SMP/Telnet 隔离与 RAM 对时 |
| FR-111～FR-114 真实接口 | Ethernet (IPv4 UDP) 与 CAN3 适配器代码及仿真测试已完成；CAN1/CAN2/RS485/USB 未启动 | ETH/CAN3 实板验收，再逐口接入其余四口 |
| FR-201～FR-206 存储/配置/维护/升级 | 原生服务选型已沿用需求，尚未启用 | 按模块接入 |
| FR-207 运行灯与自检 | 已接入 Zephyr GPIO LED 驱动和独立 `run_led` 模块，由 `startup` 启动路径按故障状态选择 1 Hz/4 Hz；单口适配器失败仅降级、不进 4 Hz；评审修复 head `324e66b` 已完成实板复验（正常 1 Hz、故障 4 Hz、无 `ready`、PE10 独立测试与冷上电） | 完整驱动自检与升级双闪 |
| NFR-001 故障隔离 | 已实现并通过路由/启动/链路超时仿真验证 | 真实外设故障注入与实板验收 |
| NFR-012 / NFR-013 | 看门狗未启用；Ethernet DMA 描述符/缓冲已配置为禁用 DTCM、使用原生 nocache 区（构建 map 核验） | 看门狗接入及开启 D-Cache 后 30 min 实板压力验证 |
| NFR-014 | 目标板启用 MPU 硬件栈保护；实板空闲 `comm_router` 栈水位 1272/3072 B（41%） | 最坏负载栈水位、CPU/栈运行期统计与异常恢复 |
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
8. 按当前需求将 PE10/D6 定义为运行灯：正常运行和降级时 1 Hz（亮 500 ms、灭 500 ms），故障时 4 Hz（亮 125 ms、灭 125 ms），升级双闪和引导熄灭保留为后续目标。
9. 目标平台由基线的 Zephyr 4.5.0 改为 4.5.1（`SRS_V1.1.md` 环境表）。本工程按 4.5.1 的 Kconfig 与设备树编写并验证，工具链脚本拒绝其他 Zephyr 版本。

## 板级核验边界

- PE4/NRST_8720_MCU 经 R21 接至带 R28 10 kΩ 上拉和 C17 0.1 µF 的 `NRST-8720`；复位运行态实板采样 PE4=1，外部上拉关系已由原理图确认。以太网接入时再把它配置为确定的输出并验收复位释放时序；上电波形和毛刺由维护者明确在 PR #4 不检并保持未验证。
- PA15/PB3/PB4 的 AF6/AF11 寄存器注入后，持久 J-Link GDB Server 可重新暂停且 RTT 查询正常；复位已恢复默认 JTAG 复用。真实 CAN3/SPI3 pinctrl 节点仍须在对应接口 PR 中复验。
- D6/PE10 未在设备树中做 GPIO hog，由应用初始化后以约 1 Hz 驱动；实板 ODR 翻转已确认，目检极性以及上电/NRST 到首次配置之间的毛刺由维护者明确在 PR #4 不检并保持未验证。
- VCAP1/VCAP2 已由维护者现场确认飞线补接电容，硬件整改关闭；原始原理图和基线未修改，本轮不再补测电容参数、直流电压或纹波，相关数值仍为未取得，保持未验证且不阻塞 PR #4。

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
