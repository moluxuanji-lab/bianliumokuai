# STM32F765VGT6 引脚分配表

> 变流模块通讯板 · 软件需求配套文档 · V1.0（预发行评审版）

| 项目 | 内容 |
| --- | --- |
| 文档版本 | V1.0（预发行，供产品经理与硬件评审） |
| 版本日期 | 2026-11-07 |
| 器件 | STM32F765VGT6（LQFP100，100 脚） |
| 适用产品 | 变流模块通讯板 |
| 配套文档 | 《变流模块通讯板软件需求规格说明书》V1.0（预发行评审版） |
| 引脚总数 | 100 脚（已确认 100，待确认 0） |
| 软件平台 | Zephyr 4.5.0（功能优先复用原生驱动与子系统） |

## 1 阅读说明

1. **引脚号**按 LQFP100 封装管脚编号排列，与原理图符号一致；同一网络在表中可能对应多个电源/地脚，逐脚列出。
2. **Zephyr 节点/驱动**列给出该脚在设备树中的落点（`&mac`、`&can1`、`&spi3` 等）或 GPIO 归属，是软件实现的直接依据；对应 Kconfig / 设备树要点见线上表同名结构化字段。
3. **关联需求编号**列回溯至 SRS 的需求条目或接口条目（`FR-xxx`、`IF-xx`、`CON-xx`、`NFR-xxx`），便于需求变更时定位受影响引脚。
4. **确认状态**本版全部为「已确认」（100/100），故不再逐行列出；原表中「需硬件确认事项」「需产品确认事项」两列已全部关闭并清空，本版不予保留。
5. 原表中逐行的结案留痕（引用内部确认过程编号）属过程记录，不作为交付内容，本版备注仅保留对软硬件实现有约束作用的结论。

## 2 分配概要

| 分组 | 引脚数 | 说明 |
| --- | ---: | --- |
| 系统与电源 | 22 | 时钟、复位、电源与地、启动配置 |
| 以太网 RMII | 10 | 10/100 M，RMII 接口，PHY 复位由 PE4 控制 |
| CAN 总线 | 6 | CAN1 / CAN2 / CAN3，三路 bxCAN，500 kbps / 11 位 / DLC 8 |
| RS485 / Modbus RTU | 3 | USART1 重映射 + DE 方向控制，19200 / 8N1 |
| USB FS（CDC-ACM） | 4 | 仅与盒内 DSP 通信，不承担 Shell / DFU / 下载 |
| 外部 SPI NOR（W25Q256） | 4 | SPI3，32 MiB，4 字节地址 |
| 调试与状态指示 | 3 | SWD / RTT 调试通道与运行状态灯 |
| 未使用专用功能脚 | 2 | 外设存在但未引出，不作产品通道 |
| 空闲 GPIO（预留） | 46 | 未连接，可扩展 |
| **合计** | **100** | — |

## 3 引脚分配明细

### 3.1 系统与电源（22 脚）

