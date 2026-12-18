# 变流模块通讯板：M0

基于 Zephyr 4.5.0 的独立应用。首轮包含 STM32F765VG 板级启动配置、统一消息编解码、六口路由内核和 QEMU 自动测试。**实板尚未验证，六个物理通信接口均未启动。**

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`） |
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

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`main`。

## 开发原则

- `C:\Users\JINGJINGPENG\zephyr_workspace` 整个目录只读，不修改 Zephyr、依赖模块、west manifest 或工作区设置。
- 应用、板级文件、测试、构建缓存和输出全部位于本工程；不向 Zephyr 源码树打补丁。
- 先完成最小实现并验证，再逐口、逐功能扩展。非路由功能优先使用 Zephyr 原生子系统，能力不匹配时修订 SRS。

## 构建和测试

现有依赖：Zephyr 4.5.0 工作区、Zephyr SDK 1.0.1、`.zinstaller` Python/主机工具、SDK 内的 QEMU。无需下载依赖。

在仓库根目录打开 PowerShell：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

`-Mode Test` 仅构建并运行 QEMU；`-Mode Firmware` 仅构建目标板并检查大小。`-ZephyrBase`、`-SdkRoot`、`-ToolsEnvironment` 可覆盖机器路径。

本机 SDK 的 QEMU 缺少 `libgcc_s_seh-1.dll`。脚本将已安装 Git for Windows 的 `C:\Program Files\Git\ucrt64\bin` 加入当前进程 PATH，供 QEMU 加载 UCRT 运行库；不复制 DLL、不修改 SDK 或系统 PATH。其他机器可用 `-QemuRuntimeDirectory` 指定兼容的已有运行库目录。

脚本在当前进程设置 `PYTHONDONTWRITEBYTECODE=1`，将 CMake 缓存放入本工程根目录的 `build/m0/cache`。应用不得放入只读 Zephyr 工作区内，脚本会拒绝该布局。脚本不注册 Workbench 应用，避免注册操作修改原工作区配置。

- `build/m0/firmware`：目标板编译目录。
- `build/m0/tests`：`mps2/an385` QEMU 测试目录；仿真仅验证协议与路由，不模拟 STM32 外设。
- `artifacts/m0`：ELF、HEX、BIN、map、实际 `.config`、生成设备树、内存报告、测试日志、测试摘要与 SHA-256 清单。

开发镜像从 `0x08000000` 启动，无 MCUboot、签名头或 trailer。脚本要求 BIN ≤384 KiB，静态 RAM（GNU size 的 data+bss）≤256 KiB；运行时栈峰值和最终 OTA 槽占用仍需后续验证。

## 板级状态

8 MHz HSE bypass，经 PLL M=4/N=216/P=2/Q=9 得到 216 MHz 主时钟；APB1=54 MHz，APB2=108 MHz，PLL Q=48 MHz。主 RAM 使用 384 KiB SRAM；128 KiB DTCM 保留为独立内存区域，M0 未主动分配数据到 DTCM。

PE10/D6 高有效。PC7 为低电平关闭 VBUS；PD8 为低电平接收；两脚使用 GPIO hog，在 GPIO 驱动初始化时设为低电平，应用再次确认配置。PC6 配置为低有效过流输入。USB 电源保持关闭，因此 M0 尚未实现运行期过流中断和锁定恢复。

RTT Shell 使用通道 0，logging 经原生 Shell 日志后端输出。正常启动后，因为所有物理链路未就绪，D6 以 1 Hz 表示降级；初始化失败时以 4 Hz 闪烁，不显示全功能正常状态。

目标板使用原生 MPU 硬件栈保护。Zephyr 4.5.0 的 `STACK_SENTINEL` 依赖 `!MPU_STACK_GUARD`，二者不能同时启用，因此软件栈哨兵在 QEMU 测试配置中启用；此原生限制已写入需求修订稿。

## RTT 命令

```text
version
status
route status
route stats
route enable usb off
route enable usb on
```

端口名固定为 `eth can1 can2 rs485 usb can3`，区分大小写。开关只保存在 RAM，复位后默认全部启用；启用不等于链路就绪。只有后续物理适配器才能设置 `ready`，Shell 不提供模拟就绪或业务注入命令。

## 路由接口

接口见 `firmware/include/comm/message.h`、`firmware/include/comm/router.h`，详细约定见 [消息与路由契约](docs/PROTOCOL_AND_ROUTER.md)。

- `comm_message_decode/encode`：严格完整帧编解码。
- `comm_router_submit/submit_wire`：验证并复制到入口队列。
- `comm_router_take_tx`：适配器非阻塞取出完整消息。
- `comm_router_report_tx`：适配器报告真正发送完成或失败。
- `comm_router_set_enabled/set_ready`：管理开关及链路状态。
- `comm_router_get_snapshot`：同时查询全部状态和计数。

测试镜像通过 `CONFIG_ZTEST` 独有的测试控制函数模拟链路、暂停消费者，验证拥塞和状态变更；固件镜像不编译这些函数。

## 上板前与下一步

按照 [SWD/RTT 上板步骤](docs/BRINGUP.md) 验证实际硬件，再依次接入以太网↔CAN3、USB、CAN1/CAN2、RS485、存储与配置、MCUmgr/MCUboot 和健壮性功能。

原始需求和引脚表保存在 `docs/baseline`；修订稿为 `docs/SRS_V1.1-M0.md`，阶段落实情况与未决项见 [需求落实矩阵](docs/M0_SCOPE.md)。
