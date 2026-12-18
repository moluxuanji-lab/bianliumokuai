# M0 SWD/RTT 上板步骤

状态：**未执行实板烧录、启动或电气验证。** QEMU 只验证通用代码行为。

本页用于第一步 M0 验收。当前根目录源码已是 M3，直接使用保留的 `artifacts/m0` 镜像完成本页步骤，再按 [完整测试顺序](HARDWARE_TEST_SEQUENCE.md) 验收 M1/M2/M3。不要用当前根目录构建脚本生成 M0。

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。原理图中 VCAP1/VCAP2 未画出连接，上板前核实实物满足芯片供电与去耦要求。确认 PH0 确有 8 MHz 有源输入。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为 M0 改动 option bytes。
3. 检查保留的 `artifacts/m0/firmware-memory.json`、SHA清单和设备树，加载 `artifacts/m0/zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。若需重建 M0，把 `milestones/m0` 的源码复制到新的独立目录，排除 build/artifacts 后运行其脚本。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。不要连接 USART1 或 USB 作为控制台。
6. 复位后应看到 `Bianliu 0.1.0-m0: M0 ready`。执行 `version`、`status`、`route stats`：六口 enabled=1、ready=0，业务计数为零。
7. 测量 PC7=低、PD8=低；确认 DSP 侧 VBUS 未被本程序开启。观察 PE10/D6 约 1 Hz 闪烁。初始化失败时预期为 4 Hz，查看 RTT 错误原因。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。
9. 从上电至本地状态可查是否 ≤3 s，需要用实板计时；本轮编译与仿真不能证明该指标。

## 首次联调记录

记录芯片 ID、Flash 实际容量/bank 模式、复位原因、固件 SHA-256、8 MHz 输入、主时钟、PE10 极性、PC7/PD8 电平、RTT 输出与启动耗时。若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

在下一阶段接口接入前，核对 USB 主从角色及数据线实际连线、LAN8720 strap/PHY 地址、CAN3 节点补充，以及内部 Flash 的真实擦除边界。M0 不通过修改源代码或 option bytes 掩盖这些待核实事项。
