# [firmware] 以太网与 CAN3 适配

> 本文记录 Ethernet (IPv4 UDP) 与 CAN3 (bxCAN) 双向路由适配的设计、线路协议约定、诊断工具与实板验收计划。当前代码已完成编译与仿真测试，真实硬件接口尚未验收。

## 目的与关联需求

打通 Ethernet ↔ CAN3 的首条真实双向业务链路，在 `main` 既有的统一消息编解码、六口路由内核、`startup` 启动故障判定与 `run_led` 指示框架之上，接入原生 STM32 以太网驱动、IPv4/BSD UDP socket 与 CAN3 bxCAN 驱动。

关联需求：`FR-101`～`FR-106`、`FR-112`、`FR-114`、`NFR-001`、`NFR-013`。

## 设计范围

- Ethernet 使用 STM32 RMII 接口、Zephyr 原生以太网驱动、generic MII PHY（MDIO + PE4 低有效复位）、IPv4 与 BSD UDP socket；参考时钟与引脚复用按 `docs/baseline/STM32F765VGT6_引脚分配表_V1.0.md` 配置在应用 overlay（`firmware/boards/bianliu_comm_f765vg.overlay`）。
- 关闭 `CONFIG_ETH_STM32_HAL_USE_DTCM_FOR_DMA_BUFFER`，避免占用已分配给 SEGGER RTT 的 DTCM，DMA 描述符与缓冲由 Zephyr 原生 nocache 机制放入 SRAM `.nocache` 区域。
- CAN3 使用 STM32 bxCAN（`0x40003400`、APB1 bit13、中断 104～107、PB3/PB4、标准 11 位 ID、默认 500 kbit/s、DLC 8）。
- 链路适配器在 `startup.c` 完成安全 GPIO、D6 和路由内核初始化且无基线故障时启动；单口初始化失败或运行期故障只隔离对应端口，D6 保持 1 Hz（降级模式，不进入 4 Hz 基线故障）。
- 不实现自定义 TCP/IP 栈；不含多上位机、多 CAN 节点并行重组、运行期配置持久化（settings/NVS）、CAN1/CAN2、USB、RS485、存储或升级服务。

## 线路协议约定

本协议在统一消息 V1 基础上补齐原 SRS 未定义的 CAN 线路字段；对端需按本稿实现。标准 ID 分配为当前开发默认值，实板联调前按总线占用情况核实。

### 统一消息与 UDP

完整消息仍为 11 B 头加 0～1024 B 载荷。版本 1，标志只允许 bit0，所有多字节字段大端。UDP 序号=0、总数=1，CRC-16/CCITT-FALSE 覆盖头字节 0～8 与全部载荷，跳过 CRC 字段。基本格式见 [PROTOCOL_AND_ROUTER.md](../PROTOCOL_AND_ROUTER.md)。

默认试验网络配置（RFC 5737 文档网段）：

- 板侧：`192.0.2.1/24`（网关 `192.0.2.254`），业务 UDP 端口 `4242`。
- 固定对端：`192.0.2.2:4242`。只接受该 IP 和源端口的报文；不学习最后发送方、不广播、不在不同上位机之间复制报文。
- 超长（>1035 B）、非法头、CRC 错误、保留 ID（`0x0000`～`0x00FF`）或端口不可用都不进入业务转发。

### CAN ID 分配

| 方向 | 头 A | 头 B | 载荷帧 |
| --- | --- | --- | --- |
| DSP / 测试仪 → 通讯板 | `0x400` | `0x401` | `0x402`～`0x481` |
| 通讯板 → DSP / 测试仪 | `0x500` | `0x501` | `0x502`～`0x581` |

均为标准 11 位数据帧、DLC=8；不接受 RTR、扩展 ID、CAN FD。高 3 位区分方向，低 8 位为帧序号。`N = ceil(载荷长度 / 8)`，总帧数 `F = N + 2`，范围 `2`～`130`。0 字节消息也包含 A/B 两帧。

### 头帧 A 与头帧 B

| 帧 | 字节 | 含义 |
| --- | --- | --- |
| A | 0 | 版本 `0x01` |
| A | 1 | 统一消息标志（仅 bit0 有效） |
| A | 2～3 | 消息 ID，大端 |
| A | 4～5 | 整条载荷长度，大端（0～1024） |
| A | 6 | 总帧数 F（`2 + ceil(length/8)`） |
| A | 7 | 本次传输 token（8 位） |
| B | 0～1 | 链路 CRC，大端 |
| B | 2 | 同一 token |
| B | 3～7 | 必须为 `0x00` |

- `token` 由发送端逐条递增、允许回绕，不充当全局消息 ID，也不做全局去重。同一方向只允许一个发送者逐条发送；下一条消息必须在本条全部帧完成后开始。
- CRC 使用 CCITT-FALSE（poly=`0x1021`，init=`0xFFFF`，无反射、无最终异或）。先重建统一头前 9 B：`版本、标志、ID、序号=0、总数=F、长度`，再连接全部真实载荷；`token`、CAN ID、尾部补零和头帧 B 中的 CRC 不参与计算。
- 载荷帧序号从 2 递增，每帧 8 B，最后不足 8 B 的部分必须补零。重组完成后保留 ID、标志、载荷，并将输出结构体尾部清零；转发到 UDP 时归一化序号=0、总数=1，重新计算对应 CRC。

### 错误、超时与隔离策略

