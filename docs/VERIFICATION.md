# 验证记录

日期：2027-01-02（实板更新）。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

## RTT 缓存一致性修复与构建

- 当前修复在 `firmware/prj.conf` 设置 `CONFIG_SEGGER_RTT_SECTION_DTCM=y` 和 `CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`，把 RTT 控制块、上行/下行环放入非缓存 DTCM，并扩大上行突发缓冲；未修改 `zephyr_workspace` 或 option bytes。
- `python tools/dev.py firmware` 构建成功，退出 0；`build-firmware.log` 实际检查 warning 模式 0 行。生成 `.config` 为 `CONFIG_DCACHE=y`、`CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_DOWN=16`、`CONFIG_SEGGER_RTT_MODE_NO_BLOCK_SKIP=y`。
- 新开发 BIN 为 68,152 B，SHA-256 `CF413CA07BFDB58C798A36C3C19DC84616ACBC32B682A3ED34A436A389F14DDE`；HEX SHA-256 `5643C13596F2D3D709D1D2C4C0CC980114FAA5AF51CBAD1EBAF48622D50EE33E`。ELF `size`：text 63,428 B、data 4,720 B、bss 134,474 B，静态 RAM 139,194 B；FLASH 预算 384 KiB、RAM 预算 256 KiB。
- 链接 map 与 ELF：`.dtcm_data` 位于 `0x20000000`，总 `0x10B8` B；`_acDownBuffer=0x20000000`（16 B）、`_acUpBuffer=0x20000010`（4096 B）、`_SEGGER_RTT=0x20001010`（168 B）。DTCM 占用 4,280 B。原 `df9b066` BIN 63,880 B、哈希 `E54A1726...23DC`；新配置使 BIN 增加 4,272 B、静态 RAM 增加 3,064 B，仍在预算内。
- `python tools/dev.py test`：41 项通过，2 项因 Windows 不允许创建符号链接而跳过（`OK (skipped=2)`）。桌面端测试不适用，本次不改 `desktop/`。## 实板验证（新 RTT 配置）

- 2027-01-02 使用 J-Link Commander/RTT Logger V10.12（S/N 已脱敏，SWD 1000 kHz）在 STM32F765VG 上执行 `loadfile`，Program & Verify 通过；独立 `savebin` 回读应用 Flash 前 68,152 B，SHA-256 与上述 BIN 完全一致。运行时 `CCR=0x00040210`（D-Cache/I-Cache 仍启用），但 RTT 地址已移出可缓存 SRAM0。
- 新镜像连续运行 3 轮实板 RTT 回归，每轮覆盖启动日志及 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、`route enable usb off`、`route status`、`route enable usb on`、`route status` 共 9 条命令：
  - 第 1、3 轮：RTT Logger 文件完整匹配全部 9 条响应及提示符；`route stats` 完整 959 字符，六口计数全零；`kernel thread stacks` 639 字符。
  - 第 2 轮：JLinkRTTLogger V10.12 的捕获文件丢失个别回显字符，并在 `route enable usb on` 处未捕获即时回复；但立即转储目标 `_acUpBuffer`，RAM 中完整含 `usb enabled=1; readiness is controlled by its adapter`、两条状态输出、全部 `route stats`/线程栈输出以及正确完整的回显。目标命令执行成功，延迟日志同时记录 `Port usb administrative enable=1 (RAM only)`。因此该轮按目标侧完整输出判通过，同时保留 host Logger 捕获不完整的事实。
- 管理开关：off 后 `route status` 为 `usb enabled=0 ready=0 tx_queue=0/16`，其余五口 `enabled=1 ready=0 tx_queue=0/16`；on 后恢复 `usb enabled=1 ready=0`。关闭后再次复位，`status` 显示 `usb enabled=1 ready=0`，确认 RAM 管理开关恢复默认启用。
- 修复结论：RTT 的 D-Cache 一致性缺陷和 1 KiB 突发丢数据已由 DTCM+4 KiB 配置修复并在实板验证。JLinkRTTLogger V10.12 自身的缓冲/捕获误差不等于目标丢包；不得只凭其文件尾部或缺失单字符判固件失败，应同时转储目标 ring 核对。`SEGGER_RTT_INIT_MODE_STRONG_CHECK` 在热复位后保留旧 ring 是当前有意配置，验收脚本应从复位后的新启动日志基线开始统计。

