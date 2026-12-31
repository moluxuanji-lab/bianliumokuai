# SWD/RTT 上板步骤

状态：**未执行实板烧录、启动或电气验证。**

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。原理图中 VCAP1/VCAP2 未画出连接，上板前核实实物满足芯片供电与去耦要求。确认 PH0 确有 8 MHz 有源输入。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。不要连接 USART1 或 USB 作为控制台。
6. 正常复位后应看到 `Bianliu 0.1.0: ready`。执行 `version`、`status`、`route stats`，核对六口 enabled=1、ready=0；`route status` 的实时队列深度 `tx_queue` 与 `route stats` 的累计入队数 `tx_enqueued` 均为零。执行 `kernel thread stacks`，记录 `comm_router` 的未用栈字节数。
7. 测量 PC7=低、PD8=低，确认 DSP 侧 VBUS 未被本程序开启。正常启动时 PE10/D6 约 1 Hz 闪烁。其他模块初始化失败且 D6 可用时预期为 4 Hz。D6 初始化失败时应看到 `D6 unavailable`，以 RTT 错误日志为准。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。
9. 从上电至本地状态可查是否 ≤3 s，需要用实板计时；本轮编译不能证明该指标。

## 首次联调记录

记录芯片 ID、Flash 实际容量/bank 模式、复位原因、固件 SHA-256、8 MHz 输入、主时钟、PE10 极性、PC7/PD8 电平、RTT 输出与启动耗时。若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。当前版本不通过修改源代码或 option bytes 掩盖这些待核实事项。
