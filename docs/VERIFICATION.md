# M0 验证记录

日期：2026-11-09。版本：0.1.0-m0。Zephyr 4.5.0、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## 已执行

- Ztest 在 `mps2/an385` / QEMU 执行：**20 项通过，0 失败、0 跳过**，其中编解码 9 项、路由 11 项。
- 6 个来源各以 0、17、1024 字节载荷注入，逐一核对 16 条合法转发路径，共 48 条路径/载荷组合；来源及同侧口无回送。
- 覆盖完整消息边界、独立 CRC 向量、损坏和非法输入；同源顺序、输入复制所有权、入口/目的队列满、端口禁用/恢复、旧来源代次失效，以及发送成功/失败独立计数。
- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护，QEMU 测试启用软件栈哨兵。
- 开发 BIN 约 58.7 KiB；静态 RAM 约 131.6 KiB，均小于 384/256 KiB 预算。精确数字以最终交付的 `artifacts/m0/firmware-memory.json` 为准。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。原工作区没有创建应用或构建输出；基线文件为原需求/引脚表的副本。

## 可复现证据

`artifacts/m0/tests-qemu.log` 保存完整控制台结果，`test-summary.json` 列出全部测试；`tests.config` 保存测试的实际配置。`firmware-configure.log`、`firmware-build.log`、`firmware-size.log` 与 ELF/HEX/BIN/map/.config/设备树共同保存目标构建证据。

`source-sha256.json` 记录代码、板级、测试和构建脚本的摘要，`SHA256SUMS.txt` 记录交付产物摘要。运行 `scripts/build.ps1 -Mode All` 可在应用本地重新生成上述结果。

## 尚未执行

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由本次仿真或编译结果推断为通过。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，所以移至测试配置，并修订 NFR-014。Ztest 默认会选择硬件保护，测试配置显式关闭 `TEST_HW_STACK_PROTECTION` 后启用 `STACK_SENTINEL`。

SDK QEMU 的缺失运行库通过当前进程 PATH 引用本机已有 Git/UCRT 运行库解决；未修改 SDK 或系统 PATH。测试脚本在收到成功标记后发送 QEMU 标准退出序列，确认进程正常退出，测试失败或超时仍判为失败。
