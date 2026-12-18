# 变流模块通讯板：M4

当前 **0.5.0-m4**：六口路由内核、Ethernet UDP、三路CAN、USB Device Next CDC-ACM及USART1 RS485适配器均已实现。**M0～M4全部待实板验证**；USB仍默认关闭，存储、持久化、对时及升级尚未接入。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`、`integration`、`usb`、`can_multi`、`rs485`） |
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

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`m4`。

## 构建

在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

- `-Mode Test`：五套QEMU测试及CAN/UDP、USB、RS485离线PC工具自检。
- `-Mode Rs485`：仅RS485适配层测试；`-Mode Can`：三路CAN测试。
- `-Mode Firmware`：STM32镜像；要求生产编译零警告，BIN≤384 KiB、静态RAM≤256 KiB。

仅设置当前进程环境，禁止源码空间Python字节码，缓存写`build/m4/cache`。SDK/Zephyr/工具路径可通过脚本参数覆盖。资源证据为firmware-memory.json、dma-placement.json、can-board-resources.json、rs485-board-resources.json；source-sha256.json对应源码，SHA256SUMS.txt对应产物，均位于 `artifacts/m4/`。

重建旧阶段时切换到对应阶段分支（`main`/`m1`/`m2`/`m3`）后运行构建脚本；各分支产物写入各自 `build/<阶段>/` 与 `artifacts/<阶段>/`，不覆盖其他阶段证据。

## 当前接口

| 接口 | 默认配置 |
| --- | --- |
| Ethernet | 板192.0.2.1:4242，固定对端192.0.2.2:4242 |
| CAN1 / CAN2 / CAN3 | PD0/PD1、PB5/PB6、PB3/PB4，500 kbit/s，标准ID/DLC8，外部→MCU 0x4xx，MCU→外部0x5xx |
| USB | 单业务CDC；默认PC7低，不承载console/SMP/DFU |
| RS485 | USART1 PB14 TX/PB15 RX，19200/8N1，PD8高TX/低RX，目的地址板2/对端1 |

固定分组 **ETH/CAN1/CAN2/RS485 ↔ USB/CAN3**，同侧不回送，仅扇出可用口，满队列丢新消息，无跨口去重/板内重传。统一消息11 B头、大端、载荷≤1024 B；各线路封装见 [CAN协议](docs/M1_PROTOCOL.md)、[三路CAN资源](docs/M3_CAN.md)、[USB](docs/M2_USB.md)、[RS485](docs/M4_RS485.md)。

RS485是RTU形状的透明0x64封装，8N1为项目约定，**不提供Modbus主从功能**。应用使用原生UART/GPIO/CRC管理PD8，TC后才计ADU完成；1024 B拆5个ADU。每ADU软件等待200 ms、接收重组绝对2 s、待发ADU启动预算2 s（在途ADU可使TX总时间到约2.2 s加调度抖动），已有RX片列优先。正常禁用取消后排空再恢复；缺失TC/后端错误仅锁定RS485至系统复位。软件时间戳、DE默认10 us、真实t1.5/t3.5均需波形核验；对端须协调半双工窗口，软件不提供碰撞仲裁或对端ACK。

USB延续M2限制：先核定主从、供电与线序，再用usb power on；ready要求配置完成且Host DTR有效。实验VID/PID=FFFF/0002正式使用前替换；断线/故障后本阶段须系统复位。

```text
version
status
route status
route stats
links
links phy
links can
links rs485
usb status
kernel thread stacks
route enable rs485 off
route enable rs485 on
```

ready不证明外部接线/ACK正确。管理开关仅存RAM；RS485地址是目的地址，不能据此认证来源。

## 上板与后续

按 [测试顺序](docs/HARDWARE_TEST_SEQUENCE.md) **M0→M1→M2→M3→M4**，每阶段独立记录后再扩展。M4为T30～T38；使用 [实测模板](docs/HARDWARE_RESULTS_TEMPLATE.md)。M0基础操作见 [BRINGUP](docs/BRINGUP.md)，当前结果见 [M4状态](docs/M4_STATUS.md)，需求修订见 [SRS V1.5-M4](docs/SRS_V1.5-M4.md)。

`firmware/scripts/rs485_tool.py selftest`或`vectors --output <目录>`只做离线校验/向量生成，不控制串口。实板使用支持原始ADU和可配置间隔的测试仪，避免工具重复追加CRC；1024 B五片需在2 s内发送，不能逐帧手工点击。

下一步settings/NVS、LittleFS，再MCUmgr/MCUboot及健壮性。当前256 KiB静态预算余量很小，存储接入前先核算资源并核定Flash分区、擦除边界、独立引导状态区及LittleFS挂载方式。
