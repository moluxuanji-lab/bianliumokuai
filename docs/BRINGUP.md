# SWD/RTT 上板步骤

状态：**2026-12-31 已执行开发镜像与 `run_led` Ztest 实板运行、RTT 日志/查询、时钟寄存器读取及 PE10、PC6、PC7、PD8 实板观测。PE10 物理 4 Hz 故障路径和上电至状态可查耗时尚未验证。**

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。原理图中 VCAP1/VCAP2 未画出连接，上板前核实实物满足芯片供电与去耦要求。确认 PH0 确有 8 MHz 有源输入。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。不要连接 USART1 或 USB 作为控制台。
6. 复位后应看到 `Bianliu 0.1.0: ready`。执行 `version`、`status`、`route stats`：六口 enabled=1、ready=0，业务计数为零。
7. 测量 PC7=低、PD8=低；确认 DSP 侧 VBUS 未被本程序开启。观察 PE10/D6 以 1 Hz 闪烁（亮 500 ms、灭 500 ms）；其它初始化失败且 LED 可用时预期为 4 Hz（亮 125 ms、灭 125 ms），并查看 RTT 错误原因。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。
9. 从上电至本地状态可查是否 ≤3 s，需要通过实板独立计时；本轮尚未测量该指标。

## 首次联调记录

2026-12-31 使用 J-Link Commander/RTT Logger V10.12（S/N 已脱敏）完成首次联调，目标供电约 3.28～3.30 V：

- 芯片：STM32F765VG；SW-DP ID `0x5BA02477`，AHB-AP ID `0x74770001`；CPUID `0x411FC270`，`DBGMCU_IDCODE=0x10016451`。
- Flash：容量寄存器 `0x1FF0F442` 读回 `0x0400`，即 1024 KiB。烧录镜像的 SHA-256 为 `2C91BE333A1A3681A24D91E281747146ED51B6F9216249B931EAA0FCEF8F6096`；烧录时 Program & Verify 通过，独立回读应用 Flash 前 63,880 B 与 `zephyr.bin` 的 SHA-256 `E54A1726B8152DB10BFB7CEBE9E119C69499B469ED6590B431B4C9D0E3CE23DC` 完全一致。
- 时钟：`RCC_CR=0x03077883` 表明 HSE 已就绪且 PLL 锁定；`RCC_PLLCFGR=0x29403604` 对应 HSE bypass、PLLM=4、PLLN=216、PLLP=2；`RCC_CFGR=0x0000940A` 的 `SWS=2` 表明系统时钟来自 PLL，即 216 MHz。
- RTT：清空旧 RTT 控制块后，通道 0 输出 `Bianliu 0.1.0: ready; physical communication links disabled` 和 `USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz`。`version` 返回 `bianliu_comm 0.1.0; protocol=1`；`status` 显示六个端口均 `enabled=1 ready=0`、队列为 0。
- 实板 Ztest：`run_led` 测试镜像使用 `led_fake` 驱动，在 STM32F765VG 上 6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s），覆盖 1 Hz、4 Hz、重复设置、模式切换及驱动错误恢复；该测试不驱动 PE10，不替代电气波形观测。
- 电气：PC7 与 PD8 的 `ODR` 均为 0；PC6 的 `IDR` bit 6 为 1（低有效过流输入未触发）。PE10 配置为推挽输出，GPIOE `ODR` bit 10 按约 50 ms 间隔连续采样呈有规律翻转：80 个样本中相邻边沿间隔为 9～10 个采样点，对应约 500 ms 亮、500 ms 灭。寄存器级输出已实测；灯体目视亮度和实际电压波形未测量。
- 未完成：安全触发并观察 PE10 物理 4 Hz 故障路径；从上电至本地状态可查的独立耗时测量；RTT 下行连续输入在当前 D-Cache 配置下出现旧字节回显，故 `route enable` 开关测试未判通过。

若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。当前版本不通过修改源代码或 option bytes 掩盖这些待核实事项。
