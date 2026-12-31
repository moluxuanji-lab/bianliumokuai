# 验证记录

日期：2027-01-01。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 60,480 B；静态 RAM 134,723 B（text 60,100 / data 364 / bss 134,359），均小于 384/256 KiB 预算。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。Zephyr 工作区保持只读；基线文件未修改。
- 软件回归仅使用 `native_sim/native/64`，不使用 QEMU，也不替代实板结果。
- 实板 J-Link/SWD 烧录、回读、RTT 启动、时钟/GPIO 寄存器核对、复位原因和 SWD-only 复用验证见 [BRINGUP.md](BRINGUP.md)。这些记录不包含未执行的波形和冷启动测量。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 尚未执行

PH0 物理波形、GPIO 静态电压/上电毛刺、D6 目检与真实断电冷启动计时；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实最坏栈水位验收。以上不由本次编译或 SWD/RTT 结果推断为通过。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
