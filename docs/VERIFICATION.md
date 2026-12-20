# 验证记录

日期：2026-11-09。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 约 58.7 KiB；静态 RAM 约 131.6 KiB，均小于 384/256 KiB 预算。精确数字以目标构建生成的 `zephyr.bin` 与 GNU size 输出为准。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。原工作区没有创建应用或构建输出；基线文件为原需求/引脚表的副本。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 尚未执行

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由本次编译结果推断为通过。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
