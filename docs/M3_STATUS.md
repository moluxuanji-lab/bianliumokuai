# M3状态：0.4.0-m3

在M2基础上接入CAN1/CAN2，CAN3使用同一通用适配器。目标使用原生STM32 bxCAN驱动；CAN2/CAN3缺失节点在应用overlay补齐，Zephyr源码空间保持只读。

## 本轮实现

- CAN1 PD0/PD1、CAN2 PB5/PB6、CAN3 PB3/PB4，500 kbit/s、标准11位ID、DLC8，沿用M1分片协议；每口独立消息状态和统计。
- CAN2通过master-can-reg引用CAN1过滤器地址，原生RCC组合时钟掩码同时开启CAN1/CAN2门控；关闭CAN1业务口不门控共享时钟。
- 一个公平RX线程、三个独立TX线程，避免共享RX等待单口TX完成mutex；64帧RX队列/口、16条路由目的队列/口。
- links can通过原生API查询三路状态、错误计数、核心时钟和过滤器容量。生产镜像不包含测试钩子。

## 软件证据

正式目录已通过73项QEMU测试：core40、原生CAN3/UDP集成6、USB adapter14、三路原生CAN loopback专项13；PC CAN/UDP与USB流工具自检通过。原始逐项结果保存在artifacts/m3/test-summary.json及各套日志。

最终STM32目标构建无Kconfig/设备树/编译警告：BIN 206980 B（202.13 KiB），GNU size data+bss=253637 B（247.69 KiB），符合384/256 KiB预算，静态预算剩余8507 B。资源见firmware-memory.json；链接器RAM region为253724 B，包含对齐填充。构建核对三路CAN的实际编译DTS地址、IRQ、时钟掩码、pinctrl、500 kbit/s与CAN2 master属性，保存can-board-resources.json；Ethernet DMA nocache证明继续保留。

原生驱动在扩展过滤器容量=0时触发本地GCC零长度数组边界告警，最终配置保留1个原生扩展槽位，应用不注册扩展过滤器、仍只接受标准业务帧。该目标专用配置修正后重新编译通过；73项QEMU所用生产适配逻辑与测试配置未改变。构建脚本现会拒绝生产编译告警；差异已同步M3_CAN.md及SRS_V1.4-M3.md。

## 实板状态与剩余工作

**M0/M1/M2/M3全部待实板验证。** M2完整源码、60项测试、ELF/HEX/BIN/map和完整构建已封存milestones/m2；原artifacts/m0/m1/m2和build目录不覆盖。M3仅写build/m3、artifacts/m3。

QEMU使用三个独立原生CAN loopback设备，不模拟STM32寄存器、共享FMR、CAN1/CAN2时钟或真实bus-off；不能证明实物引脚、电气、ACK、ISR或硬实时指标。实物须按T21～T29单独确认过滤器/时钟共享、三路边界载荷、并发隔离、单口无ACK/总线关闭及压力后的栈水位。

USB默认关闭，M2主从角色/供电/线序待核定、DTR门控、实验VID/PID及失效后系统复位的限制保持不变。RS485仍未接入；内部双镜像/状态区、LittleFS挂载与RS485 DE控制职责仍留待专项确认。

下一步为RS485；当前256 KiB静态预算余量已较小，增加缓冲和线程前需重新核算，必要时先优化应用资源。真实五口并发吞吐、30 min压力与实际栈余量必须上板测量。
