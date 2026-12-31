# 验证记录

日期：2027-01-01。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

运行代码验证提交：`2663ce515bb43bd1a3ce805c1448273a588390e7`。其后的纯文档提交不改变固件二进制；合并前仍按贡献指南复验最终提交。

## 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 60,600 B；静态 RAM 134,723 B（text 60,220 / data 364 / bss 134,359），均小于 384/256 KiB 预算。CI `zephyr.bin` SHA-256 为 `597226A996230E904F1526B37E9C074F36649C71E2A8B2A57BB8B817D0F3DA38`，`zephyr.hex` SHA-256 为 `B2A803BE34C3536C57DE9BC2A6333E6CE45587FC6348CB99DF65A592096C2BF8`。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。Zephyr 工作区保持只读；基线文件未修改。
- 软件回归仅使用 `native_sim/native/64`，不使用 QEMU，也不替代实板结果。精确提交的 CI #53025115838 全绿：`message` 9/9、`router` 14/14、`startup` 11/11、桌面端 `ctest` 1/1、工具脚本 50/50。`startup` 11 项覆盖正常启动与 1 Hz 周期、三个安全 GPIO 各自不可用、三个安全 GPIO 各自配置失败、D6 不可用/配置失败/写入失败，以及 Router 初始化失败后 `status`、`route status`、`route stats`、`route enable` 返回 `Router unavailable (-13)` 且 `version` 仍可响应。故障由 fake `comm_startup_io`、日志捕获后端和 Shell dummy backend 注入，不等同于实板故障注入；正常 Router 下的 Shell 输出格式仍由实板正常路径覆盖。
- 当前提交实板验收见 [BRINGUP.md](BRINGUP.md)：J-Link/SWD 对 60,600 B 镜像执行擦除、编程和 `Program & Verify`；另起只读会话以 15 段 `CPU_ReadMem`（前 14 段各 4096 B，末段为对齐读取 3264 B，实际导出范围 `0x08000000–0x0800ECB7` 共 60,600 B），未出现 `Read from flash cache`，直接回读与 CI BIN 逐字节一致。RTT 正常路径核对启动横幅、六口状态、`tx_queue`/`tx_enqueued`、栈水位和 USB 管理开关；GPIO 寄存器确认 PC7=0、PD8=0、PC6=1、PE10 约每 500 ms 翻转。`bd90a57` 的时钟、复位原因和 SWD-only 复用等完整台架记录仅作为历史证据保留，不替代当前提交复验。PR #4 已列出的外部仪表、目检与断电计时项目由维护者明确决定本轮不检，保持未验证且不阻塞；后续接口功能验收不受此决定影响。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 维护者明确不检项（未验证，不阻塞 PR #4）

维护者于 2027-01-01 明确不再检查 PH0 物理波形、GPIO 静态电压/上电毛刺、D6 目检、真实断电冷启动计时，以及 VCAP 电容参数/电压/纹波。以上项目未执行或数值未取得，不由本次编译或 SWD/RTT 结果推断为通过。

## 后续功能阶段

六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实最坏栈水位验收仍按对应模块 PR 单独执行。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
