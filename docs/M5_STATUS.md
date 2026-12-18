# M5状态 0.6.0-m5

2026-11-16，M5接入外部SPI NOR、settings/NVS和两个LittleFS实例。SRS已明确普通SRAM384 KiB和独立DTCM128 KiB，历史256 KiB预算保留在旧阶段证据中。M5构建上限为普通SRAM384 KiB，320 KiB为资源审查预警值。

## 实现范围

- W25Q256使用Zephyr原生SPI3/SPI NOR及运行时SFDP，板级固定32 MiB容量、NVS/log/replay分区。
- 六口管理开关保存为settings/NVS版本化记录，config save/load/defaults显式操作，启动加载早于通信适配器启动。
- 两个LittleFS卷独立挂载/lfs/log和/lfs/replay，挂载使用NO_FORMAT，维护命令明确选择卷后格式化。
- 原生FS logging经storage log on启用，采用文本文件滚动，日志卷在该次启动保持挂载。
- 存储失败保留状态与错误，路由沿用既有端口隔离和队列语义。

## 自动验证

正式工程scripts/build.ps1 -Mode All已通过，六套QEMU测试共136/136项，CAN/UDP、USB和RS485三套PC工具selftest全部通过。

| 测试套件 | 通过项数 |
| --- | ---: |
| core | 66 |
| integration | 6 |
| usb | 14 |
| can_multi | 13 |
| rs485 | 16 |
| storage | 21 |

storage套件使用512 KiB原生flash simulator，覆盖六口开关的64种组合、NVS重扫、非法记录回退、保存失败保留旧值、两个LittleFS卷、空白卷挂载保持原状、显式格式化、文件同步和重挂载、写入/擦除故障隔离、同名自检文件保护、原生FS日志写入标记及日志卷维护锁定。保留区检查覆盖首尾2×8 B哨兵，生产固定分区另有编译和运行边界核验。

STM32生产构建无Kconfig、设备树或编译警告。开发镜像从0x08000000启动，MCUboot留待后续阶段。

| 资源 | 最终结果 |
| --- | ---: |
| BIN | 259904 B，253.8125 KiB |
| ELF text | 249628 B |
| ELF data | 10272 B |
| ELF bss | 268700 B |
| data+bss | 278972 B，272.4336 KiB |
| map普通SRAM分配，含对齐 | 279040 / 393216 B，272.5 / 384 KiB |
| 普通SRAM剩余 | 114176 B，111.5 KiB |
| DTCM分配 | 0 / 131072 B，0 / 128 KiB |

普通SRAM低于320 KiB预警值，实际栈水位和运行峰值留待实板记录。证据位于artifacts/m5，包括test-summary.json、各suite摘要与原始日志、firmware-memory.json、DMA/CAN/RS485/存储资源报告及ELF/HEX/BIN/map。既有里程碑与Zephyr依赖的最终完整性审计单独记录。

## 实板与后续

M0～M5均待实板验证，当前硬件状态为NOT_TESTED。M4已封存至milestones/m4，M5使用build/m5及artifacts/m5。按HARDWARE_TEST_SEQUENCE.md执行M0→M1→M2→M3→M4→M5，每阶段保存独立证据。

真实SPI电气、JEDEC/SFDP、16 MiB边界、断电恢复、日志轮转和六口并发负载留待实板执行。QEMU模拟Flash保留内容后的重新挂载用于软件恢复测试。

NOR采用延迟初始化和只读JEDEC/WIP预检，覆盖缺片、ID错误及当前忙状态。原生驱动的部分WIP等待缺少期限，预检后的初始化异常和运行期故障可能阻塞存储调用或FS日志线程，有限响应和恢复行为留待健壮性专项核验。已运行的路由线程无需存储锁。

storage status中的log_started仅记录本次启动已激活日志后端并锁定日志卷维护。原生FS日志后端内部写入错误和CORRUPTED状态缺少公开查询API，持续落盘状态须通过实际文件内容及实板故障测试确认。

当前持久化范围为六口管理开关。网络和总线参数动态配置、MCUmgr文件传输、MCUboot签名升级、对时和watchdog在后续里程碑接入。存储协议、命令和分区见M5_STORAGE.md，需求修订见SRS_V1.6-M5.md。
