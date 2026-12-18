# M5 外部NOR、配置与文件系统

版本0.6.0-m5，2026-11-16。正式工程位于Project/FireSystem/bianliumokuai/firmware，M5输出在build/m5及artifacts/m5。M0～M4的源码和交付证据在各自milestones目录，实板测试按阶段顺序执行。

## 板级与分区

W25Q256通过SPI3连接，PC10为SCK、PC11为MISO、PC12为MOSI，PA15为低有效片选。设备树size使用bit单位，32 MiB为0x10000000 bit。原生SPI NOR运行时SFDP负责设备能力发现，应用核对容量和JEDEC EF4019。原理图中的SPI网络标号应结合MCU引脚复用核对，实际外设为SPI3。

NOR设备使用zephyr,deferred-init。应用先通过原生SPI API只读发送9F检查JEDEC ID，再发送05检查WIP忙状态，确认可用后调用device_init启用原生NOR驱动。缺片或ID错误返回ENODEV，忙返回EBUSY，可通过storage retry重试。原生初始化已执行且失败时，需要重新启动后重试。

| 区域 | 起点 | 长度 | 用途 |
| --- | --- | --- | --- |
| 首预留 | 0x000000 | 0x40000 | 保留 |
| NVS | 0x040000 | 0x40000 | settings配置 |
| log | 0x080000 | 0x600000 | LittleFS日志卷 |
| replay | 0x680000 | 0x1000000 | LittleFS回放暂存卷 |
| 尾预留 | 0x1680000 | 0x980000 | 保留 |

Flash page layout设置4096 B，settings/NVS使用64个4 KiB扇区。NVS启用数据CRC。NVS挂载可能进行原生元数据恢复、垃圾回收及相应扇区擦除，CONFIG_NVS_INIT_BAD_MEMORY_REGION保持关闭。

## 启动和故障状态

路由初始化后、通信适配器启动前，main线程尝试加载六口管理开关。配置缺失、不可读或非法时采用默认管理位图0x3F。卷挂载失败会报告卷错误，已成功加载的端口配置继续生效。启动后的配置和文件维护操作在独立存储线程执行，FS日志由原生日志处理线程写入。

只读预检避免缺片时MISO全1使原生驱动在首次WIP检查中持续等待。原生SPI NOR的部分WIP等待缺少完成期限，运行期故障可能使存储工作线程或原生FS日志处理线程停滞，已运行的路由线程无需获取存储锁。预检之后的初始化异常和运行期总线故障恢复须实板验证，有限时间故障响应属于后续健壮性工作。

两个LittleFS实例分别挂载/lfs/log与/lfs/replay，挂载标志包含FS_MOUNT_FLAG_NO_FORMAT。空白卷首次启动出现挂载失败属于预期维护状态，操作员先查询错误，再明确选择卷进行格式化。每个卷的状态独立查询和维护。

普通SRAM384 KiB位于0x20020000～0x2007FFFF，独立DTCM128 KiB位于0x20000000～0x2001FFFF。M5构建硬上限为普通SRAM384 KiB，320 KiB为预警值。firmware-memory.json同时记录data+bss和包含对齐的普通SRAM区域分配。实板使用kernel thread stacks保存线程栈余量，后续资源调整以这些数据为依据。

## 配置

settings键comm/route保存一个4 B记录。

| 字节 | 内容 | 有效范围 |
| --- | --- | --- |
| 0 | 布局版本 | 1 |
| 1 | 六口管理开关位图 | 0x00～0x3F |
| 2～3 | 保留 | 0 |

位0～5对应ETH、CAN1、CAN2、RS485、USB、CAN3。缺失记录采用0x3F。长度、版本、位图和保留字段校验失败时采用默认值并报告错误。handler可锁存读取和格式错误，原生后端跳过的坏记录可能表现为缺失并使用默认值。USB供电为独立RAM维护状态，每次启动默认关闭。

```text
config show
route enable rs485 off
config save
config load
config defaults
config show
```

route enable即时修改RAM中的端口状态。config save显式保存当前六口管理开关。config load重新读取并应用，调用端口管理接口时会触发既有代次失效和队列清理。config defaults仅恢复RAM默认值，保存默认值需要再次执行config save。网络、CAN速率、RS485地址和时限仍通过构建配置调整。

## 卷维护

```text
storage status
storage retry
storage format log ERASE
storage format replay ERASE
storage test log
storage test replay
```

format擦除所选卷的现有内容，随后重新挂载。执行前备份需要保留的文件，选定目标卷并核对命令。日志持久化启用后，该次启动对日志卷格式化返回忙，重新启动后在启用日志前维护。回放卷保持独立。

storage test在所选卷创建m5-check.tmp，完成64 B写入、同步和回读验证，再清理本次创建的文件。遇到同名文件时保留已有文件并报告错误。storage retry重新核验并尝试挂载失败卷，RAM端口设置保持当前值。首次启动存储不可用、稍后重试恢复时，读取已保存的管理开关需要显式config load。

## 原生持久化日志

```text
storage log on
route enable rs485 off
route enable rs485 on
```

默认保持RTT日志可用，storage log on在日志卷成功挂载后启用原生LOG_BACKEND_FS，保存后续日志。文件使用log.0000等原生命名，单文件64 KiB、最多64个，采用原生覆盖轮转策略。内容为原生格式化文本，时间戳来自当前启动周期。

FS日志后端持有内部文件和状态，公开API缺少关闭与重置入口。应用因此在启用后保持日志卷挂载，重启后再允许维护格式化。原生后端写入与同步发生在日志处理线程，路由和中断上下文仅提交日志缓冲。

storage status中的log_started是本次启动激活日志后端并锁定日志卷维护的标记。该状态只记录激活动作，持续写入成功须检查实际文件内容。原生后端内部写入错误和CORRUPTED状态缺少公开查询API，实板应通过读取日志和受控故障测试核验落盘与恢复结果。

## 验证与后续

scripts/build.ps1 -Mode Storage构建并运行QEMU原生flash simulator、settings/NVS及LittleFS测试。模拟Flash为512 KiB，使用缩小的测试分区，避免占满mps2/an385的4 MiB RAM。测试覆盖同一应用存储实现，生产DTS的32 MiB容量及固定分区另外检查并输出storage-board-resources.json。

QEMU结果记录于storage-summary.json及storage-qemu.log，配置/FS重挂载使用保持内容的RAM模拟Flash。保留区隔离由首尾预留区的2×8 B哨兵及编译/运行分区边界检查共同验证。真实掉电、SPI电气、SFDP内容、超过16 MiB寻址、磨损及并发时延通过实板步骤T39以后确认。硬件状态在实测前为NOT_TESTED。

FS_MOUNT_FLAG_NO_FORMAT的接口定义见[Zephyr文件系统API](https://docs.zephyrproject.org/latest/doxygen/html/fs_8h.html)。本工程使用本机Zephyr 4.5.0源码核对SPI NOR运行时SFDP、settings/NVS扇区限制、NVS恢复以及FS日志后端生命周期，源码位置分别为drivers/flash/spi_nor.c、subsys/settings/src/settings_nvs.c、subsys/kvss/nvs/nvs.c和subsys/logging/backends/log_backend_fs.c。

回放卷本阶段提供文件系统和维护自检，MCUmgr上传、下载、hash及白名单在后续接入。内部Flash双镜像、独立状态区、MCUboot和签名升级在对应里程碑核定。业务消息继续通过六口路由流转。