时钟、复位、电源与地、启动配置。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 6 | VBAT | 未连接 | —（无软件配置） | VBAT 未连接 | — | CON-08、ASM-01 |
| 8 | PC14-OSC32_IN | 未连接 | 空闲 GPIO | PC14 LSE 输入未接 | &rtc / LSE | CON-08、FR-1019 |
| 9 | PC15-OSC32_OUT | 未连接 | 空闲 GPIO | PC15 LSE 输出未接 | &rtc / LSE | CON-08、FR-1019 |
| 10 | VSS | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 11 | VDD | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |
| 12 | PH0-OSC_IN | OSC_IN | HSE 8MHz 有源晶振输入 | HSE 8 MHz 有源晶振输入（旁路） | &clk_hse | CON-08、NFR-010、FR-1002 |
| 13 | PH1-OSC_OUT | 未连接 | —（无软件配置） | PH1 有源晶振模式悬空 | &clk_hse | CON-08 |
| 14 | NRST | NRST | 系统复位 | NRST 复位输入（J1） | &reset / SWD | IF-08、FR-1024 |
| 19 | VSSA | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 20 | VREF+ | +3.3V | —（无软件配置） | 模拟参考 VREF+ = +3.3V（ADC 未用） | &adc | CON-10、FR-1009 |
| 21 | VDDA | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |
| 26 | VSS | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 27 | VDD | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |
| 48 | VCAP1 | 未连接 | —（无软件配置） | VCAP1 内核稳压电容脚 | — | ASM-01、CON-16 |
| 49 | VSS | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 50 | VDD | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |
| 73 | VCAP2 | 未连接 | —（无软件配置） | VCAP2 内核稳压电容脚 | — | ASM-01、CON-16 |
| 74 | VSS | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 75 | VDD | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |
| 94 | BOOT0 | R48 → GND | 启动模式选择 | BOOT0 下拉到 GND，未引出 | — | CON-07、FR-101、FR-109 |
| 99 | VSS | GND | —（无软件配置） | 电源/地：GND | — | CON-10、IF-09 |
| 100 | VDD | +3.3V | —（无软件配置） | 电源：+3.3V 外部输入 | — | CON-10、FR-1026 |

注：

- **PH0-OSC_IN（12）**：漏配 hse-bypass 会卡在启动
- **BOOT0（94）**：BOOT0 下拉至 GND 且未引出；如需 recovery，须引出 BOOT0 或启用 MCUboot serial recovery。

### 3.2 以太网 RMII（10 脚）

10/100 M，RMII 接口，PHY 复位由 PE4 控制。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 3 | PE4 | NRST_8720_MCU | 以太网 PHY 硬件复位 | PE4 → PHY nRST，低有效输出 | gpio(GPIOE) | IF-01、FR-302、FR-1005 |
| 16 | PC1 | ETH-MDC | 以太网 MDC | PC1 ETH-MDC 输出 | &mac / &mdio | IF-01、FR-303 |
| 23 | PA1 | RMII-REF-CLK | 以太网 50MHz 参考时钟 | PA1 RMII REF_CLK 50 MHz 输入（由 PHY 提供） | &mac | IF-01、FR-301 |
| 24 | PA2 | ETH-MDIO | 以太网 MDIO 数据 | PA2 ETH-MDIO 双向 | &mdio | IF-01、FR-303、FR-304 |
| 31 | PA7 | RMII-CRS-DV | 以太网 RMII 载波侦听 | PA7 RMII CRS_DV 输入 | &mac | IF-01、FR-301 |
| 32 | PC4 | RMII-RXD0 | 以太网 RMII 数据 0 | PC4 RMII RXD0 输入（单端，非差分） | &mac | IF-01、FR-301 |
| 33 | PC5 | RMII-RXD1 | 以太网 RMII 数据 1 | PC5 RMII RXD1 输入（单端，非差分） | &mac | IF-01、FR-301 |
| 47 | PB11 | RMII-TXEN | 以太网 RMII 发送使能 | PB11 RMII TX_EN 输出 | &mac | IF-01、FR-301 |
| 51 | PB12 | RMII-TXD0 | 以太网 RMII 数据 0 | PB12 RMII TXD0 输出 | &mac | IF-01、FR-301 |
| 52 | PB13 | RMII-TXD1 | 以太网 RMII 数据 1 | PB13 RMII TXD1 输出 | &mac | IF-01、FR-301 |

注：

- **PE4（3）**：低有效；需在访问 MDIO 前完成释放延时
- **PA1（23）**：由 PHY 输出 MCU 不输出 MCO
- **PC4（32）**：单端并行线 _P 后缀非差分
- **PC5（33）**：单端并行线 _N 后缀非差分
- **PB12（51）**：单端并行线 _P 后缀非差分
- **PB13（52）**：单端并行线 _N 后缀非差分

### 3.3 CAN 总线（6 脚）

