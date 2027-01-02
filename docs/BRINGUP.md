# SWD/RTT 上板与台架步骤

状态：**2027-01-02 RTT DTCM + 4 KiB 上行缓冲修复已在当前 `main` 基线上构建、烧录回读并通过实板回归；固件侧旧字节回显与 1 KiB 突发丢失已关闭。以下 2027-01-01 台架记录保留为 board/BSP 与既有接口基线，本次修复未重新测量并更改其未检/不检项结论。**

以下步骤保留作为后续新板联调的通用步骤；其中 PR #4 已列明的外部仪表、目检与断电冷启动项目按维护者决定在该 PR 不执行，未记为通过，后续接口功能验收不受影响。

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。RCC 寄存器已确认 HSE bypass/ready，PR #4 不再检查 PH0 物理波形。原始原理图未画出 VCAP1/VCAP2 连接；当前台架已由现场维护者确认通过飞线补接去耦电容，不修改基线原理图。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。当前配置把 RTT 控制块与环放入非缓存 DTCM：`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`；每次重编以 ELF/map 为准。不要连接 USART1 或 USB 作为控制台。
6. 正常复位后应看到 `Bianliu 0.1.0: ready`。执行 `version`、`status`、`route stats`，核对六口 enabled=1、ready=0；`route status` 的实时队列深度 `tx_queue` 与 `route stats` 的累计入队数 `tx_enqueued` 均为零。执行 `kernel thread stacks`，记录 `comm_router` 的未用栈字节数。
7. 测量 PC7=低、PD8=低，确认 DSP 侧 VBUS 未被本程序开启。正常启动时 PE10/D6 约 1 Hz 闪烁。其他模块初始化失败且 D6 可用时预期为 4 Hz。D6 初始化失败时应看到 `D6 unavailable`，以 RTT 错误日志为准。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。2027-01-02 的 RTT 修复构建已完成 off/on/status 与关闭后复位恢复验证。
9. 从上电至本地状态可查是否 ≤3 s，需要用实板计时；本轮编译不能证明该指标。

## 2027-01-02 RTT DTCM 修复复验

- 问题与根因：旧 `CONFIG_SEGGER_RTT_SECTION_CUSTOM=y` 将 RTT 控制块和上下行环置于可缓存 SRAM0，与 D-Cache 无一致性维护且共享 cache line；1024 B 上行环在 Shell 突发输出下还会实际丢写入。对照证据保存在本地未跟踪 `build/rtt-investigation/`。
- 配置：`firmware/prj.conf` 增加 `CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`，下行缓冲仍为 16 B；D-Cache/I-Cache 保持开启。map：`.dtcm_data @ 0x20000000`，`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`，DTCM 总计 4,280 B。
- 当前 `main` `2242f417...` + RTT 配置构建：BIN 64,872 B、SHA-256 `01DF34DC5878A9A7BFD75E876109BACF00BF0CC77C660ED746EC9B0619AC11E6`；HEX SHA-256 `8C35FCB2C4E6BAC8CC2D1561944088554BF933AE04898DE917D5C8530026B0D8`。构建 warning 0；J-Link Program & Verify 与独立回读一致（原始证据在未跟踪 `build/rtt-dtcm-pr-main/`）。
- RTT 回归：4 轮完整 9 条命令（`version`、`status`、`route status`、`route stats`、`kernel thread stacks`、USB off/status/on/status）。目标侧四轮均完整；3 轮 Logger 文件完整，另1轮 Logger 少捕获 `status`、`route stats`、`kernel thread stacks` 部分内容，但目标 `_acUpBuffer` 转储包含全部完整响应、提示符与回显，并继续正确执行 off/on。`route stats` 989 字符、六口计数零；`route status` 队列零。Trial4 RAM 转储 13/13 关键模式匹配，WrOff=RdOff=0xEBC。
- 开关与复位：off 后仅 USB `enabled=0 ready=0`，其余五口 enabled=1；on 后恢复 enabled=1。关闭后 SWD 复位，随后完整回归首条 route status 已显示 usb enabled=1 ready=0。
- 验收判读：固件侧 RTT 缓存一致性与缓冲压力问题已修复。JLinkRTTLogger V10.12 自身仍可能缓冲、强制结束丢尾部或捕获漏字符；出现异常应转储目标 `_acUpBuffer`（4096 B @ `0x20000010`）并按 WrOff/RdOff 核对，不得只凭 Logger 文件判固件失败。StrongCheck 热复位保留旧 ring，脚本从新启动日志基线统计。
## 2027-01-01 基线实板记录

