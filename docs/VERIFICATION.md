# 验证记录

日期：2026-11-09；实板更新：2026-12-31。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 2026-12-31 的 PE10 运行灯版本开发 BIN 为 63,880 B；ELF `size` 为 text 63,428 B、data 440 B、bss 135,690 B，静态 RAM 136,130 B，均小于 384/256 KiB 预算。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。原工作区没有创建应用或构建输出；基线文件为原需求/引脚表的副本。
- `python tools/dev.py test`：41 项通过，2 项因 Windows 不允许创建符号链接而跳过。
- 本轮证据基于 `main` 的未提交工作树，不视为“当前提交”的合并验收。

## 实板验证

- 2026-12-31 使用 J-Link Commander/RTT Logger V10.12（S/N 已脱敏，SWD 1000 kHz）将开发镜像写入 STM32F765VG 并回读。HEX SHA-256 为 `2C91BE333A1A3681A24D91E281747146ED51B6F9216249B931EAA0FCEF8F6096`，BIN SHA-256 为 `E54A1726B8152DB10BFB7CEBE9E119C69499B469ED6590B431B4C9D0E3CE23DC`。
- RTT 通道 0 确认新版启动日志包含 `D6 running blink at 1 Hz`；`version` 返回 `bianliu_comm 0.1.0; protocol=1`；`status` 显示六口 `enabled=1 ready=0`、队列为 0。
- `run_led` Ztest 使用 `led_fake` 驱动在同一实板运行，6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s），覆盖 1 Hz/4 Hz 调度、重复设置、模式切换和驱动错误恢复。测试不驱动 PE10，不替代电气波形测量。
- PE10/D6 在 GPIOE `ODR` 上按约 500 ms 高、500 ms 低翻转；80 次、约 50 ms 间隔采样中，相邻边沿间隔为 9～10 个采样点。该结果是寄存器级输出测量，不等同于灯体光学或示波器波形测量。
- PC7、PD8 的 `ODR` 均为 0；PC6 的 `IDR` bit 6 为 1，未触发低有效过流。已读回 HSE bypass/PLL 锁定，系统时钟源为 216 MHz PLL。
- PE10 物理 4 Hz 故障路径未在实板上安全触发；从上电至本地状态可查的耗时未独立测量；`route enable usb off/on` 未判通过。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 尚未执行

启动耗时、灯体目视/光学与示波器波形、PE10 物理 4 Hz 安全故障注入、六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由本次编译、Ztest 或寄存器采样推断为通过。

## 待处理风险

当前启用 Cortex-M7 D-Cache，且 SEGGER RTT 的 `.rtt_buff_data` 位于可缓存写回 SRAM，`SEGGER_RTT_UNCACHED_OFF` 为 0。实板上启动日志与首次查询正常，但通过 J-Link 连续写入 RTT 下行缓冲时观察到旧字节回显。后续应把 RTT 放到 DTCM/非缓存区或采用一致的 cache 维护后，再重做完整 Shell 下行测试；本轮不将该开关测试记为通过。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
