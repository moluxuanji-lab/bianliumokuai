# SWD/RTT 上板步骤

状态：**2027-01-02 已在 STM32F765VG 上复验新的 RTT DTCM + 4 KiB 上行缓冲配置，固件侧旧字节回显和 1 KiB 突发丢数据已修复；正常启动日志、9 条 Shell 命令/响应、USB off/on 与复位恢复已有当前构建实板证据。PE10 4 Hz 仅有调试器注入证据，真实安全事件触发和独立冷上电计时仍未完成。**

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。原理图中 VCAP1/VCAP2 未画出连接，上板前核实实物满足芯片供电与去耦要求。确认 PH0 确有 8 MHz 有源输入。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。当前配置把 RTT 控制块及环放在非缓存 DTCM：`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`；每次重编后以 ELF/map 为准。不要连接 USART1 或 USB 作为控制台。
6. 复位后应看到 `Bianliu 0.1.0: ready`。执行 `version`、`status`、`route stats`：六口 enabled=1、ready=0，业务计数为零。
7. 测量 PC7=低、PD8=低；确认 DSP 侧 VBUS 未被本程序开启。观察 PE10/D6 以 1 Hz 闪烁（亮 500 ms、灭 500 ms）；其它初始化失败且 LED 可用时预期为 4 Hz（亮 125 ms、灭 125 ms），并查看 RTT 错误原因。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。2027-01-02 已在新 RTT 配置上通过。
9. 从上电至本地状态可查是否 ≤3 s，需要独立冷上电计时。2027-01-02 仅测得 SWD 复位到状态回复的主机耗时 791～831 ms（目标 uptime_ms=450～480），不能替代冷上电仪器计时。

## 2027-01-02 RTT 修复复验

- 背景：原 `df9b066` 的 `CONFIG_SEGGER_RTT_SECTION_CUSTOM=y` 把 RTT 放在可缓存 SRAM0，控制块和上下行环共享 cache line 且无 cache 维护；上行环仅 1024 B，Shell 突发输出会实际丢数据。根因对照见 `build/rtt-investigation/rtt-root-cause-report.md`。
- 修复：`firmware/prj.conf` 增加 `CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`。新 BIN 68,152 B，SHA-256 `CF413CA07BFDB58C798A36C3C19DC84616ACBC32B682A3ED34A436A389F14DDE`；HEX SHA-256 `5643C13596F2D3D709D1D2C4C0CC980114FAA5AF51CBAD1EBAF48622D50EE33E`。map：`.dtcm_data @ 0x20000000`，`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`，DTCM 共 4,280 B。J-Link Program & Verify 与独立回读 SHA-256 一致。
- RTT 实板回归：3 轮，每轮执行 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、`route enable usb off`、`route status`、`route enable usb on`、`route status`。第 1、3 轮 Logger 文件完整匹配 9 条命令/响应和提示符；第 2 轮 Logger 捕获文件漏了部分回显/一条即时回复，但目标 `_acUpBuffer` 转储包含全部完整响应、正确回显及 `Port usb administrative enable=1 (RAM only)` 延迟日志，且后续状态改变。三轮目标侧输出均完整，`route stats` 959 字符、六口计数全零。
- 开关与复位：USB off 后 `usb enabled=0 ready=0`，其余五口 enabled=1；on 后恢复 enabled=1。关闭后复位，`status` 再次显示 `usb enabled=1 ready=0`。
- 验收判读：固件 RTT 缓存一致性风险已关闭；`JLinkRTTLogger V10.12` 自身仍可能因缓冲、强制结束或捕获竞态造成文件尾部/单字符伪影。遇到该现象，应使用 J-Link `savebin` 转储 `_acUpBuffer`（4096 B @ `0x20000010`）并按控制块 WrOff/RdOff 核对目标 RAM；不得只凭 Logger 文件宣布固件丢包。热复位 StrongCheck 会保留旧 ring，脚本须先建立新启动日志基线。
## 首次联调记录

2026-12-31 使用 J-Link Commander/RTT Logger V10.12（S/N 已脱敏）完成首次联调，目标供电约 3.28～3.30 V：

- 芯片：STM32F765VG；SW-DP ID `0x5BA02477`，AHB-AP ID `0x74770001`；CPUID `0x411FC270`，`DBGMCU_IDCODE=0x10016451`。
- Flash：容量寄存器 `0x1FF0F442` 读回 `0x0400`，即 1024 KiB。烧录镜像的 SHA-256 为 `2C91BE333A1A3681A24D91E281747146ED51B6F9216249B931EAA0FCEF8F6096`；烧录时 Program & Verify 通过，独立回读应用 Flash 前 63,880 B 与 `zephyr.bin` 的 SHA-256 `E54A1726B8152DB10BFB7CEBE9E119C69499B469ED6590B431B4C9D0E3CE23DC` 完全一致。
- 时钟：`RCC_CR=0x03077883` 表明 HSE 已就绪且 PLL 锁定；`RCC_PLLCFGR=0x29403604` 对应 HSE bypass、PLLM=4、PLLN=216、PLLP=2；`RCC_CFGR=0x0000940A` 的 `SWS=2` 表明系统时钟来自 PLL，即 216 MHz。
- RTT：清空旧 RTT 控制块后，通道 0 输出 `Bianliu 0.1.0: ready; physical communication links disabled` 和 `USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz`。`version` 返回 `bianliu_comm 0.1.0; protocol=1`；`status` 显示六个端口均 `enabled=1 ready=0`、队列为 0。
- 实板 Ztest：`run_led` 测试镜像使用 `led_fake` 驱动，在 STM32F765VG 上 6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s），覆盖 1 Hz、4 Hz、重复设置、模式切换及驱动错误恢复；该测试不驱动 PE10，不替代电气波形观测。
- 电气：PC7 与 PD8 的 `ODR` 均为 0；PC6 的 `IDR` bit 6 为 1（低有效过流输入未触发）。PE10 配置为推挽输出，GPIOE `ODR` bit 10 按约 50 ms 间隔连续采样呈有规律翻转：80 个样本中相邻边沿间隔为 9～10 个采样点，对应约 500 ms 亮、500 ms 灭。寄存器级输出已实测；灯体目视亮度和实际电压波形未测量。
- 当时未完成（后续进展见 2027-01-02 复验记录）：安全触发并观察 PE10 物理 4 Hz 故障路径；从上电至本地状态可查的独立耗时测量；旧 D-Cache 配置下 RTT 下行出现旧字节回显，故首次联调未将 `route enable` 判通过。

若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。当前版本不通过修改源代码或 option bytes 掩盖这些待核实事项。
