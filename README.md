# 变流模块通讯板：M5

当前版本0.6.0-m5，接入外部SPI NOR、settings/NVS和两个LittleFS卷，继续保留六口路由及Ethernet、CAN1/CAN2/CAN3、USB CDC-ACM、USART1 RS485适配器。M0～M5实板状态均为NOT_TESTED，USB每次启动默认关闭。

本轮All验证通过136项QEMU测试和三套PC工具自检，STM32生产编译零警告。BIN为259904 B（253.8125 KiB），map普通SRAM分配279040 B（272.5 KiB），剩余114176 B（111.5 KiB），DTCM分配0 B。详细结果见[M5状态](docs/M5_STATUS.md)。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | Zephyr QEMU 测试套件（当前：`core`、`integration`、`usb`、`can_multi`、`rs485`、`storage`） |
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

各阶段不再以目录快照保存多份源码，而是保留在对应分支；`main` 保持最初阶段 M0，其余阶段新增分别位于 `m1`～`m5` 分支。`docs/` 中各阶段 SRS 与状态文档保留当时的记录，其中提到的 `milestones/` 已迁移为同名分支。当前分支：`m5`。

Zephyr工作区整个目录只读，应用、板级、测试、缓存及构建均位于本独立工程。各阶段源码以分支形式保留，实板烧录按每阶段验收步骤执行；`build/m5`、`artifacts/m5` 为当前构建输出目录（已由 `.gitignore` 忽略）。

## 构建

在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\firmware\scripts\build.ps1 -Mode All
```

- `-Mode Test`运行六套QEMU测试和三套PC工具自检。
- `-Mode Storage`运行原生flash simulator、settings/NVS及LittleFS测试。
- `-Mode Rs485`运行RS485适配层测试，`-Mode Can`运行三路CAN测试。
- `-Mode Firmware`生成STM32镜像，检查生产编译零警告、BIN≤384 KiB、普通SRAM静态分配≤384 KiB。

普通SRAM为384 KiB，独立DTCM为128 KiB，总计512 KiB。256 KiB是M0历史预算，M5使用普通SRAM384 KiB硬上限，320 KiB为资源审查预警值。包含链接对齐的区域用量记录于firmware-memory.json，实际线程栈余量与并发运行峰值在实板验收时补充。

脚本只设置当前进程环境，缓存位于build/m5/cache。SDK、Zephyr及工具路径可通过参数覆盖。资源证据包括firmware-memory.json、dma-placement.json、can-board-resources.json、rs485-board-resources.json及storage-board-resources.json。source-sha256.json记录源码，SHA256SUMS.txt记录产物，均位于 `artifacts/m5/`。

重建旧阶段时切换到对应阶段分支（`main`、`m1`～`m4`）后运行构建脚本，各分支输出分别写入 `build/<阶段>/` 与 `artifacts/<阶段>/`；归档CMake缓存包含原绝对路径，不能原地覆盖历史证据。

## 接口和路由

| 接口 | 默认配置 |
| --- | --- |
| Ethernet | 板192.0.2.1:4242，固定对端192.0.2.2:4242 |
| CAN1/CAN2/CAN3 | PD0/PD1、PB5/PB6、PB3/PB4，500 kbit/s，标准ID/DLC8 |
| USB | 单业务CDC，PC7默认低，Host配置且DTR有效后ready |
| RS485 | USART1 PB14 TX/PB15 RX，19200/8N1，PD8高TX低RX，目的地址板2/对端1 |
| 外部NOR | SPI3 PC10 SCK/PC11 MISO/PC12 MOSI，PA15 CS低，W25Q256 32 MiB |

固定分组ETH/CAN1/CAN2/RS485 ↔ USB/CAN3。有效业务消息向对侧可用口扇出，入口和六个目的队列深16，满队列丢新消息。同来源顺序、独立端口代次、分片与重组错误隔离沿用既有实现。统一消息使用11 B大端头、0～1024 B载荷和CRC-16/CCITT-FALSE。

CAN采用头A、头B和载荷帧，1 KiB为130帧。RS485采用RTU形状的透明0x64封装，1 KiB为5个ADU，应用通过原生UART/GPIO/CRC控制DE并在真实TC后计发送完成。对端协调半双工窗口，DE建立、间隔容差和取消排空须实板波形核验。USB供电和Host/Device职责按M2电气验收步骤核定，实验VID/PID为FFFF/0002。

线路细节见[CAN协议](docs/M1_PROTOCOL.md)、[三路CAN资源](docs/M3_CAN.md)、[USB](docs/M2_USB.md)和[RS485](docs/M4_RS485.md)。

## 配置与存储

M5使用settings/NVS保存六口管理开关，记录带版本和范围校验。route enable即时修改RAM，config save显式保存，config load重新读取并应用，config defaults恢复RAM默认值。启动加载在通信适配器启动前完成，缺失或非法配置采用管理开关全开，USB供电仍默认关闭。卷挂载失败时已加载配置继续生效，storage retry保留当前RAM端口状态，恢复后通过config load读取已保存配置。

日志和回放为两个独立LittleFS实例，挂载路径/lfs/log和/lfs/replay。首次空白卷挂载失败后，通过明确维护命令格式化所选卷。storage log on手动启动原生FS logging，文本日志按64 KiB轮转、最多64个。后端启用后本次启动保持日志卷挂载，重启后可在日志启用前格式化。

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
config show
route enable rs485 off
config save
config load
config defaults
storage status
storage retry
storage format log ERASE
storage format replay ERASE
storage test log
storage test replay
storage log on
```

format会擦除所选卷现有内容，执行前保存需要保留的文件。storage test创建固定文件并写入、同步、回读和清理，同名文件已存在时返回错误。NVS使用原生恢复和垃圾回收流程，两个LittleFS卷挂载采用NO_FORMAT。操作及分区见[M5存储说明](docs/M5_STORAGE.md)。

## 验收与后续

按[实板测试顺序](docs/HARDWARE_TEST_SEQUENCE.md)执行M0→M1→M2→M3→M4→M5。M5从T39开始，使用[结果模板](docs/HARDWARE_RESULTS_TEMPLATE.md)记录板号、镜像SHA、RTT、抓包、波形和栈水位。基础SWD/RTT操作见[BRINGUP](docs/BRINGUP.md)，本轮结果见[M5状态](docs/M5_STATUS.md)，需求见[SRS V1.6-M5](docs/SRS_V1.6-M5.md)。

MCUmgr文件传输、网络和总线参数动态配置、MCUboot签名升级、对时和watchdog在后续里程碑逐项接入。内部双镜像、独立引导状态区与擦除布局在升级接入前核定。
