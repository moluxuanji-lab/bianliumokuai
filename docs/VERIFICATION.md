# 验证记录

日期：2027-01-01。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 60,480 B；静态 RAM 134,723 B（text 60,100 / data 364 / bss 134,359），均小于 384/256 KiB 预算。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。Zephyr 工作区保持只读；基线文件未修改。
- 软件回归仅使用 `native_sim/native/64`，不使用 QEMU，也不替代实板结果。
- 实板 J-Link/SWD 烧录、CRC 一致性比对、独立只读回读、RTT 启动、时钟/GPIO 寄存器核对、复位原因和 SWD-only 复用验证见 [BRINGUP.md](BRINGUP.md)。其中独立只读会话记录 15 段 `CPU_ReadMem`（14×4096 B + 1×3136 B）覆盖 60,480 B，每段均先由目标读取，未出现 `Read from flash cache` 的下载缓存命中，导出内容与 BIN 逐字节一致。PR #4 已列出的外部仪表、目检与断电计时项目由维护者明确决定本轮不检，保持未验证且不阻塞；后续接口功能验收不受此决定影响。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 维护者明确不检项（未验证，不阻塞 PR #4）

维护者于 2027-01-01 明确不再检查 PH0 物理波形、GPIO 静态电压/上电毛刺、D6 目检、真实断电冷启动计时，以及 VCAP 电容参数/电压/纹波。以上项目未执行或数值未取得，不由本次编译或 SWD/RTT 结果推断为通过。

## 后续功能阶段

六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实最坏栈水位验收仍按对应模块 PR 单独执行。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
