# 变流模块通讯板：M1

当前开发版本 **0.2.0-m1**：统一消息与六口路由内核，增加 **IPv4 UDP ↔ CAN3** 两个原生驱动适配器。USB、CAN1/CAN2、RS485、存储和升级留在后续阶段。实板未到，编译和回环结果不作为实板验收。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`、`integration`） |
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

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`m1`。

## 构建

在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

`-Mode Test` 运行协议/路由单元测试、真实 Zephyr CAN 回环与 UDP 本地套接字集成测试、PC 报文工具自检；`-Mode Integration` 仅运行集成测试；`-Mode Firmware` 生成 STM32 镜像和资源报告。可用 `-ZephyrBase`、`-SdkRoot`、`-ToolsEnvironment` 覆盖机器路径。

脚本仅设置当前进程环境变量，禁止 Python 字节码写入源码树，缓存写入 `build/m1/cache`，产物写入 `artifacts/m1`。本机 SDK QEMU 的运行库通过已有 Git/UCRT 路径加载，可用 `-QemuRuntimeDirectory` 覆盖；不修改 SDK 或系统 PATH。

## M1 默认接口

| 项目 | 配置 |
| --- | --- |
| 板侧 IPv4 | 192.0.2.1/24，网关 192.0.2.254 |
| 业务 UDP | 板侧 4242，固定 PC 对端 192.0.2.2:4242 |
| UDP 入口 | 仅接受该对端 IP/源端口，完整消息最多 1035 B |
| CAN3 | PB3 RX、PB4 TX，500 kbit/s，11 位标准 ID，DLC 8 |
| DSP/测试仪→板 | ID 0x400～0x481 |
| 板→DSP/测试仪 | ID 0x500～0x581 |
| CAN 重组 | 首帧起 1000 ms，最多 130 帧，同方向一次一条 |
| PHY | 原生 generic MII，地址1，PE4低有效复位 |
| Ethernet DMA | 原生 nocache SRAM 区，禁止放入 DTCM |

这些地址用于隔离试验网段；现场地址、多上位机策略和配置持久化后续实现。SMP/Telnet 和时间同步尚未启用；保留 ID 不转发。

CAN 线路定义和独立向量见 [M1 协议](docs/M1_PROTOCOL.md)。适配器使用独立 RX/TX 线程；CAN 逐帧等待异步回调，默认 100 ms 超时后原生 stop 取消并退避，消息不重传。

## 命令

```text
version
status
route stats
links
links phy
net iface
route enable can3 off
route enable can3 on
```

`ready` 来自驱动/链路状态。代次编号在关闭或失效时变化，清理旧 RX/重组和待发状态；已开始的单帧物理发送可在关闭过程中完成，之后不继续旧消息分片。

PC7 保持低电平、USB 不供电；PD8 保持接收；PE10/D6 继续表示降级，因为完整六口尚未启用。目标使用原生 MPU 栈保护，测试配置使用互斥的软件哨兵。

## 实板验证

按 [实板测试顺序](docs/HARDWARE_TEST_SEQUENCE.md) 执行 **M0 启动/电平 → M1 PHY/UDP → CAN3 → 双向与异常测试**，每步保存实测证据。

`firmware/scripts/host_tool.py` 只用 Python 标准库，可生成/校验 CAN 帧 JSON、收发 UDP；CAN 总线操作使用现有测试仪或 USB-CAN 工具，本脚本不控制未知型号硬件。

构建证据位于 `artifacts/m1`；阶段记录见 [M1 状态](docs/M1_STATUS.md)，需求修订为 `docs/SRS_V1.2-M1.md`。原需求、引脚表和 M0 说明全部保留在 `docs/`。
