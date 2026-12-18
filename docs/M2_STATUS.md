# M2 状态：0.3.0-m2

本阶段新增 USB Device Next 单 CDC-ACM、11 B头字节流解析、半包绝对超时、USB路由适配、PC6过流与PC7默认关闭/显式维护供电。正式开发目录位于 Project/FireSystem/bianliumokuai/firmware。

## 软件验证

- QEMU mps2/an385：core 40项、原生 CAN/UDP integration 6项、USB设备后端 adapter 14项，共60项。最终结果以 artifacts/m2/test-summary.json 和各原始日志为准。
- USB后端为测试专用实现，同一生产 stream/usb_link/router 代码运行；未模拟 USB 总线和枚举，不证明 STM32 USB 中断、端点、电气或真实保护时序。
- PC协议/CAN工具自检、独立USB流工具自检；生成0/1/1024 B USB二进制与JSON向量。
- STM32目标开启原生STM32 UDC/CDC-ACM、ETH、CAN3，禁用测试后端与测试钩子；ELF/HEX/BIN/map、DTS、Kconfig、资源报告和散列清单随阶段产物保存。

正式目录完整构建已通过：60项QEMU测试全通过，PC工具自检通过，目标板无Kconfig/设备树/编译警告。BIN 201884 B（197.15 KiB），GNU size data+bss=238191 B（232.61 KiB）；预算393216/262144 B。最终数据见 artifacts/m2/firmware-memory.json，链接器RAM region值238236 B还包含对齐填充。Ethernet DMA继续由原生nocache区管理，位置由 dma-placement.json 记录。

## 阶段差异与实板状态

**M0/M1/M2 全部待实板验证。** M1完整源码、35项测试原始证据和构建已封存 milestones/m1；根 artifacts/m0、artifacts/m1及原构建目录保留。M2只写 build/m2、artifacts/m2。桌面旧M0副本保留不动。

USB默认不供电；主从角色、供电电压和方向、VBUS线、D+/D−须先实物核对。ready额外要求Host置DTR。实验VID/PID=FFFF/0002未分配，正式使用前替换。原生UART接口不提供发送完成/FIFO清空，因此tx成功仅为驱动接收；USB失效后锁定至系统复位，自动重连和维护仅复位USB后恢复暂缓。详见 M2_USB.md 和 SRS_V1.3-M2.md。

板到后按 HARDWARE_TEST_SEQUENCE.md 的T00～T20依次执行：M0基础 → M1 Ethernet/CAN3 → M2 USB；每步保存独立实测记录。软件编译及仿真不代替实板验收。

后续软件里程碑为 CAN1/CAN2，再接RS485；新增线程/队列应继续核算256 KiB静态RAM预算。本阶段不接入存储、升级、对时或持久化。
