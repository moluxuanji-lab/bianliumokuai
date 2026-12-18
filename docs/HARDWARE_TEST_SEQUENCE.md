# 实板到货后的验证顺序

当前均为 **待实板验证**。先用原 M0 镜像确认硬件基础，再加载 M1，独立验收后再加载 M2；每次烧录会替换现有开发应用。所有镜像从 0x08000000 启动，不修改 option bytes。正式目录为 Project/FireSystem/bianliumokuai/firmware，桌面旧副本不作为开发入口。

| 编号 | 操作 | 通过条件 |
| --- | --- | --- |
| T00 | 核对型号、供电、地、VCAP/去耦、8 MHz 有源输入及 SWD/NRST | 实物满足芯片供电要求，可稳定读取 MCU ID |
| T01 | 加载 `artifacts/m0/zephyr.hex`，复位前打开 RTT 通道 0 | version=0.1.0-m0，status 可用，六口 ready=0 |
| T02 | 按 M0 `BRINGUP.md` 测量 PC7、PD8、PE10 | PC7/PD8 低；D6 降级 1 Hz；启动≤3 s 单独计时 |
| T03 | 保存 M0 实板结果后加载 `artifacts/m1/zephyr.hex` | version=0.2.0-m1，status/links/net iface 可用 |
| T04 | 连接隔离试验网，PC 网卡配置 192.0.2.2/24 | links phy 可读有效 ID，地址1，链路速率/双工与交换机一致 |
| T05 | 不接 CAN 对端，执行非法 UDP 和非对端流量测试 | Shell 持续可用，无错误转发；业务统计与过滤计数正确 |
| T06 | 接入可 ACK 的 DSP 或 CAN 测试仪，500 kbit/s，核对共地、隔离侧供电、终端电阻 | CAN3 ready=1，无持续 bus-off/错误帧 |
| T07 | PC 分别发送 0、1、典型和1024 B UDP 业务载荷 | CAN 仪收到 0x5xx、2～130 帧，字段/CRC/载荷匹配 |
| T08 | CAN 仪按工具生成的0x4xx帧发送，PC等待UDP | PC 4242 收到等价统一消息，CRC 正确，无同侧或源口回送 |
| T09 | 注入缺片、重复、乱序、CRC错及超时，再发送合法消息 | 只丢弃受影响消息，计数增加，下一合法消息可恢复 |
| T10 | route enable can3 off/on；断开/恢复以太网；移除 CAN ACK | 关闭清队列，无旧代次泄漏；无 ACK 超时后隔离/退避，RTT 可用 |
| T11 | 30 min 双向混合载荷压力，保存 map、统计、PHY 与CAN错误记录 | 无 CRC 数据错误/复位/缓存一致性错误；记录实际栈水位 |
| T12 | M1验收保存后，断开 USB，对照实物核定 MCU Device/DSP Host、D+/D−、PC6/PC7及VBUS电源 | 确认USB电平、Host职责和供电方向；未知或不匹配时停止USB上电，先修订硬件/SRS |
| T13 | 加载 artifacts/m2/zephyr.hex，保持USB断开，读取RTT与测量电平 | version=0.3.0-m2，PC7低、PD8低，usb status power=0，USB ready=0；M1接口可用 |
| T14 | 使用经核定的测试夹具/Host供电方案，执行 usb power on，再由Host完成枚举并置DTR | 单个业务CDC，描述符匹配实验FFFF/0002，USB ready=1；无console/SMP/DFU；不能把PC VBUS与板供电直接并接 |
| T15 | 单会话内双向发送0/1/1024 B及61/64 B切分、合并写入 | USB→ETH载荷一致且CAN3不回送；ETH→USB与CAN3独立扇出；完整1035 B能通过 |
| T16 | 注入CRC错、非法头、超长、半包超时；等待200 ms后发合法帧 | 错误不转发，计数增加，合法后续帧能恢复，RTT/其他口持续可用 |
| T17 | 示波器记录受控PC6低有效故障与PC7变化，持续ETH/CAN3流量 | PC7立即拉低，USB隔离且fault锁定，其余口正常；记录实际延迟，禁止用真实短路替代受控故障注入 |
| T18 | 分别测试DTR下降、挂起/断线、配置后reset、route enable usb off/on、usb power off | 清应用队列，USB锁定，不能重新开启；系统复位后再开新会话；无旧代次数据进入新会话 |
| T19 | 停止Host读取造成发送背压或使用调试注入故障，持续ETH/CAN3流量 | USB驱动接收超时200 ms后隔离；tx_enqueued与驱动接收计数分离；不把驱动接收称为DSP确认 |
| T20 | 单会话30 min混合载荷压力，并在会话结束后复位 | 保存USB抓包、载荷比对、统计、栈水位；无错误复位；真实性能及实时性有测量证据 |

T00 原理图中的 VCAP1/VCAP2 未画出连接，必须核实实物；T04 的 PHY 地址1依据原理图 strap 推定，若实板不一致，应核对原理图与实物后修改应用 overlay，不能通过修改 Zephyr 驱动掩盖。

## PC 命令示例

在正式 `firmware` 目录运行，所有工具均不自动烧录或操作 CAN 硬件：

```powershell
python .\scripts\host_tool.py selftest
python .\scripts\host_tool.py can-encode --id 0x1234 --flags 1 --hex "00 7F 80 FF" --token 165 --output can-4bytes.json
python .\scripts\host_tool.py can-encode --id 0x1234 --length 1024 --output can-1024.json
python .\scripts\host_tool.py udp-send --id 0x1234 --flags 1 --hex "00 7F 80 FF"
python .\scripts\host_tool.py udp-send --id 0x1234 --length 1024
python .\scripts\host_tool.py udp-recv --timeout 30
python .\scripts\host_tool.py can-decode captured-can.json
```

CAN JSON 的 `frames` 数组每项包含 `id`、`dlc`、`data`。把生成的帧按序输入测试仪，每条消息总时间小于 1 s；130 帧不宜逐帧手动点击。捕获文件使用相同结构，`can-decode` 会验证帧顺序和 CRC。PC 工具只绑定固定对端地址与端口；未配置该 PC 网卡时，系统会直接拒绝绑定。

无 CAN 对端 ACK 时，M1 CAN3 的 ready 只表示控制器可运行，不证明外部连线有效；首次发消息可能等待完成超时并进入退避。这属于需要通过 T06/T10 验证的硬件情况。

## 结果记录

每步记录：日期、实板编号、固件 SHA-256、测试设备/版本、载荷与报文、预期、实际、通过/失败、RTT/抓包文件路径。建议把现场证据放入 `hardware-results/<板号>/<日期>/`，保留 M0/M1/M2 的原始镜像与 SHA 清单。逐项填写 HARDWARE_RESULTS_TEMPLATE.md。

如果需要重建 M0/M1，把对应 milestones 中的源码复制到新的独立目录，排除 build/artifacts，再运行其中构建脚本，避免覆盖归档证据。M2 当前脚本只写 build/m2、artifacts/m2。M2详细限制和PC命令见 M2_USB.md。