CAN1 / CAN2 / CAN3，三路 bxCAN，500 kbps / 11 位 / DLC 8。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 81 | PD0 | CAN1_1_N (CAN1_RX) | CAN1 接收 | PD0 CAN1_RX 输入（隔离） | &can1 | IF-02、FR-401 |
| 82 | PD1 | CAN1_1_P (CAN1_TX) | CAN1 发送 | PD1 CAN1_TX 输出（隔离） | &can1 | IF-02、FR-401 |
| 89 | PB3 | CAN3_1_N (CAN3_RX) | CAN3_RX（DSP 侧接收） | PB3 CAN3_RX 输入（JTAG JTDO 复用） | &can3（STM32 bxCAN，板级自建节点） | IF-04、FR-403、CON-04 |
| 90 | PB4 | CAN3_1_P (CAN3_TX) | CAN3_TX（DSP 侧发送） | PB4 CAN3_TX 输出（JTAG NJTRST 复用） | &can3（STM32 bxCAN，板级自建节点） | IF-04、FR-403、CON-04 |
| 91 | PB5 | CAN2_1_N (CAN2_RX) | CAN2 接收 | PB5 CAN2_RX 输入（隔离，从控制器） | &can2 | IF-03、FR-402、CON-15 |
| 92 | PB6 | CAN2_1_P (CAN2_TX) | CAN2 发送 | PB6 CAN2_TX 输出（隔离，从控制器） | &can2 | IF-03、FR-402、CON-15 |

注：

- **PB3（89）**：PB3 同时为 JTAG JTDO，须按 SWD 配置使用；三路 CAN 全部启用，上电默认开启。
- **PB4（90）**：PB4 同时为 JTAG NJTRST，须按 SWD 配置使用；三路 CAN 全部启用，上电默认开启。
- **PB5（91）**：CAN2 依赖 CAN1 时钟与过滤器分配
- **PB6（92）**：CAN2 依赖 CAN1 时钟与过滤器分配

### 3.4 RS485 / Modbus RTU（3 脚）

USART1 重映射 + DE 方向控制，19200 / 8N1。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 53 | PB14 | RS485_TXD1 | RS485 / Modbus RTU 发送 | PB14 USART1_TX 重映射输出 | &usart1 | IF-05、FR-501、FR-502 |
| 54 | PB15 | RS485_RXD1 | RS485 / Modbus RTU 接收 | PB15 USART1_RX 重映射输入 | &usart1 | IF-05、FR-501、FR-506 |
| 55 | PD8 | RS485_DIR1 | RS485 DE/RE 方向控制（GPIO 输出，按 t1.5/t3.5 换向） | PD8 RS485 DE 方向控制输出 | gpio(GPIOD) + Modbus serial 子节点 | IF-05、FR-502 |

注：

- **PB14（53）**：本 UART 已分配给 RS485，不再用作 Shell 通道。
- **PB15（54）**：本 UART 已分配给 RS485，不再用作 Shell 通道。
- **PD8（55）**：由 Modbus 驱动自动控制 DE 换向，应用不干预；t1.5 / t3.5 阈值随波特率切换。

### 3.5 USB FS（CDC-ACM）（4 脚）

仅与盒内 DSP 通信，不承担 Shell / DFU / 下载。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 63 | PC6 | VBUS_OC | USB VBUS 过流检测（GPIO 输入，低有效） | PC6 VBUS_OC 过流状态输入，低有效 | gpio(GPIOC) | IF-06、FR-604、NFR-053 |
| 64 | PC7 | VBUS_EN | USB VBUS 电源开关使能（GPIO 输出） | PC7 VBUS_EN 电源开关使能输出 | gpio(GPIOC) | IF-06、FR-603 |
| 70 | PA11 | USB_N (FS_DM) | USB FS D−（CDC-ACM，仅与盒内 DSP 通信） | PA11 USB FS D− 双向 | &usbotg_fs（device_next 栈） | IF-06、FR-601、FR-602 |
| 71 | PA12 | USB_P (FS_DP) | USB FS D+（CDC-ACM，仅与盒内 DSP 通信） | PA12 USB FS D+ 双向 | &usbotg_fs（device_next 栈） | IF-06、FR-601、FR-602 |