- 台架：J-Link V9 S/N `150711394`，SWD 1000 kHz，VTref 3.29–3.31 V；CPUID `0x411FC270`，DBGMCU IDCODE `0x10016451`（DEV_ID `0x451`），Flash 1 MiB。`FLASH_OPTCR=0xFFFFAAFD` 未修改，`nDBANK=1` 为 single-bank。
- 当前 60,600 B 镜像烧录：`loadfile` 执行擦除、编程和 `Program & Verify`，影响一个 64 KiB 范围（`build/hw-flash-2663ce5.log`）；烧录前后 `FLASH_OPTCR` 均为 `0xFFFFAAFD`。
- 当前镜像独立只读回读：另起不含 `loadfile`、擦除或编程的 J-Link Commander 会话，日志记录 15 段 `CPU_ReadMem`（前 14 段各 4096 B，末段为对齐读取 3264 B），`savebin` 实际导出 `0x08000000–0x0800ECB7` 共 60,600 B，未出现 `Read from flash cache`（`build/hw-readonly-2663ce5-internal.log`）。导出文件 `build/flash-readback-direct-2663ce5.bin` 与 CI BIN 逐字节一致，SHA-256 为 `597226A996230E904F1526B37E9C074F36649C71E2A8B2A57BB8B817D0F3DA38`。
- 当前镜像启动与 Shell：RTT 输出 Zephyr 4.5.1 横幅、`Bianliu 0.1.0: ready; physical communication links disabled` 和 `USB VBUS disabled; RS485 DE inactive; D6 indicates degraded mode`；`version`、`status`、`route status`、`route stats`、`kernel thread stacks` 返回正确。六口均为 `enabled=1 ready=0 tx_queue=0/16` 且累计 `tx_enqueued=0`；`comm_router` 栈用量 1272/3072 B（unused 1800）；`route enable usb off/on` 只修改管理开关且 ready 始终为 0（`build/rtt-2663ce5-captured.log`）。RTT telnet 输入有少数字符丢失，脚本经重试和响应断言得到完整语义输出。
- 当前镜像安全 GPIO：只读寄存器采样得到 `GPIOC_ODR=0`（PC7=0）、`GPIOD_ODR=0`（PD8=0）、`GPIOC_IDR=0x00009D42`（PC6=1，低有效过流未触发）；18 次间隔 50 ms 采样中 PE10 ODR bit10 先连续 8 次为高、随后连续 9 次为低、再回到高电平，约每 500 ms 翻转（`build/hw-gpio-2663ce5.log`）。
- 历史 `bd90a57` 实板证据（60,480 B，BIN SHA-256 `EB12954A792C798C0CD3507B98EC466CD73F1B38E6B26EEC4ADEB0B212C07E26`）：首次执行 J-Link 擦除/编程、独立只读回读与完整启动/统计/管理开关核验；以下板级特性和注入项也记录于该历史提交，不替代当前提交的上述复验：
  - 时钟：实时 `RCC_CR=0x03077883`，`HSEON/HSERDY/HSEBYP/PLLON/PLLRDY` 均置位；`PLLCFGR=0x29403604`、`CFGR=0x0000940A`，`SystemCoreClock=216000000`。寄存器链路确认 HSE bypass 为预期配置，PH0 物理波形由维护者明确在 PR #4 不检并保持未验证。
  - 复位运行态 `GPIOE_IDR=0x00007BFD`，其中 PE4 为高；原理图确认 PE4 经 R21 连到带 R28 10 kΩ 上拉和 C17 0.1 µF 的 `NRST-8720`。
  - 复位原因：清除 `RCC_CSR.RMVF` 后读回 0；J-Link core-only 复位（`RSetType 1`）保持 0；J-Link 仅驱动复位脚（`RSetType 2`）得到 `0x04000000`（`PINRSTF`）；默认复位策略得到 `0x14000000`（`SFTRSTF|PINRSTF`）。此前粘滞值 `0x1E000000` 同时含 BOR/PIN/POR/SFTRST，不能代表单次原因。
  - SWD-only 复用：在持久 J-Link GDB Server 会话中把 PA15 切至 AF6（`GPIOA_AFRH=0x60000000`）、PB3/PB4 切至 AF11（`GPIOB_AFRL=0x000BB000`）后，目标继续运行，随后仍可再次暂停，并通过 RTT 执行 `version` 得到 `bianliu_comm 0.1.0; protocol=1`。复位后 `GPIOA_MODER=A8000000`、`AFRH=0`，`GPIOB_MODER=00000280`、`AFRL=0`。这是寄存器注入验证；CAN3/SPI3 真实 pinctrl 接入时仍需复验。
- VCAP：现场维护者确认 VCAP1/VCAP2 已飞线补接电容，硬件整改关闭；本轮不再补测电容参数、直流电压或纹波，相关数值仍为未取得。

## 维护者明确不检项（未验证，不阻塞 PR #4）

下列项目由维护者于 2027-01-01 明确不再检查；它们未执行、未验证，不得写成“通过”。

- PH0 的 8 MHz 幅度、边沿及上电稳定性；D6/PE10、PC7/PC6、PD8、PE4 在上电、NRST 和空闲状态下的波形与毛刺。
- PC7/VBUS_EN 及其后级、PC6、PD8、PE4 的静态电压；D6 极性和实际亮灭目检。
- VCAP1/VCAP2 电容参数、直流电压和纹波。
- 真实断电冷启动到首次可查询状态的外部计时；现有 1.181 s 是 J-Link 受控复位且含主机启停开销，不是断电冷启动证据。

## 后续接口阶段验收

六口真实物理收发、CAN3/SPI3 真实 pinctrl 与总线、Ethernet PHY/PE4 输出控制时序、USB 运行期保护、RS485 DE 时序和分片重组，以及最坏负载栈水位、看门狗和异常恢复，仍按各模块 PR 单独验收。

## 后续新板首次联调记录模板

记录芯片 ID、Flash 实际容量/bank 模式、复位原因、固件 SHA-256、8 MHz 输入、主时钟、PE10 极性、PC7/PD8/PE4 电平、RTT 输出与启动耗时。若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。当前版本不通过修改源代码或 option bytes 掩盖这些待核实事项。
