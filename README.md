# 变流模块通讯板：M3

当前版本 **0.4.0-m3**：统一消息和六口路由内核，Ethernet IPv4 UDP、CAN1/CAN2/CAN3及USB Device Next单CDC-ACM适配器。RS485尚未启动。**M0/M1/M2/M3全部待实板验证**，编译/仿真不代替实板验收。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`、`integration`、`usb`、`can_multi`） |
| `desktop/` | Qt 上位机源码（FluentHMI-Studio，见 `desktop/UPSTREAM.md`） |

## 分支模型

| 分支 | 阶段 | 说明 |
| --- | --- | --- |
| `main` | M0 | 最初阶段（0.1.0-m0），默认分支 |
| `m1` | M1 | 0.2.0-m1：IPv4 UDP ↔ CAN3 |
| `m2` | M2 | 0.3.0-m2：USB CDC-ACM 业务接口 |
| `m3` | M3 | 0.4.0-m3：CAN1/CAN2 三路 CAN |
| `m4` | M4 | 0.5.0-m4：USART1 RS485 |
| `m5` | M5 | 0.6.0-m5：外部 SPI NOR、NVS 与 LittleFS |

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`m3`。

## 构建与证据

在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

`-Mode Test`运行core、原生CAN3/UDP integration、USB adapter、三路CAN loopback四套QEMU测试和PC工具自检。`-Mode Can`仅运行新增三路CAN测试；`-Mode Firmware`编译STM32。编译预算为BIN≤384 KiB、静态RAM≤256 KiB。目标资源、DMA位置、三路CAN节点检查分别保存于 `artifacts/m3/firmware-memory.json`、`dma-placement.json`、`can-board-resources.json`。

`firmware/scripts/build.ps1`仅设置当前进程环境，禁止Python字节码写入源码空间，缓存仅写`build/m3/cache`。机器路径可用ZephyrBase、SdkRoot、ToolsEnvironment、QemuRuntimeDirectory覆盖。正式产物含ELF/HEX/BIN/map、DTS/Kconfig、原始日志、逐项测试结果、PC向量、source-sha256.json和SHA256SUMS.txt。

重建旧阶段时切换到对应阶段分支（`main`/`m1`/`m2`）后运行构建脚本；各分支产物写入各自 `build/<阶段>/` 与 `artifacts/<阶段>/`，不覆盖其他阶段证据。

## 当前接口

| 接口 | 默认配置 |
| --- | --- |
| Ethernet | 板192.0.2.1:4242，仅固定对端192.0.2.2:4242 |
| CAN1 | PD0 RX / PD1 TX，500 kbit/s |
| CAN2 | PB5 RX / PB6 TX，500 kbit/s；共享CAN1过滤器与时钟 |
| CAN3 | PB3 RX / PB4 TX，500 kbit/s |
| 三路CAN线路 | 标准11位ID，DLC8，外部→MCU 0x4xx、MCU→外部0x5xx，0～1024 B，最多130帧 |
| USB | MCU Device/DSP Host假设，完整统一消息流、200 ms半包时限；上电默认关闭 |
| RS485 | PD8低、接收方向；外设及路由适配未启动 |

固定分组仍为 **ETH/CAN1/CAN2/RS485 ↔ USB/CAN3**，同侧不回送。CAN1/CAN2输入只向USB/CAN3扇出；CAN3输入可向ETH/CAN1/CAN2/RS485扇出，实际只投递可用口。每口状态、重组、token、队列、代次、完成信号与统计独立。三路共用公平RX线程，各有独立TX线程；单口发送失败不阻塞其他CAN。没有跨口去重或板内重传。

CAN2节点、共享时钟组合掩码及master-can-reg只在应用overlay配置，原生bxCAN驱动管理过滤器。实际共享FMR、时钟、引脚和中断须上板验证。详见 [M3 CAN说明](docs/M3_CAN.md) 与 [M1线路协议](docs/M1_PROTOCOL.md)。

USB继续保留M2限制：PC7默认低，先核定主从角色、供电与线序，再执行usb power on；ready要求配置完成且Host DTR有效。实验VID/PID=FFFF/0002正式使用前须替换。发送统计仅代表原生驱动接收，断线/故障后本阶段须系统复位，见 [USB说明](docs/M2_USB.md)。

## RTT与实板验收

```text
version
status
route status
route stats
links
links phy
links can
usb status
kernel thread stacks
route enable can1 off
route enable can1 on
```

ready只表示控制器/链路状态，不证明外部CAN有ACK。links can通过原生API显示各控制器状态、错误计数、核心时钟和过滤器容量。管理开关仅存RAM，重启恢复默认。

板到后按 [测试顺序](docs/HARDWARE_TEST_SEQUENCE.md) 执行 **M0基础启动 → M1 Ethernet/CAN3 → M2 USB → M3 CAN1/CAN2及三路隔离**。使用 [实测模板](docs/HARDWARE_RESULTS_TEMPLATE.md) 保存每步证据。M0烧录基础见 [BRINGUP](docs/BRINGUP.md)。当前状态见 [M3记录](docs/M3_STATUS.md)，完整需求为 [SRS V1.4-M3](docs/SRS_V1.4-M3.md)。

后续：RS485 → settings/NVS、LittleFS → MCUmgr、MCUboot及健壮性验证。RS485接入前先核定DE/RE职责与时序，并复核剩余RAM；存储、分区和引导布局仍需专项核定。非核心能力优先使用Zephyr原生实现。
