# M3：CAN1/CAN2/CAN3

本阶段将 M1 的 CAN3 适配扩展为三个独立实例，复用 Zephyr 原生 CAN API、STM32 bxCAN 驱动和既有线路协议。真实总线、共享过滤器、中断、电气、ACK及bus-off恢复均待实板验证。

## 引脚与原生资源

| 接口 | RX/TX | 地址 | IRQ TX/RX0/RX1/SCE | APB1时钟 | 过滤器寄存器 |
| --- | --- | --- | --- | --- | --- |
| CAN1 | PD0/PD1 | 0x40006400 | 19/20/21/22 | bit25 | 自身，原生区域bank0～13 |
| CAN2 | PB5/PB6 | 0x40006800 | 63/64/65/66 | bit25与26 | master-can-reg=0x40006400，原生区域bank14～27 |
| CAN3 | PB3/PB4 | 0x40003400 | 104/105/106/107 | bit13 | 自身，独立区域bank0～13 |

本地STM32F765 SoC定义提供CAN1，CAN2/CAN3缺少的节点在应用overlay补齐。CAN2时钟使用原生RCC的组合掩码，保证初始化共享过滤器前CAN1时钟已打开；CAN1业务口管理关闭调用can_stop，不门控CAN1时钟。应用没有直接寄存器访问，也不修改原生驱动。

原生驱动用共享filter_mutex串行配置CAN1/CAN2过滤器；每实例容量为标准2、扩展1，应用只占用1个标准过滤器，不注册扩展过滤器，拒绝扩展业务帧。保留1个原生扩展槽位用于避开本地GCC对原生驱动零长度数组的边界告警，不代表应用启用扩展CAN协议。第一个标准半bank为CAN1/CAN3的bank1、CAN2的bank15；CAN2原生区域偏移为14。FMR分割依赖芯片复位和驱动行为，应用不自行写FMR。须按实板清单核实真实filter匹配及关闭CAN1后CAN2仍工作，不能用QEMU loopback代替此项。

本地原生源码依据：drivers/can/can_stm32_bxcan.c、drivers/can/Kconfig.stm32；属性说明见 [Zephyr bxCAN binding](https://docs.zephyrproject.org/latest/build/dts/api/bindings/can/st%2Cstm32-bxcan.html)。

## 消息与方向

全部CAN总线均500 kbit/s、标准11位ID、DLC8。方向一律相对本 MCU：外部节点→板使用0x400～0x481，板→外部节点使用0x500～0x581。CAN1/CAN2外部节点位于上位机侧，CAN3外部节点位于DSP侧，方向前缀不随分组反转。

A帧、B帧、token、CRC、填充及严格序号规则沿用 [M1协议](M1_PROTOCOL.md)，载荷0/1/1024 B分别为2/3/130帧，从A帧到达起绝对1000 ms。相同ID/token可同时出现在不同物理口，使用独立重组缓冲，分别扇出，不做跨口去重。保留ID不转发。

| 来源 | 可扇出目的（仅可用口） | 同侧隔离 |
| --- | --- | --- |
| CAN1 | USB、CAN3 | ETH、CAN2、RS485及自身 |
| CAN2 | USB、CAN3 | ETH、CAN1、RS485及自身 |
| CAN3 | ETH、CAN1、CAN2、RS485 | USB及自身 |

RS485暂未就绪，USB默认关闭，所以启动时实际可用路径少于完整六口路由。Ethernet→CAN3保持M1行为。

## 调度、隔离与统计

一个4096 B RX线程按三口轮询，每口每轮至多8帧、每轮让出1 ms；系统tick=1000 Hz。各口拥有64帧回调队列、独立重组/溢出计数/代次；过期、错误CRC或溢出只重置该口。入口16、目的每口16的路由队列不变，队列满丢新消息，其他目的口继续接收。

每口独立4096 B TX线程、mutex和完成sem；不共享一个可能被无ACK口阻塞的TX线程。共享RX线程以K_NO_WAIT尝试控制mutex，不等待对应口的100 ms发送完成期限。单帧已提交的物理发送可能在管理关闭过程中结束；后续分片检查代次，旧消息不继续发送。快速off/on也会触发本口stop/退避及RX失效。

tx_enqueued是路由入队，tx_messages仅在该消息全部CAN帧的原生异步回调成功后增加。总线ACK不是对端应用确认。任一帧失败/100 ms超时丢整条消息，无板内重传；对应控制器stop同步取消后退避250 ms。stop失败时只锁定该口至系统复位。bus-off恢复使用原生ABOM。真实恢复与时延必须实测。

## RTT诊断

```text
version
status
route status
route stats
links
links can
route enable can1 off
route enable can1 on
kernel thread stacks
```

links can只调用原生只读API，报告各控制器状态、TX/RX错误计数、核心时钟及原生过滤器容量（标准2、扩展1；应用使用标准1、扩展0）；状态0=error-active、1=error-warning、2=error-passive、3=bus-off、4=stopped。正常APB1配置应得到54 MHz，500 kbit/s由原生can_set_bitrate计算。ready表示控制器可用，不证明隔离侧供电、接线、终端或对端ACK正确。kernel thread stacks沿用原生Shell，压力测试后记录CAN_RX、三路TX、网络、USB及ISR栈余量。

## 自动验证及边界

tests/can_multi在mps2/an385运行三个独立的原生zephyr,can-loopback设备，同一生产can_link/router/codec代码；测试专用钩子仅用于丢一次完成通知、暂缓单口RX消费以造溢出。生产镜像不包含钩子或模拟口。

13项覆盖三口边界载荷、同侧隔离、并发相同ID/token、单口TX超时期间其他口双向收发、CAN1禁用时CAN2继续工作、快速off/on清半包、CRC/超时/溢出/非法DLC隔离、原生ID/IDE过滤与同源顺序。测试不模拟STM32寄存器、CAN1/CAN2共享FMR/时钟或真实总线关闭。实板按T21～T29执行。

scripts/host_tool.py的CAN JSON向量在三口通用；测试仪须选对物理通道，发送输入0x4xx、捕获输出0x5xx。脚本不控制未知USB-CAN硬件，也不自动烧录。