注：

- **PC6（63）**：本板自供电，VBUS 仅向 DSP 侧供电；过流后须待过流消失并经维护命令显式复位（FR-604）。
- **PC7（64）**：本板自供电，VBUS 仅向 DSP 侧供电，与 PC6 过流保护配套。
- **PA11（70）**：CDC-ACM 为字节流、不保留报文边界，帧边界由统一消息头长度字段确定；不承担 Shell / DFU / 下载。
- **PA12（71）**：CDC-ACM 为字节流、不保留报文边界，帧边界由统一消息头长度字段确定；不承担 Shell / DFU / 下载。

### 3.6 外部 SPI NOR（W25Q256）（4 脚）

SPI3，32 MiB，4 字节地址。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 77 | PA15 | SPI1_CS | W25Q256 片选 | PA15 SPI NOR 片选输出，低有效（JTAG JTDI 复用） | &spi3 | IF-07、FR-702、CON-05 |
| 78 | PC10 | SPI1_SCK | W25Q256 时钟 | PC10 SPI3_SCK 输出（网络名 SPI1_*） | &spi3 | IF-07、FR-702、CON-05 |
| 79 | PC11 | SPI1_MISO | W25Q256 数据输入 | PC11 SPI3_MISO 输入（网络名 SPI1_*） | &spi3 | IF-07、FR-702、CON-05 |
| 80 | PC12 | SPI1_MOSI | W25Q256 数据输出 | PC12 SPI3_MOSI 输出（网络名 SPI1_*） | &spi3 | IF-07、FR-702、CON-05 |

注：

- **PA15（77）**：网络名 SPI1_CS 为误标，实为 SPI3（CON-05）；PA15 同时为 JTAG JTDI，须按 SWD 配置使用；容量 >16 MB 需 4 字节地址（CON-12）。
- **PC10（78）**：网络名 SPI1_SCK 为误标，实为 SPI3（CON-05）；容量 >16 MB 需 4 字节地址（CON-12）。
- **PC11（79）**：网络名 SPI1_MISO 为误标，实为 SPI3（CON-05）；容量 >16 MB 需 4 字节地址（CON-12）。
- **PC12（80）**：网络名 SPI1_MOSI 为误标，实为 SPI3（CON-05）；容量 >16 MB 需 4 字节地址（CON-12）。

### 3.7 调试与状态指示（3 脚）

SWD / RTT 调试通道与运行状态灯。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 40 | PE10 | D6 | 状态指示 D6（LED，四态编码） | PE10 → D6 状态指示输出 | gpio(GPIOE) | IF-09、FR-1017 |
| 72 | PA13 | JTMS/SWDIO | SWD 数据 / RTT Shell | PA13 SWDIO 双向（亦为 RTT 通道） | &swd / CONFIG_SHELL_BACKEND_RTT | IF-08、FR-201、CON-06 |
| 76 | PA14 | JTCK/SWDCLK | SWD 时钟 | PA14 SWCLK 输入 | &swd | IF-08、FR-201、CON-06 |

注：

- **PE10（40）**：四态编码：正常 / 降级 / 故障 / 升级中；由应用层控制（FR-1017）。

### 3.8 未使用专用功能脚（2 脚）

外设存在但未引出，不作产品通道。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 97 | PE0 | 未连接 | 未使用（UART8 未引出连接器） | PE0 UART8_TX 未引出连接器 | &uart8 | FR-202、CON-09 |
| 98 | PE1 | 未连接 | 未使用（UART8 未引出连接器） | PE1 UART8_RX 未引出连接器 | &uart8 | FR-202、CON-09 |

注：

- **PE0（97）**：UART8 未引出，不作产品通道；维护经 Telnet 23 与 RTT，不设串口 Shell 后端。
- **PE1（98）**：UART8 未引出，不作产品通道；维护经 Telnet 23 与 RTT，不设串口 Shell 后端。

