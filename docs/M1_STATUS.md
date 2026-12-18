# M1 开发与验证状态

版本 0.2.0-m1；Zephyr 4.5.0；实板未到。M0 快照在 `milestones/m0`，M1 不覆盖原 `artifacts/m0` 或原构建目录。

## 实现

- Ethernet 使用原生 STM32 HAL 驱动、generic MII PHY、MDIO/GPIO reset、IPv4、BSD UDP sockets。静态地址通过原生 net_if API 设置，不等待对端连线才启动 Shell。
- PHY 地址按原理图 strap 推定为1，reset低有效，脉宽100 us、释放后10 ms；PHY 原生监控周期100 ms。实际 ID/时序仍需实板验证。MAC 使用原生 STM32 UID 派生地址。
- CAN3 节点在应用 overlay 中补充；地址0x40003400、APB1 bit13、中断104～107、PB3/PB4、500 kbit/s，使用原生 bxCAN，不修改 SoC 源码。
- CAN A/B头、序号、token、CRC、绝对重组时限与错误清理见 `M1_PROTOCOL.md`。ISR/回调仅放入64帧有界队列并更新原子计数；工作线程完成重组。
- CAN逐帧异步确认及100 ms应用完成超时、250 ms退避和取消失败隔离；以太网掉线/关闭后关闭套接字并重新绑定。均不重传业务消息。
- 核心增加带代次的提交和取件 API，旧API保留，模拟口及完成回调丢失注入只在测试镜像存在。
- `links` 查看物理帧/错误/超时/重启计数，`links phy` 用原生PHY API读取ID及链路状态；原 route/status/version 保留。

## 自动证据

2026-11-09：本次完成29项单元测试和6项适配器集成测试，共35项通过；PC工具独立向量自检通过。开发BIN为168996 B，GNU size静态RAM为213574 B；最终交付报告可能因后续构建变化而更新，以JSON为准。

DMA描述符位于0x20024000、缓冲位于0x20024140，二者均完整落在原生nocache区0x20024000～0x20027FFF内。该项为链接位置证明，30 min真实DMA/cache一致性压力仍待实板。

协议与路由单元测试、原生 CAN loopback 加 UDP 本地套接字集成测试、PC标准库报文工具自检由 `scripts/build.ps1 -Mode All` 执行。精确通过数量和结果以 `artifacts/m1/test-summary.json`、各 suite 日志为准；不以本页预置通过数字。

集成测试运行目标同一套 `can_link.c`、`udp_link.c`、`router.c`，仅将 STM32 CAN/PHY 更换为 Zephyr 原生 CAN loopback 和网络 loopback。覆盖双向0/1/1024 B、CRC故障恢复、端口关闭/恢复、非法对端、超长UDP、旧代次提交，以及完成回调丢失后的超时隔离与恢复。

仿真配置使用原生测试随机源，保留其“非安全随机源”提示；生产配置使用硬件 RNG，未启用 TEST_RANDOM_GENERATOR。此提示不作为未知配置警告静默忽略。

固件 ELF/HEX/BIN/map、实际配置、设备树、精确 Flash/RAM 报告和 DMA 符号边界证明位于 `artifacts/m1`。预算仍为开发BIN≤384 KiB、静态RAM≤256 KiB。

## 待实板及后续

SWD/启动、供电与GPIO、PHY strap/MDIO/协商、真实 CAN 中断/电气/ACK/bus-off、实际链路恢复耗时、并发压力、D-Cache一致性和栈水位均未通过实板验证。按 `HARDWARE_TEST_SEQUENCE.md` 从M0依次执行。

M1配置为一个固定UDP对端、一个CAN发送者/方向。多主机、多CAN节点并行重组、运行期配置、CAN1/CAN2、USB、RS485、存储和升级不在本轮实现；继续遵循逐阶段原生能力优先原则。