- 重组截止时间从头帧 A 到达开始固定为 **1000 ms**，后续帧不延长期限。
- 缺帧、错序、重复序号、错误 DLC、token 不匹配、非法总数、CRC 错或非零填充导致整条丢弃，不请求重传。
- 未完成且未超时时收到相同 token 的头帧 A 视为重复并丢弃；收到不同 token 的合法头帧 A 则清除未完成消息并开始新传输，便于错误后恢复。若原未完成消息已超时，收到相同 token 的合法头帧 A 也可正常重新开始。
- 接收队列（64 帧）溢出、端口关闭、链路失效或代次变化会清空重组状态，旧代次的完整消息也不能提交给路由器。
- 发送侧逐帧等待异步完成回调，不同时占用多个 mailbox，避免 ID 仲裁导致不同消息交错。默认单帧完成期限 `CONFIG_COMM_CAN_TX_TIMEOUT_MS`（100 ms）；失败后整条消息丢弃、停止控制器取消待发，再退避 250 ms。正常 bus-off 恢复使用原生 bxCAN 自动恢复能力（`CAN_MCR_ABOM`）。
- 若原生 `can_stop()` 失败，无法证明旧回调已取消，CAN 适配器保持隔离至系统复位，其余接口和 Shell 可继续使用。

### 独立已知向量

`ID=0x1234`、`flags=1`、`payload=00 7F 80 FF`、`token=0xA5`：

```text
400#01011234000403A5
401#3BEFA50000000000
402#007F80FF00000000

等价 UDP:
01 01 12 34 00 00 01 00 04 5B 0C 00 7F 80 FF
```

板侧发送时 CAN ID 改为 `0x500`/`0x501`/`0x502`，`token` 为板侧计数值，载荷等价。`tools/host_tool.py` 使用独立 Python `binascii.crc_hqx` 生成向量，固件使用 Zephyr `crc16_itu_t`。

## 诊断命令与主机工具

启用 `CONFIG_COMM_ETH_CAN3=y` 后，RTT Shell 新增：

- `links` / `links status`：查看 IPv4/UDP/对端/CAN3 配置以及两口的 `rx_frames`、`tx_frames`、`dropped`、`rx_timeout`、`crc_error`、`driver_error`、`tx_timeout`、`filtered`、`restarts` 计数。
- `links phy`：通过原生 PHY API 读取地址 1 的 ID、链路状态、速率与双工。
- `net iface`：Zephyr 原生网络接口查询（由 `CONFIG_NET_SHELL=y` 提供）。

主机离线向量与联调工具位于 `tools/host_tool.py`（仅依赖 Python 标准库，不自动烧录或操作 CAN 硬件）：

```powershell
python -B tools/host_tool.py selftest
python -B tools/host_tool.py can-encode --id 0x1234 --flags 1 --hex "00 7F 80 FF" --token 165 --output can-4bytes.json
python -B tools/host_tool.py can-encode --id 0x1234 --length 1024 --output can-1024.json
python -B tools/host_tool.py udp-send --id 0x1234 --flags 1 --hex "00 7F 80 FF"
python -B tools/host_tool.py udp-send --id 0x1234 --length 1024
python -B tools/host_tool.py udp-recv --timeout 30
python -B tools/host_tool.py can-decode captured-can.json
```

## 兼容性与限制

- 固定单个 UDP 对端（`192.0.2.2:4242`）、每方向单个 CAN 发送者。
- PHY 地址 `1` 依据原理图 strap 推定，reset 低有效、脉宽 `100 us`、释放后 `10 ms`，PHY 监控周期 `100 ms`；实板若不一致，应核对硬件后调整应用 overlay，不修改 Zephyr 驱动。
- 开发镜像仍从 `0x08000000` 启动，不修改 MCU option bytes。
- 无 CAN 对端 ACK 时，CAN3 `ready` 仅表示控制器可运行，不证明外部连线有效；首次发送可能等待完成超时并进入退避。

## 实板验收计划

以下硬件项目当前全部为 **未执行（待实板验收）**：

| 编号 | 操作 | 通过条件 |
| --- | --- | --- |
| T01 | 烧录当前构建 `firmware/build/primary/zephyr/zephyr.hex` 并独立回读 | `version`、`status`、`links`、`net iface` 可用；option bytes 未变；D6 保持 1 Hz |
| T02 | 连接隔离试验网，PC 网卡配置 `192.0.2.2/24` | `links phy` 读到有效 PHY ID（地址 1），链路速率/双工与交换机一致 |
| T03 | 不接 CAN 对端，发送非法 UDP、超长 UDP、保留 ID 与非对端流量 | Shell 持续可用，无错误转发；`filtered`/`dropped`/`unsupported` 计数正确 |
| T04 | 接入可 ACK 的 DSP 或 CAN 测试仪（500 kbit/s），核对共地、隔离供电与终端电阻 | CAN3 `ready=1`，无持续 bus-off/错误帧 |
| T05 | PC 分别发送 0、1、典型和 1024 B UDP 业务载荷 | CAN 仪收到 `0x5xx`、2～130 帧，字段/CRC/载荷匹配 |
| T06 | CAN 仪按工具生成的 `0x4xx` 帧发送 | PC `4242` 收到等价统一消息，CRC 正确，无同侧或源口回送 |
| T07 | 注入缺片、重复、乱序、CRC 错及超时，再发送合法消息 | 只丢弃受影响消息，计数准确递增，下一合法消息可恢复 |
| T08 | `route enable can3 off/on`；断开/恢复以太网；移除 CAN ACK | 关闭清队列，无旧代次泄漏；无 ACK 超时后隔离/退避，RTT 可用 |
| T09 | 30 min 双向混合载荷压力，保存 map、统计、PHY/CAN 错误和栈水位 | 无 CRC 数据错误/复位/D-Cache 一致性错误；记录 `eth`/`can3`/`comm_router` 实际栈水位 |

注：当前默认产品配置尚未启用 `CONFIG_CACHE_MANAGEMENT`（D-Cache/I-Cache），后续开启缓存后须重跑 T09。
