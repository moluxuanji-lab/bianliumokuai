# M2 USB 业务接口

软件接口已实现，实板枚举、DSP 互通、电气保护时序及性能尚未验证。

## 线路协议

沿用统一消息：version=1、flags 仅 bit0、ID 大端、seq=0、total=1、payload_len 大端、CRC 大端、payload。CRC-16/CCITT-FALSE 覆盖前9字节和实际载荷，跳过 CRC 字段。USB CDC 是连续字节流，0/1/1024 B 载荷分别占11/12/1035 B；读写调用、64 B bulk 包和消息边界之间没有固定关系。

解析器使用静态1035 B 缓冲，支持拆包、粘包和逐字节输入。半包绝对时限200 ms，不随后续字节延长。超长或非法头按字节滑动搜索；CRC 错不提交路由。协议缺少 magic，偶然看似合法的错误前缀可能使解析器等待到200 ms，发送端应在错误后等待超时再发完整消息。不会改动载荷、自动应答或重传。

## 原生适配与线程

目标使用原生 USB Device Next、STM32 UDC 和单 CDC-ACM UART 中断 API。USB 仅用于业务，RTT 保留 Shell；不启用 USB console、SMP、DFU 或文件传输。实验 VID/PID=FFFF/0002 不是量产标识，正式使用前替换 Kconfig 的 COMM_USB_VID/PID。

UART 回调仅收发有界字节块，RX 进入32×64 B 静态队列，带接收时刻和路由代次；应用线程每5 ms处理至多8块，完成解析和路由提交。完整消息先通过原路由入口及每口深度16的队列，再逐条送往 UART。过期代次不复用，溢出隔离 USB，其他口继续工作。没有动态分配应用消息内存。

USB ready = 维护供电已开启 + Device 已配置 + Host DTR 有效 + 管理开关开启 + 无锁定故障。DSP Host 必须支持 CDC-ACM 并置 DTR；波特率115200是虚拟线路参数，不决定 USB 总线速率。

## 供电与锁定

PC7 高有效，上电默认低；PC6 低有效。过流 GPIO 回调先关闭 PC7，再锁定路由；线程随后停止 UDC 并清理应用队列。线程还轮询 PC6，补查启动时已有效的故障。真实断电延迟和引脚极性须示波器验证，QEMU 结果不证明电气保护。

本轮沿用 SRS 的 MCU Device / DSP Host 假设。原理图中的 VBUS 电源、USB 主从职责及 D+/D− 网络需要到货后核对。未核定前不要执行 `usb power on`；也不要把 PC VBUS 与板上供电直接并接。

```text
usb status
route status
usb power on
links
route stats
usb power off
```

`usb power on` 是实物核定后的显式维护动作；`route enable usb on` 不自动供电。开关/锁定不持久化。过流、断线/挂起、配置后总线复位、Host DTR 下降、禁用/代次变化、RX 队列溢出、发送失败或200 ms发送超时后，USB 锁定且 PC7 关闭。本阶段必须系统复位后重新开启；`usb power off` 后同样需要复位才能重新使用。枚举前首次 USB reset 被允许。

## 原生能力边界

本地源码 `subsys/usb/device_next/class/usbd_cdc_acm.c` 的 UART API 没有 tx_complete，也没有清空内部 FIFO 的公开 API。不能把 `uart_fifo_fill()` 的返回值称为对端接收完成。因此 `tx_messages/tx_frames` 仅表示全部消息字节已被驱动接收，`tx_enqueued` 仍仅表示路由目的队列入队。物理总线 ACK、DSP 业务处理和掉线瞬间的已提交字节不能据此确认。

锁定至系统复位防止残留 FIFO 被下一会话继续发送。本轮不访问驱动私有结构、不补丁 Zephyr，自动重连和只复位 USB 的恢复暂缓。参考 [Zephyr 官方 CDC-ACM 文档](https://docs.zephyrproject.org/latest/services/connectivity/usb/device_next/cdc_acm.html)。

## PC 工具

`python scripts/usb_tool.py selftest` 和 `vectors --output <目录>` 只用标准库，不操作硬件。生成0/1/1024 B线路消息、独立流解析自检；完整向量随 artifacts/m2/vectors 保存。

实物电气核定、M0/M1验收后，可按测试夹具接线，用 PC Host 临时代替 DSP。可选 `python -m pip install pyserial`，再运行 `python scripts/usb_tool.py bridge-check --port COM7`；PC 网卡须192.0.2.2/24，工具占用UDP4242，测试期间保持DTR，逐项核对 USB→ETH 和 ETH→USB 的0/1/1024 B。退出后须复位 MCU 再开新会话。该命令没有在当前无实板环境执行。

USB/CAN3 在同侧，因此 USB 输入不会回送 CAN3；ETH 输入会独立扇出 USB 和 CAN3。现有 CAN/UDP 测试工具继续保留。