### 3.9 空闲 GPIO（预留）（46 脚）

未连接，可扩展。

| 引脚号 | 端口 | 原理图网络标号 | 软件用途 | 接口方向 / 电气特性 | Zephyr 节点 / 驱动 | 关联需求 |
| ---: | --- | --- | --- | --- | --- | --- |
| 1 | PE2 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 2 | PE3 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 4 | PE5 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 5 | PE6 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 7 | PC13-ANTI_TAMP | 未连接 | 空闲 GPIO | PC13-ANTI_TAMP 空闲 | — | FR-1027 |
| 15 | PC0 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 17 | PC2 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 18 | PC3 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 22 | PA0-WKUP | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 25 | PA3 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 28 | PA4 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 29 | PA5 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 30 | PA6 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 34 | PB0 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 35 | PB1 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 36 | PB2 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 37 | PE7 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 38 | PE8 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 39 | PE9 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 41 | PE11 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 42 | PE12 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 43 | PE13 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 44 | PE14 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 45 | PE15 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 46 | PB10 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 56 | PD9 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 57 | PD10 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 58 | PD11 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 59 | PD12 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 60 | PD13 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 61 | PD14 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 62 | PD15 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 65 | PC8 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 66 | PC9 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 67 | PA8 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 68 | PA9 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 69 | PA10 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 83 | PD2 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 84 | PD3 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 85 | PD4 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 86 | PD5 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 87 | PD6 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 88 | PD7 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 93 | PB7 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 95 | PB8 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |
| 96 | PB9 | 未连接 | 空闲 GPIO | 空闲 GPIO（未连接） | — | FR-1027、CON-09 |

注：

- **PA9（68）**：USART1 默认脚未使用，已重映射至 PB14 / PB15（见 3.4）。
- **PA10（69）**：USART1 默认脚未使用，已重映射至 PB14 / PB15（见 3.4）。

## 附录 A 接口编号对照

SRS 中的接口条目（`IF-xx`）与本表引脚的对应关系：

| 接口编号 | 涉及引脚 | 引脚数 |
| --- | --- | ---: |
| IF-01 | 3、16、23、24、31、32、33、47、51、52 | 10 |
| IF-02 | 81、82 | 2 |
| IF-03 | 91、92 | 2 |
| IF-04 | 89、90 | 2 |
| IF-05 | 53、54、55 | 3 |
| IF-06 | 63、64、70、71 | 4 |
| IF-07 | 77、78、79、80 | 4 |
| IF-08 | 14、72、76 | 3 |
| IF-09 | 10、19、26、40、49、74、99 | 7 |

## 附录 B 与硬件相关的未决事项

以下事项不在本表范围内裁决，但会反向影响引脚与存储分区定义，评审时请一并确认：

1. **内部 Flash 扇区结构（已闭合）**：STM32F765VGT6 的 1 MB Flash 为双 bank 非均匀扇区（bank1 与 bank2 均为 4 × 32 KiB + 128 KiB + 256 KiB）。双镜像方案已按实际扇区边界重排为：引导 128 KiB（`0x08000000`，sector 0～3）/ slot0 384 KiB（`0x08020000`，sector 4～5）/ 内部配置 128 KiB（`0x08080000`，sector 6～9）/ slot1 384 KiB（`0x080A0000`，sector 10～11）；升级与回滚采用 direct-XIP 模式。详见 SRS §7.4.1 与 CON-23。
2. **coredump 分区未划分**：致命故障转储尚无可用的专用分区，需在外部 NOR 分区表中确认是否分配。
3. **SMP 升级通道的物理承载**：MCUmgr SMP 目前仅经以太网 UDP 1337 承载，CAN / RS485 无对应 transport，现场若需经总线升级需另行评估（不影响引脚分配）。

---

本表与线上《STM32F765VGT6_引脚分配表》结构化数据一一对应；两者不一致时以线上表为准，并同步更新本文件。
