# 实板到货后的验证顺序

当前均为 **待实板验证**。依次使用M0 → M1 → M2 → M3 → M4 → M5镜像，每阶段独立验收并保存结果后再扩展。每次烧录会替换开发应用，从0x08000000启动。正式目录为Project/FireSystem/bianliumokuai/firmware。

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
| T21 | 保存M2验收结果后加载artifacts/m3/zephyr.hex，USB仍关闭 | version=0.4.0-m3，RTT/ETH/CAN3保留；PC7/PD8低；CAN1/CAN2状态可查询 |
| T22 | 分别核对CAN1 PD0/PD1、CAN2 PB5/PB6的收发方向、隔离侧电源、共地与各自终端，接入三个独立通道 | 三口500 kbit/s、标准11位ID、DLC8；links can显示原生时钟/状态和错误计数；有对端ACK后无持续错误 |
| T23 | CAN1业务off/on期间，持续CAN2→CAN3及CAN3→CAN2；再互换CAN1/CAN2 | CAN1关闭不影响CAN2共享时钟与过滤器；各自错误计数与过滤匹配独立；不靠修改原生驱动解决不匹配 |
| T24 | CAN1/CAN2各发送0/1/1024 B输入0x4xx，核对CAN3输出0x5xx；CAN3反向发送同样载荷 | 四条合法CAN间转发路径完整、CRC与载荷一致；CAN1与CAN2同侧不互送；USB关闭时不投递USB |
| T25 | 两路上位机CAN同时使用相同消息ID与token，发送不同载荷 | CAN3收到两条独立完整消息，无拼接污染；保留各来源内顺序，不要求跨来源固定顺序或去重 |
| T26 | 对单口注入CRC错、非法DLC/序号、缺片及1 s半包超时，其他口发送正常消息 | 只影响该口重组，统计正确，下一合法消息恢复；其他CAN、ETH和RTT持续工作 |
| T27 | 单口移除对端ACK或受控制造总线关闭，持续其他CAN双向流量，再恢复对端 | 受影响口每帧100 ms完成期限、250 ms退避；完整消息不重传；其他口不等待该完成sem；实测bus-off/ABOM恢复及真实时延 |
| T28 | 半包或发送中route enable can1/can2 off/on，含快速切换 | 旧代次RX半包与待发消息失效，已提交单帧允许在关闭中结束；不继续旧消息后续分片，其他口不清队列 |
| T29 | 三路CAN加ETH并发30 min混合载荷，USB仅在M2电气验收后加入；执行kernel thread stacks | 保存各口抓包/错误/丢弃、实际吞吐与时延、CAN_RX/三路TX/USB/网络/ISR栈余量；无异常复位、CRC污染或共享过滤器串扰，记录资源瓶颈 |
| T30 | 保存M3结果后加载artifacts/m4/zephyr.hex；先不接RS485对端，检查RTT | version=0.5.0-m4，links rs485可查，PD8默认低且无主动探测帧，USB仍关闭；原ETH/CAN功能可用 |
| T31 | 核对PB14 TX/PB15 RX、PD8连到DE/RE的真实极性、隔离侧电源及终端，接入单对端原始帧测试仪 | 双方19200/8N1；确认高TX低RX；板目的地址2，对端1；仪器不重复追加CRC，不开启Modbus事务自动应答 |
| T32 | 对端在就绪后至少等待5 ms，依次发送0/1/240/241/1024 B的完整输入ADU片列 | CAN3收到完整等价消息；USB仅在已验收且启用时接收；ETH/CAN1/CAN2同侧无回送；五片总时间小于2 s |
| T33 | CAN3发送0/1/1024 B到板，对端捕获RS485；USB输入在M2电气通过后补测 | 对端地址1，1/1/5 ADU、双层CRC/载荷/顺序正确；无对端ACK假设；入队与全部TC后成功计数分离 |
| T34 | 示波器测PB14最后停止位与PD8下降、DE建立、ADU间静默；注入接近t1.5/t3.5的字节间隔 | 默认10 us建立参数满足实际器件；TC后降DE，相邻空闲≥t3.5；记录软件时间戳/抖动容差，不能用QEMU代替微秒精度结论 |
| T35 | 注入地址/功能不匹配、CRC错、乱序/重复/token切换、2 s缺片、非法间隔/超长及UART错误 | 错误仅影响RS485相应消息，统计与恢复正确；其他口保持工作；对端调度保证半双工互斥，不声称碰撞检测 |
| T36 | 半包/活动发送期间route enable rs485 off/on，含快速切换 | DE降为接收，停止装载，当前硬件字节经TC排空，250 ms退避后恢复；旧片列/代次/队列不泄漏；缺失TC则锁定待系统复位 |
| T37 | 保持外部总线繁忙、制造受控后端发送故障，同时持续其他路由 | 忙等待到2 s丢本条且健康UART可恢复；TC200 ms失约或DE/后端故障只锁RS485；其他目的口继续收发 |
| T38 | 六口已分别验收后做30 min混合载荷，包含RS485目的队列饱和，读取kernel thread stacks | 记录map、各线程/ISR栈余量、实际吞吐/时延/满队列丢弃，验证满队列只丢新消息且其他口不阻塞；不要求超过19200物理带宽时零丢包 |
| T39 | 保存M4结果后核对W25Q256型号、电源、PC10 SCK/PC11 MISO/PC12 MOSI、PA15 CS，加载artifacts/m5/zephyr.hex | version=0.6.0-m5，原六口状态可查询，USB默认关闭，storage status可用 |
| T40 | 首次空白NOR启动，读取storage status和config show，保存RTT错误 | flash_ready=1、settings_ready=1，六口默认管理位图0x3F；空白LittleFS卷mounted=0并报告错误，卷内容保持原状，路由继续工作 |
| T41 | 备份需要保留的数据，先执行storage format log ERASE、storage test log，再分别对replay执行 | 所选卷格式化、挂载和64 B读写/同步/回读通过；另一卷和NVS内容保持，分别记录耗时及错误 |
| T42 | route enable rs485 off后config save，config defaults后config load，再断电重启 | RAM默认恢复后再次load为已保存关闭状态；重启在适配器启动前应用保存值，USB供电默认关闭；最后恢复并保存需要的测试配置 |
| T43 | 记录JEDEC EF4019、SFDP容量和寻址能力，执行超过0x1000000地址的专项读写/回读 | 32 MiB容量正确，16 MiB边界两侧无地址回卷或数据别名；当前64 B文件自检覆盖实际分配位置，边界专项需诊断构建或后续大文件工具，证据具备前保留未执行 |
| T44 | storage log on后触发版本、端口开关及受控错误日志，持续并发业务 | 后续原生文本日志写入/lfs/log，原生时间戳/模块/级别可读；运行足够日志量验证64 KiB/最多64个的轮转，文件读取证据待文件维护工具接入后补齐 |
| T45 | 日志启用后执行storage format log ERASE，再操作replay自检；重启后在启用日志之前维护log | 日志卷格式化返回忙，replay自检可独立运行；重启后日志默认关闭并可明确格式化 |
| T46 | 持续ETH/CAN3流量，受控注入NOR访问或单卷挂载故障，再运行storage status/retry | 记录具体错误、响应时延、路由连续性与恢复路径；原生WIP无期限等待可能使存储线程停滞，有限时间故障响应留待健壮性验收；分别核对缺片/ID错预检和运行期故障 |
| T47 | 在配置保存及文件同步的不同阶段受控断电，重新启动，检查已确认记录和两个卷 | 系统可查询，配置为有效旧值/新值或报告错误并采用默认值；挂载失败保持卷内容，记录实际掉电恢复结果及NOR状态 |
| T48 | 六口混合负载与存储维护/日志并发30 min，读取kernel thread stacks并保存统计 | 记录路由丢弃、吞吐、最大时延、存储耗时及线程/ISR栈余量，含普通SRAM384 KiB和DTCM独立使用情况；无异常复位和数据污染 |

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

每步记录日期、板号、固件SHA-256、设备/版本、载荷、预期/实际、通过/失败和RTT/抓包/波形路径。证据放入`hardware-results/<板号>/<日期>/`，保留M0～M5镜像及SHA清单，填写HARDWARE_RESULTS_TEMPLATE.md。

重建旧阶段时，把对应milestones源码复制到新的独立目录，排除build/artifacts，再运行脚本。M5使用build/m5、artifacts/m5，M4已封存至milestones/m4。USB见M2_USB.md、CAN见M3_CAN.md、RS485见M4_RS485.md、存储见M5_STORAGE.md。RS485离线向量由scripts/rs485_tool.py生成，使用支持原始ADU及精确间隔的仪器在2 s内发送五片。
