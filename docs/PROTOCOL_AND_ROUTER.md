# 消息与路由契约

## 线路格式

| 偏移 | 字节数 | 值 |
| ---: | ---: | --- |
| 0 | 1 | 版本 `01` |
| 1 | 1 | bit0 请求对端应答，其余必须为 0 |
| 2 | 2 | 消息 ID，大端 |
| 4 | 2 | 序号，大端，当前版本必须为 0 |
| 6 | 1 | 总数，当前版本必须为 1 |
| 7 | 2 | 载荷长度，大端，0～1024 |
| 9 | 2 | CRC，大端 |
| 11 | 长度 | 透明载荷 |

CRC-16/CCITT-FALSE：poly=0x1021，init=0xFFFF，refin=false，refout=false，xorout=0；覆盖字节 0～8，再连接全部载荷，跳过 CRC 字段。使用 Zephyr `crc16_itu_t()` 连续计算两段。`crc16_ccitt()` 的输入/输出反射行为不同，不用于该协议。

独立已知向量：

```text
"123456789" -> CRC 29B1
空载荷 ID=0100 flags=0:
01 00 01 00 00 00 01 00 00 7C 00
ID=1234 flags=1 payload=00 7F 80 FF:
01 01 12 34 00 00 01 00 04 5B 0C 00 7F 80 FF
```

解码只接受恰好一条完整帧，拒绝缺字节和多余字节；输出在失败时保持原值。序号非法或总数为零返回 `-EINVAL`，合法但尚未支持的分片组合返回 `-ENOTSUP`。错误版本返回 `-EPROTONOSUPPORT`，长度错误返回 `-EMSGSIZE`，CRC 错误返回 `-EBADMSG`。

编解码器保留对时 ID=0001 的 9 字节长度校验，但当前版本不校时。路由只接收 0100～FFFF，0000～00FF 返回 `-ENOTSUP`，不计入业务接收/字节数，仅计 `unsupported`。

## 路由与生命周期

上位机侧为 ETH/CAN1/CAN2/RS485，DSP 侧为 USB/CAN3。同侧不互转，不做去重、板内重传或持久化。每次成功提交只复制消息，调用者可立即复用输入缓冲。

`comm_router_init()` 从线程上下文调用一次，后续调用返回 `-EALREADY`。初始所有端口均为 `enabled=true, ready=false`，两者均为 true 时端口可用。

路由 API 先检查调用参数。非法端口、空指针、`report_tx` 的载荷长度超过 1024 或结果码为正时均返回 `-EINVAL`。其中 `submit(port, NULL)` 和 `submit_wire(port, NULL, n)` 不改变任何队列或计数。参数通过后，尚未初始化时返回 `-EACCES`。

消息或帧本身的长度错误属于内容校验失败。来源可用时，载荷超限或线路帧长度不符返回 `-EMSGSIZE`，并增加 `validation_errors` 和 `rx_dropped`。来源不可用时返回 `-ENETDOWN`，不增加这两项计数。

适配器应在线程中调用提交接口；ISR/驱动回调先放入适配器自己的原生队列。`submit` 在调用者栈上保留约 1 KiB 的消息副本，`submit_wire` 嵌套后约 2 KiB，后续适配器线程应预留足够栈空间，并通过真实栈水位测试确定最终大小。

一个路由线程处理入口队列，每条消息完整复制到对侧可用目的口的独立队列。所有队列深度固定 16，无堆分配。`submit` 和 `take_tx` 只使用 `K_NO_WAIT`；共享状态、计数和队列操作由 `k_spin_lock` 临界区串行化（单核上等于关中断），临界区内不调用驱动或文件系统。临界区内包含消息复制，上限如下，均为完整消息（1030 字节）量级：

| 入口 | 临界区内的复制 | 最多 |
| --- | --- | --- |
| `submit` | 调用者消息 → 入口项，入口项 → 入口队列 | 2 次 |
| 路由线程分发 | 入口项 → 每个可用对侧目的队列 | DSP 到上位机 4 次，反向 2 次 |
| `take_tx` | 目的队列 → 调用者缓冲 | 1 次 |

目标板上尚未实测临界区时长。测量时应覆盖 USB 或 CAN3 提交、ETH/CAN1/CAN2/RS485 均可用且队列均有空间的情况，此时同一临界区包含 4 次完整消息复制。根据实测结果决定是否把复制移出临界区。`submit_wire` 的解码在临界区之外完成。

- 调用参数有效但来源不可用时，两个提交入口均返回 `-ENETDOWN`，不计业务接收。
- 入口满返回 `-ENOBUFS`，丢弃新消息，不改变已排队顺序。
- 单个目的队列满只丢弃向该目的口的新副本，其他目的口继续投递。
- 空的目的队列返回 `-EAGAIN`；不可用目的口返回 `-ENETDOWN`。
- 管理禁用或 readiness 丢失，立即清空该口待发队列，并增加来源代次，使该口已接收、尚未分发的旧消息失效。重新启用后旧入口消息仍不转发。
- 已经由适配器取出的消息不再属于路由队列，后续真实适配器负责在端口禁用/掉线时停止未发送的物理传输，并恰好报告一次发送结果。
- 一个端口应只有一个 RX 提交者、一个 TX 消费者；调用顺序决定来源顺序。不同来源之间不承诺业务时序。

## 统计含义

| 字段 | 含义 |
| --- | --- |
| rx_messages / rx_bytes | 成功入入口队列的完整业务消息数 / 11+载荷字节数 |
| rx_dispatched | 完成一次扇出的入口消息数，即使当时没有可用目的口 |
| rx_dropped | 非法输入、入口满、或来源状态变化导致丢弃的消息数 |
| validation_errors | 编解码或内部消息合法性失败次数 |
| unsupported | 未支持的保留 ID 次数，不属于业务流量 |
| ingress_full | 入口队列满次数 |
| tx_enqueued | 成功进入该目的口队列的副本数，不能视为发送成功 |
| tx_messages / tx_bytes | 适配器报告发送成功的完整消息数 / 11+载荷字节数 |
| tx_dropped | 目的队列满、待发清理和适配器报告失败的总数 |
| tx_full / tx_errors / tx_purged | 上述三类发送丢弃的分类计数 |

`get_snapshot` 在一个临界区内复制所有端口状态（含 `enabled`、`ready`、`generation` 与当前队列深度）和 64 位计数，避免读取撕裂。统计单位是完整消息，CAN/RS485 物理分片帧数、重组超时和驱动状态计数由适配器维护（见 `comm_link_snapshot()`）。

为避免适配器线程在端口禁用/掉线并重新启用后误提交或误发送旧代次消息，路由额外提供三个带代次检查的接口：

- `comm_router_submit_at_generation(source, message, generation)`：仅当来源端口可用且当前代次等于 `generation` 时接受提交；否则返回 `-ENETDOWN` 且不修改校验失败/丢弃计数。
- `comm_router_submit_wire_at_generation(source, wire, length, generation)`：解码失败时同样仅在来源可用且代次匹配时计入 `validation_errors`/`rx_dropped`，否则返回 `-ENETDOWN`。
- `comm_router_take_tx_tagged(destination, message, generation)`：成功取出待发消息时一并返回目的端口当前代次，供适配器在真实发送前再次校验。

以太网 IPv4 UDP 与 CAN3 分片/重组协议细节见 [以太网与 CAN3 设计](feature-design/ethernet-can3.md)。
