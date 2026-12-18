# 变流模块通讯板：M2

当前版本 **0.3.0-m2**：保留统一消息和六口路由内核、Ethernet IPv4 UDP ↔ CAN3，加入原生 **USB Device Next 单 CDC-ACM** 业务接口。实板未到，M0/M1/M2 均待实板验证。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`、`integration`、`usb`） |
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

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`m2`。

## 构建与验证

在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

`-Mode Test` 运行协议/路由/USB流单元测试、原生 CAN 回环/UDP 本地套接字测试、使用测试专用设备后端的 USB 适配层测试及 PC 工具自检。`-Mode Firmware` 编译 STM32 镜像。`-Mode Usb` 仅运行 USB 适配层测试。源代码和镜像对应关系见 `artifacts/m2/source-sha256.json`，产物散列见 `artifacts/m2/SHA256SUMS.txt`。

缓存写入 `build/m2/cache`。脚本禁止 Python 字节码写入源码空间，仅设置当前进程 PATH/环境；使用现有 SDK 和 Git/UCRT 运行库。可通过参数覆盖 ZephyrBase、SdkRoot、ToolsEnvironment、QemuRuntimeDirectory。

重建旧阶段时切换到对应分支（如 `git switch m1`）后运行构建脚本；各分支构建输出分别写入 `build/<阶段>/` 与 `artifacts/<阶段>/`，不会相互覆盖。

## 当前接口

Ethernet：板192.0.2.1:4242，对端仅192.0.2.2:4242；CAN3：500 kbit/s，0x4xx输入/0x5xx输出，见 [M1协议](docs/M1_PROTOCOL.md)。USB：MCU Device/DSP Host 假设，载荷0～1024 B、11 B统一头、200 ms半包超时；ready 要求配置完成且 Host DTR 有效，见 [M2 USB接口](docs/M2_USB.md)。CAN1/CAN2、RS485 仍未就绪。

USB PC7 默认关闭，PD8 保持接收。**核实 USB 主从角色、供电和线序前不要开启 USB 供电。** VID/PID=FFFF/0002 是实验占位值，正式使用前须替换。原生 CDC API 不提供发送完成/FIFO清空，故发送统计仅表示驱动接收，USB 断线或故障后本轮须系统复位，不实现自动重连；详见 SRS 修订。

```text
version
status
route status
route stats
links
links phy
net iface
usb status
route enable usb off
```

实物核定后才使用 `usb power on`；`usb power off` 及发生会话失效后，均须复位 MCU 才能开启下一 USB 会话。路由开关暂存 RAM。

## 板到后的顺序

按 [实板测试顺序](docs/HARDWARE_TEST_SEQUENCE.md) 执行 **M0 基础启动 → M1 PHY/UDP/CAN3 → M2 USB电气/枚举/双向及故障隔离**，每步独立记录并保留证据。SWD/RTT基础步骤在 [BRINGUP](docs/BRINGUP.md)。当前软件验证与资源记录见 [M2状态](docs/M2_STATUS.md)，完整需求修订为 [SRS V1.3-M2](docs/SRS_V1.3-M2.md)。

后续仍按 CAN1/CAN2 → RS485 → settings/NVS、LittleFS → MCUmgr、MCUboot及健壮性验证推进，非核心能力优先用 Zephyr 原生实现。
