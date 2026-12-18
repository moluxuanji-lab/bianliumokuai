# M4状态：0.5.0-m4

在M3基础上接入RS485，USART1 PB14/PB15，PD8方向控制，19200/8N1。复用原生UART中断、GPIO、CRC和内核，不启用DMA或Modbus子系统，不修改Zephyr源码。

## 实现与验证范围

- 六口适配器均已编写；USB保持默认关闭，实际可用性由各适配器状态控制。固定分组及入口/目的队列深16不变。
- RS485采用0x64透明RTU形状封装，token+重复11 B头+240 B载荷片，双层CRC，1024 B为5个ADU；借用重组消息立即复制到路由，单收发线程和静态缓冲。
- 原生TC后关闭DE再计ADU完成，全部ADU成功后才计整条发送。正常取消排空当前硬件字节后可恢复；缺失TC或后端故障仅锁定RS485，其他口继续工作。
- 完成时间戳分帧、UART错误/CRC/溢出/禁用与忙总线隔离。RX绝对重组2 s、TX逐ADU启动预算2 s及每ADU软件等待200 ms，在途ADU可使TX总时间到约2.2 s加调度抖动；RX片列优先。

正式目录已通过115项QEMU测试：core66（含RS485 codec13、RTU framer13）、UDP/CAN3 integration6、USB adapter14、CAN multi13、RS485 adapter16；三套PC工具自检通过。逐项结果保存在artifacts/m4/test-summary.json及各原始日志。

最终STM32生产构建无Kconfig/设备树/编译警告：BIN 215116 B（210.07 KiB），data+bss=260888 B（254.77 KiB），低于384/256 KiB预算；静态预算仅余1256 B（约1.23 KiB）。链接器RAM region为260956 B，包含对齐填充。详细资源见firmware-memory.json。后续存储阶段不得直接堆叠默认线程/缓冲，应先审查map及实板栈水位。UART引脚/时钟/IRQ/PD8检查保存rs485-board-resources.json，既有CAN及Ethernet DMA检查继续保留。

## 实板与需求差异

**M0～M4全部待实板验证。** 已封存milestones/m3完整源码、73项测试证据、ELF/HEX/BIN/map及构建；artifacts/m0～m3和原build目录保持不动。M4只写build/m4、artifacts/m4。

QEMU的RS485适配层后端是测试专用实现；RTU纯逻辑使用合成时间戳，不模拟真实USART TC、IRQ抖动、DE波形或RS485总线。不能将软件通过记为电气/实板验收。

PD8并非USART1硬件DE，原生Modbus公开RAW接口不等于透明串口API，因此本阶段由应用管理DE并明确修订历史引脚说明；8N1、软件完成时间戳、目的地址非来源认证、无总线仲裁等边界见M4_RS485.md和SRS_V1.5-M4.md。默认10 us DE建立参数与2344 us保护仍需真实波形核验。

板到后按HARDWARE_TEST_SEQUENCE.md执行M0→M1→M2→M3→M4，M4为T30～T38。正常启动未主动发送探测消息。USB供电/角色/线序及M2失效后复位限制继续保留。

后续依次settings/NVS、LittleFS，再MCUmgr/MCUboot与健壮性；在存储前核定内部Flash擦除/双镜像/状态区与LittleFS挂载，并重新评估内存。