## 同分支功能回归依据

- `run_led` 实板 Ztest 在代码基线 `df9b066` 构建并烧录，使用 `led_fake` 驱动，6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s）；本次仅改 RTT 配置，未改运行灯或测试源码。
- PE10 正常 1 Hz：对 `df9b066` 采样 151 点、9 次边沿，以暂停点 CycleCnt 按 216 MHz 折算半周期均值 499.199 ms（范围 469.559～530.627 ms）；PC7/PD8 输出为低，PC6 过流输入为高。新镜像启动日志确认仍进入 `D6 running blink at 1 Hz`。
- PE10 故障 4 Hz：对未修改 `df9b066` 生产镜像用 GDB 硬件断点令启动期 `comm_router_init()` 返回 -11，真实代码计算 `RUN_LED_FAULT=2`；日志含 `Router initialization failed`、`D6 fault blink at 4 Hz`，ODR 半周期均值 125.087 ms（111.297～130.916 ms）。这是调试器注入结论，不代表真实过流保护已实现，也不是示波器电气波形。
- 2026-12-31 历史基线：BIN 63,880 B/HEX SHA-256 `2C91BE...F6096`；首次 RTT 旧字节回显、配置证据和后续根因归类保留在 `build/rtt-investigation/rtt-root-cause-report.md`（未跟踪）。
## 可复现验证

- 在仓库根目录执行 `python tools/dev.py firmware`；确认构建 warning 为 0，并检查 `firmware/build/primary/zephyr/zephyr.map`：`_acUpBuffer` 应在 `0x20000010`、`_SEGGER_RTT` 应在 `0x20001010`，均应位于 `.dtcm_data @ 0x20000000`。
- 烧录 `firmware/build/primary/zephyr/zephyr.hex` 并独立回读；本次 BIN/HEX 哈希见上。`python tools/dev.py test` 应保持 41 通过、2 个 Windows symlink 跳过。
- RTT 验收建议脚本在每轮复位后先记录新启动日志基线，执行全部 9 条命令并保存原始输出；若 JLinkRTTLogger 文件缺字或尾部异常，使用 J-Link `savebin` 转储 `_acUpBuffer`（4096 字节地址范围 `0x20000010..0x2000100F`），按控制块 WrOff/RdOff 环形还原并核对期望字符串。保存脚本、哈希、原始 ring、回读镜像和日志；证据归入被忽略的 `build/`，不提交进分支。

## 尚未执行

独立断电冷启动仪器计时、灯体目视/光学与示波器电压波形、真实安全事件触发 PE10 4 Hz、六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由编译、Ztest、调试器注入或寄存器采样推断为通过。

## 待处理风险与边界

- 固件侧 RTT D-Cache 风险已关闭：RTT 的全部控制块、上下行环均在非缓存 DTCM，上行 4096 B；当前不复现旧字节回显导致的下行状态错误。`CONFIG_SEGGER_RTT_BUFFER_SIZE_DOWN` 仍为 16 B，本轮实板回归连续命令均正确执行；若未来增加高频并发输入，再评估扩大下行环。
- 采集工具侧仍有独立误差：JLinkRTTLogger V10.12 会缓冲日志，强制结束可能丢失未刷盘尾部，个别捕获文件还会少回显字符；本次已通过目标 RAM 转储确认目标输出完整。需要终端逐字节零误差展示时，应升级/更换 RTT 客户端或直接读取目标 ring。
- 本次没有更改原始 SRS、引脚表、原理图、option bytes 或 `zephyr_workspace`。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。SEGGER RTT 使用 Zephyr 原生 `CONFIG_SEGGER_RTT_SECTION_DTCM` 链接选项，并在应用配置扩大上行环，未修改 Zephyr 或 SEGGER 模块。