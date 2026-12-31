# SWD/RTT 上板与台架步骤

状态：**当前开发镜像已完成实板 SWD 烧录、RTT 启动与软件可观测项核验；尚缺需要外部仪表的波形、电压、毛刺和真实断电冷启动记录。**

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。确认 PH0 确有 8 MHz 有源输入。原始原理图未画出 VCAP1/VCAP2 连接；当前台架已由现场维护者确认通过飞线补接去耦电容，不修改基线原理图。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。不要连接 USART1 或 USB 作为控制台。
6. 正常复位后应看到 `Bianliu 0.1.0: ready`。执行 `version`、`status`、`route stats`，核对六口 enabled=1、ready=0；`route status` 的实时队列深度 `tx_queue` 与 `route stats` 的累计入队数 `tx_enqueued` 均为零。执行 `kernel thread stacks`，记录 `comm_router` 的未用栈字节数。
7. 测量 PC7=低、PD8=低，确认 DSP 侧 VBUS 未被本程序开启。正常启动时 PE10/D6 约 1 Hz 闪烁。其他模块初始化失败且 D6 可用时预期为 4 Hz。D6 初始化失败时应看到 `D6 unavailable`，以 RTT 错误日志为准。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。
9. 从上电至本地状态可查是否 ≤3 s，需要用实板计时；本轮编译不能证明该指标。

## 2027-01-01 实板记录

- 台架：J-Link V9 S/N `150711394`，SWD 1000 kHz，VTref 3.29–3.31 V；CPUID `0x411FC270`，DBGMCU IDCODE `0x10016451`（DEV_ID `0x451`），Flash 1 MiB。`FLASH_OPTCR=0xFFFFAAFD` 未修改，`nDBANK=1` 为 single-bank。
- 镜像：`zephyr.hex` 写入后 J-Link Program & Verify 通过；60,480 B 独立回读与本地 BIN 逐字节一致，SHA-256 为 `EB12954A792C798C0CD3507B98EC466CD73F1B38E6B26EEC4ADEB0B212C07E26`。
- 启动与 Shell：RTT 输出当前镜像的 Zephyr 4.5.1 横幅、`Bianliu 0.1.0: ready; physical communication links disabled` 和 `USB VBUS disabled; RS485 DE inactive`；`version`、`status`、`route status`、`route stats`、`kernel thread stacks` 返回正确。六口均为 `enabled=1 ready=0 tx_queue=0/16` 且累计 `tx_enqueued=0`。
- 时钟：实时 `RCC_CR=0x03077883`，`HSEON/HSERDY/HSEBYP/PLLON/PLLRDY` 均置位；`PLLCFGR=0x29403604`、`CFGR=0x0000940A`，`SystemCoreClock=216000000`。寄存器链路确认 HSE bypass 为预期配置，PH0 物理波形仍待示波器。
- 安全 GPIO：PC7=0、PD8=0；`GPIOC_IDR[6]=1`（低有效过流未触发）。PE10 在 250 ms 连续采样中约每 500 ms 翻转。复位运行态 `GPIOE_IDR=0x00007BFD`，其中 PE4 为高；原理图确认 PE4 经 R21 连到带 R28 10 kΩ 上拉和 C17 0.1 µF 的 `NRST-8720`。
- 复位原因：清除 `RCC_CSR.RMVF` 后读回 0；J-Link core-only 复位（`RSetType 1`）保持 0；J-Link 仅驱动复位脚（`RSetType 2`）得到 `0x04000000`（`PINRSTF`）；默认复位策略得到 `0x14000000`（`SFTRSTF|PINRSTF`）。此前粘滞值 `0x1E000000` 同时含 BOR/PIN/POR/SFTRST，不能代表单次原因。
- SWD-only 复用：在持久 J-Link GDB Server 会话中把 PA15 切至 AF6（`GPIOA_AFRH=0x60000000`）、PB3/PB4 切至 AF11（`GPIOB_AFRL=0x000BB000`）后，目标继续运行，随后仍可再次暂停，并通过 RTT 执行 `version` 得到 `bianliu_comm 0.1.0; protocol=1`。复位后 `GPIOA_MODER=A8000000`、`AFRH=0`，`GPIOB_MODER=00000280`、`AFRL=0`。这是寄存器注入验证；CAN3/SPI3 真实 pinctrl 接入时仍需复验。
- VCAP：现场维护者确认 VCAP1/VCAP2 已飞线补接电容，硬件整改关闭；当前没有录得电容参数、直流电压或纹波数值。

## 仍需仪表或人工闭环

- 示波器测 PH0 的 8 MHz 幅度/边沿，并在上电和 NRST 过程中观察 D6/PE10、PC7/PC6、PD8、PE4 的空闲电平与毛刺。
- 万用表复核 PC7/VBUS_EN 及其后级、PC6、PD8、PE4 的静态电压；目检 D6 极性和实际亮灭。
- 人工断开并重新接通电源，外部计时到首次可查询状态，核对 ≤3 s；现有 1.181 s 是 J-Link 受控复位且含主机启停开销，不是断电冷启动。
- 后续真实接口、最坏负载栈水位、看门狗和异常恢复仍按各模块 PR 单独验收。

## 首次联调记录

记录芯片 ID、Flash 实际容量/bank 模式、复位原因、固件 SHA-256、8 MHz 输入、主时钟、PE10 极性、PC7/PD8/PE4 电平、RTT 输出与启动耗时。若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。当前版本不通过修改源代码或 option bytes 掩盖这些待核实事项。
