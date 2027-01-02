# 验证记录

日期：2027-01-03（PR #20 补充验证）。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

**实板复验运行提交：`12a4165`（基于 `main` `6c4551f`，冲突解决提交 `9301907`）；自该提交起的 PR 文档提交（包括已核对的 `cbbe3b9`）均不改变固件二进制，本次不另增实板验收对象。** 2027-01-01（`main`）与 2027-01-02 `324e66b` 的实板数据保留为历史依据。

## 2027-01-03 RTT 下行缓冲、Cache 开启场景与环绕压力验证

- 基线核对：PR #20 `81839f2` 的 DTCM 与 4096 B 上行环配置已随 PR #12 合入 `main`。本次解决冲突后，只增加实测必要的 `CONFIG_SEGGER_RTT_BUFFER_SIZE_DOWN=64`；`SHELL_BYPASS_READ_BUF_SIZE` 随之变为 64。
- 下行突发缺陷：在 `324e66b`（`DOWN=16`、`NO_BLOCK_SKIP`）上一次写入 21 B 的 `route enable usb off\r`，目标仅回显 `route enable us`，命令未执行；8 B 的 `version\r` 正常。证据为 `build/pr20-verify/down16-long01/burst-result.json` 与 `down16-short05/burst-result.json`。扩大下行环后，完整回显、执行与状态切换均恢复。
- 默认候选构建（`12a4165`，`CONFIG_CACHE_MANAGEMENT` 未设置）：`python -B tools/dev.py firmware` 退出 0、warning 0；BIN 68,512 B，SHA-256 `4805EB3139DF1F330BC22A74B1C18DBEA5E371D7C8051D492E38F8864201DD7F`；HEX SHA-256 `2F3A00E900B8FC0361139A587C6D0DB834694F478430F7C271BA89B5F2A3D87C`。ELF `size`：text 63,736 / data 4,768 / bss 134,474，静态 RAM 139,242 B。`.dtcm_data @ 0x20000000` 共 4,328 B；`_acDownBuffer=0x20000000`（64 B）、`_acUpBuffer=0x20000040`（4096 B）、`_SEGGER_RTT=0x20001040`（168 B）。
- 默认候选实板：J-Link `loadfile` 的 Program & Verify 通过，独立 `savebin` 回读 68,512 B 的 SHA-256 与构建 BIN 一致；烧录前后 `FLASH_OPTCR=0xFFFFAAFD` 未改。运行态附加读取为 `PC=0x0800B9FE`、`PSP=0x2003BFA0`、`CCR=0x00040210`，其中 DC/IC 均为 0；默认产品配置仍不启用 Cache。连续 3 轮完整套件全部通过，每轮将 9 条命令整行一次写入（含 21 B 的 USB 关闭命令），目标 `_acUpBuffer` 转储均为 3,758 B、`WrOff=RdOff=0xEAE`，命令回显、响应与 18 个提示符完整。
- Cache 开启隔离场景：只在未跟踪的临时构建配置中追加 `CONFIG_CACHE_MANAGEMENT=y`，不改变产品默认配置。该镜像 BIN 68,672 B，SHA-256 `A8FBC53E7F77937270107D9169D8D003B3567DE5B377515E17FD2D3A11CBB7C0`；HEX SHA-256 `266CF5EE88F06F1E245ED7B5591B642EE7B63E4E839B77CD442F9F4A9FE7520B`；text 63,896 / data 4,768 / bss 134,474。`.config` 含 `CONFIG_CACHE_MANAGEMENT=y`、`CONFIG_CACHE=y`、`CONFIG_DCACHE=y`、`CONFIG_ICACHE=y`，反汇编确认 `soc_early_init_hook()` 调用 `arch_icache_enable()` 与 `arch_dcache_enable()`。烧录回读一致且 option bytes 未改；运行态 `PC=0x0800BA9A`、`PSP=0x2003BFA0`、`CCR=0x00070210`，DC/IC 两位均为 1。连续 10/10 轮完整命令套件通过（目标环与 Logger 的命令/响应均匹配），目标环均为 3,758 B 且内容一致。
- 环回绕压力：两种镜像均一次写入 8 条 `route stats`。目标 `_acUpBuffer` 4,096 B 全部被覆盖，`WrOff=RdOff=0x5B`；环形还原后含 4 个完整统计块，最后一块从环尾跨到环头并完整结束。Logger 仍出现整块漏捕获：原始 `cache64-10x/summary.json` 记录 Logger 6/8 且 `wrap.pass=false`，这是原始脚本按 Logger 捕获数阈值判定的结果，不代表目标环损坏；同次目标环证据完整。补跑 `cache64-wrap/summary.json` 在 Logger 7/8 时 `wrap.pass=true`，目标环结论一致；默认 `default64-3x/summary.json` 为 Logger 7/8 且 `wrap.pass=true`。原始 JSON 未改写，7/8 不表述为全量捕获；固件判据仍是目标内存，不把工具漏捕获判为固件失败。
- 软件回归：`python -B tools/dev.py test` 为 109 项、107 通过、2 个 Windows symlink 跳过，退出 0；`python -B tools/dev.py test-firmware` 在 `qemu_x86` 执行 4 套 46/46 用例全部通过、0 告警，耗时 335.48 s。本 PR 不修改桌面端，桌面测试不适用。
- 证据目录（未跟踪，不提交）：`build/pr20-verify/`；关键文件包括 `preflash-report.md`、`flash-cache64.log`、`flash-default64.log`、`cache64-10x/summary.json`、`cache64-wrap/summary.json`、`default64-3x/summary.json`、`tools-test-final.log`、`test-firmware.log` 及 `artifacts/{default64,cache64}/` 下的 BIN/HEX/ELF/map/.config。实板当前保留默认候选镜像运行。
- 口径与边界：默认配置仍不启用 Cache，不能写成默认固件已在 D-Cache 开启下运行；本次仅证明隔离 `CONFIG_CACHE_MANAGEMENT=y` 镜像的 RTT 场景。六口真实物理收发、DMA/cache 压力、存储/升级/看门狗与真实安全事件仍未验证，不由本记录外推为通过。

## 生产固件与实板复验提交（`324e66b`，编译/软件/实板）

- `python tools/dev.py firmware`：退出码 0，无编译告警；STM32F765VG 目标镜像 BIN 68,464 B，SHA-256 `6654023A008A3C05E60AC6ADC5009DCB1D03BB67DE334AEFC402F8D68E8D7613`；HEX SHA-256 `946C7BF01A2C46AC2BDB79B4BFDDE7242C87B4AC9F3804F6AF293186ABAB0E78`。
- ELF `size`：text 63,736 B、data 4,720 B、bss 134,474 B；静态 RAM 139,194 B（预算 384/256 KiB）。`.config` 含 `CONFIG_ARM_MPU=y`、`CONFIG_HW_STACK_PROTECTION=y`、`CONFIG_LED=y`、`CONFIG_LED_GPIO=y`、`CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`。
- RTT 链接布局：`.dtcm_data` @ `0x20000000`，大小 `0x10B8` B，load address `0x0800FAB4`；`_acDownBuffer=0x20000000`（16 B）、`_acUpBuffer=0x20000010`（4096 B）、`_SEGGER_RTT=0x20001010`（168 B，符号位于 `.dtcm_data` 末段）。以当前 ELF/map 为准。
- `python tools/dev.py test`：109 个用例，107 通过、2 跳过（Windows 不允许创建符号链接），退出码 0。
- `python tools/dev.py test-firmware`：Twister 在 `qemu_x86` 上执行 `message`、`router`、`startup`、`run_led` 四套共 46 个用例，0 告警且全部通过。`startup` 10 项覆盖正常启动选择 1 Hz 模式、三个安全 GPIO 不可用/配置失败、D6 初始化与模式设置失败，以及 Router 初始化失败时无 `ready`、D6 进入 4 Hz 和 Shell 返回 `Router unavailable (-13)`；`run_led` 8 项覆盖 1 Hz/4 Hz 周期、重复设置、模式切换、驱动错误恢复以及工作周期/模式切换中的 `led_on` 失败路径。
- 当前评审修复内容：合入 `main` 的 `startup.c`/`tests/startup` 重构，`startup` 负责故障判定和启动横幅，`run_led` 负责 D6 调度；失败时不打印 `ready`。`tests/run_led` 在 `bianliu_comm_f765vg` 下通过 `boards/bianliu_comm_f765vg.overlay` 禁用 `status_led`，设置 `CONFIG_LED_GPIO=n` 并保留 `CONFIG_GPIO=y` 供板级 PC7/PD8 gpio-hogs 使用，测试镜像不配置实际 PE10；在 QEMU 测试中同样仅使用 `led_fake`，事件计数使用原子访问，测试重置先同步取消延迟工作再清理状态；`firmware/.vscode/launch.json` 为 Windows 提供 `.exe` 覆盖，Unix 默认使用无扩展名路径。
- `tests/run_led` 的 `bianliu_comm_f765vg` 目标测试镜像（`324e66b` 实板记录）：BIN 36,648 B，SHA-256 `B6BF9B27DBA3035A07C00FC1A4A0DCD1A4BE98DCFFA9778DAB5BDD72259B13B1`；烧录回读 SHA-256 一致。该镜像 `.config` 为 `CONFIG_LED_FAKE=y`、`# CONFIG_LED_GPIO is not set`、`# CONFIG_GPIO is not set`，设备树中 `status_led` 为 `disabled` 且 `led0` 指向 `run_led_test`；实板 Ztest 6/6 通过（`pass = 6, fail = 0, skip = 0, total = 6`，耗时 3.488 s），测试启动未配置 PE10。新评审后板级配置增加 `CONFIG_GPIO=y`，测试补充为 8 个用例并修正重置顺序与原子事件计数，本地重新构建 BIN 42,164 B，SHA-256 `B21310006AF27B7BF75740A316D540E929A7E4D21AB157574056E059984DAA22`；`.config` 为 `CONFIG_GPIO=y`、`CONFIG_GPIO_HOGS=y`、`# CONFIG_LED_GPIO is not set`，设备树 `status_led` 仍为 `disabled` 且 `led0` 指向 `run_led_test`，ELF 含 `gpio_hogs_init`、无 `led_gpio_init`；该新测试镜像未重新烧录实板。
- 实板烧录与回读（J-Link Commander，SWD 1000 kHz，STM32F765VGT6）：`loadfile` 擦除/编程/`Program & Verify` 通过；独立只读回读应用 Flash 68,464 B，SHA-256 `6654023A008A3C05E60AC6ADC5009DCB1D03BB67DE334AEFC402F8D68E8D7613`，与构建 BIN 一致。烧录前后 `FLASH_OPTCR=0xFFFFAAFD` 未修改。同轮回读时 J-Link 以 connect-under-reset 停于复位向量（`PC=0x08005614`、`PSP=0`，`soc_early_init_hook()` 尚未执行），此时读取 `CCR=0x00040200`（DC/IC 为 0，仅 BP 置位）；当前构建未启用 `CONFIG_CACHE_MANAGEMENT`，DC/IC 保持 0。该值是复位态寄存器读取，不是运行期缓存检查；后续启用缓存时，应在启动后、无 connect-under-reset 状态下读取 `0xE000ED14`（确认 `PSP != 0` 或 PC 位于线程代码）再核对 DC/IC。
- 实板正常启动与 RTT 回归：`324e66b` 连续 3 轮复位，每轮启动横幅含 `Bianliu 0.1.0: ready`、`D6 running blink at 1 Hz`，随后 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、USB off/on/status 共 9 条命令均在目标侧完整匹配；最终恢复生产镜像后再次复核启动与 9 条命令通过。三轮均为直接 SWD RTT 读取，未依赖 Logger 文件尾部判读。
- 实板 PE10 正常 1 Hz：J-Link Commander 采样 180 点/11 次边沿，`current_mode=1`，半周期均值 500.322 ms（498.452～502.609 ms）；pylink 运行期采样 499 点/6 次边沿，模式 `[1]`，均值 500.074 ms（497.070～502.904 ms）。
- 实板故障注入——Router 初始化失败：GDB 硬件断点令 `comm_router_init()` 返回 `-EINVAL`，`run_led_set_mode` 收到 `RUN_LED_FAULT`（实参 2），`current_mode=2`；RTT 输出 `Router initialization failed`、`Bianliu 0.1.0: initialization fault; D6 blinks at 4 Hz`，不含 `ready`；PE10 采样 495 点/24 次边沿，模式 `[2]`，半周期均值 125.240 ms（120.093～130.420 ms）。
- 实板故障注入——安全 GPIO 配置失败：GDB 硬件断点令 `board_gpio_configure()` 返回 `-EIO`，`run_led_set_mode` 收到 `RUN_LED_FAULT`（实参 2），`current_mode=2`；RTT 输出 `Safety GPIO initialization failed`、`initialization fault; D6 blinks at 4 Hz`，不含 `ready`；PE10 采样 497 点/24 次边沿，模式 `[2]`，均值 125.096 ms（119.877～130.293 ms）。
- 实板故障注入——D6 初始化失败：GDB 硬件断点令 `run_led_init()` 返回 `-ENODEV`；RTT 输出 `D6 initialization failed (-19)`、`initialization fault; D6 unavailable`，不含 `ready`；`current_mode=0`、PE10 无边沿。以上故障注入均为调试器注入，不代表真实过流/器件故障；真实安全事件触发仍不在本 PR 验收范围。
- 独立冷上电：用户人工断电/恢复供电（保持 J-Link USB）；脚本在 t=22779.380 ms 检测到 SWD 掉电，在 t=29407.104 ms 检测到复电且 `halted=False`（未暂停/复位/重启目标），t=29444.265 ms 已读到完整 `Bianliu 0.1.0: ready` + `D6 running blink at 1 Hz` 启动横幅，t=29533.281 ms 收到完整 `status` 响应（`uptime_ms=180`，复位后 `RCC_CSR=0x0E000000`，POR/BOR/PIN 置位）。从检测到复电到 `status` 响应为 126.176 ms，目标自报开机运行时间 180 ms，满足 ≤3 s；未用调试器恢复启动。
- 本机原始证据（未跟踪，不提交）：`build/pr12-verify/324e66b/`，包括烧录/回读日志、`normal*-summary.txt`、`router-fault-summary.txt`、`gpio-fault-summary.txt`、`d6-fault-summary.txt`、PE10 采样分析、`run-led-ztest-rtt.log`、`cold-boot-fast-result.json`。

## PR #12 历史实板记录（旧 head，不替代当前提交）

### RTT DTCM + 4 KiB 上行缓冲（`b8aaff9`）

- 旧 `b8aaff9` 在 `firmware/prj.conf` 设置 `CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`。BIN 68,152 B，SHA-256 `CF413CA07BFDB58C798A36C3C19DC84616ACBC32B682A3ED34A436A389F14DDE`；当时 `.dtcm_data @ 0x20000000` 共 4,280 B，`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`；map/ELF 能确认 DTCM 布局和地址。独立 `savebin` 回读与 BIN 一致。
- RTT 回归：旧 `b8aaff9` 连续 3 轮，每轮执行 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、`route enable usb off`、`route status`、`route enable usb on`、`route status` 共 9 条命令；第 1、3 轮 Logger 文件完整匹配，第 2 轮 Logger 捕获缺字/缺即时回复但目标 `_acUpBuffer` 转储完整含全部响应和正确回显。三轮目标侧均完整，`route stats` 959 字符、六口计数全零。该结果证明目标侧输出与命令执行在该旧镜像上完整，不推断缓存开启条件。
- 开关与复位：off 后 `usb enabled=0 ready=0`、其余五口 enabled=1；on 后 `usb enabled=1 ready=0`；关闭后复位，`status` 再次为 `usb enabled=1 ready=0`。
- **CCR 解释更正**：旧记录写 `CCR=0x00040210` 表示“D-Cache/I-Cache 仍启用”，与寄存器位定义相反。按本工程 CMSIS `core_cm7.h`，DC 为 bit 16、IC 为 bit 17、BP 为 bit 18；`0x00040210 & 0x00030000 == 0`，DC/IC 均为 0，仅 BP 置位。且同批原始日志读取的 RTT 控制块地址为 `0x20020410`，对应旧 `df9b066` 布局。现有证据不能证明缓存开启条件下的回归，也不足以把旧回显归因于 D-Cache。DTCM 迁移消除了未来开启缓存时的一致性风险，但当前不宣称已验证 DC/IC 开启场景；若要声明该场景，需补同一镜像启动后、无 connect-under-reset（确认 `PSP != 0` 或 PC 位于线程代码）的 CCR（DC/IC=1）读取、RTT 地址和命令回归记录。
- **StrongCheck 与旧 ring**：旧 `df9b066` 和测试镜像的 `.rtt_buff_data` 为 NOLOAD，热复位后 RAM 可能保留旧环；生产 DTCM 镜像的 `.dtcm_data` 由启动代码从 Flash 拷入 `0x20000000`，会覆盖旧环和控制块。采集时应按当前 ELF/map 定位控制块，并以新启动横幅作为统计基线。
- **冷上电 Trial 4 边界**：`cold-power-trial4-events.log` 记录重连时 `halted=true, restarted=true`，脚本调用了 `link.restart()`；177.665 ms 从重连算起，7 次尝试平均间隔不能约束最长盲区。该轮只能标为“人工断电后 SWD 重连恢复至状态回复”的观测，不能用于 SRS NFR-002 独立冷上电耗时；`324e66b` 已按上节重新完成独立冷上电复测。

### `run_led` 与 PE10 历史实板结果（`df9b066`/`b8aaff9`）

- 旧 `df9b066` 生产镜像正常 1 Hz：180 点/11 次边沿（后续 `b8aaff9` 复测）及早期 151 点/9 次边沿，半周期均值约 499.6 ms/499.2 ms；PC7/PD8 为低、PC6 过流输入为高。
- 旧 `df9b066` 故障 4 Hz：GDB 硬件断点令启动期 `comm_router_init()` 返回 `-EINVAL`，日志含 `Router initialization failed`、`D6 fault blink at 4 Hz`，ODR 半周期均值约 125.1 ms。该结果是调试器注入，不代表真实过流保护已实现，也不是示波器电气波形；真实安全事件触发仍未验证。
- 旧 `df9b066` 上 `run_led` 实板 Ztest 使用 `led_fake`，6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s）。该旧测试镜像仍启用板级 `status-led` 与 `CONFIG_LED_GPIO=y`，启动时会配置 PE10；`324e66b` 已通过板级 overlay 和 `CONFIG_LED_GPIO=n` 隔离，并在 PE10 未配置的镜像上 6/6 通过，详见上节。
- 旧 `df9b066`/`b8aaff9` 的启动横幅来自旧 `main.c` 内联路径；PR #12 已改为 `startup.c` 统一判定，旧日志不替代当前提交复验。
- 2026-12-31 历史基线：BIN 63,880 B/HEX SHA-256 `2C91BE...F6096`；旧自定义 RTT 段的回显/捕获取证保留在 `build/rtt-investigation/rtt-root-cause-report.md`（未跟踪）。原报告中对 `CCR=0x00040210` 位定义及“热复位普遍保留旧环”的推断已按本记录更正：该值是 DC/IC 均关闭，且 NOLOAD 保留只适用于旧自定义段/测试镜像。

## 2027-01-01 `main` 历史验证（PR #4，`2663ce5`）

- 运行代码验证提交：`2663ce515bb43bd1a3ce805c1448273a588390e7`。其后的纯文档提交不改变固件二进制；合并前仍按贡献指南复验最终提交。
- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 60,600 B；静态 RAM 134,723 B（text 60,220 / data 364 / bss 134,359），均小于 384/256 KiB 预算。CI `zephyr.bin` SHA-256 为 `597226A996230E904F1526B37E9C074F36649C71E2A8B2A57BB8B817D0F3DA38`，`zephyr.hex` SHA-256 为 `B2A803BE34C3536C57DE9BC2A6333E6CE45587FC6348CB99DF65A592096C2BF8`。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。Zephyr 工作区保持只读；基线文件未修改。
- 当时软件回归使用 `native_sim/native/64`，精确提交的 CI #53025115838 全绿：`message` 9/9、`router` 14/14、`startup` 11/11、桌面端 `ctest` 1/1、工具脚本 50/50。该记录是 `main` 历史基线；PR #12 合入后测试数量与用例以当前提交记录为准。
- 当时实板验收：J-Link/SWD 对 60,600 B 镜像执行擦除、编程和 `Program & Verify`；另起只读会话以 15 段 `CPU_ReadMem` 回读 60,600 B 与 CI BIN 逐字节一致。RTT 正常路径核对启动横幅、六口状态、`tx_queue`/`tx_enqueued`、栈水位和 USB 管理开关；GPIO 寄存器确认 PC7=0、PD8=0、PC6=1、PE10 约每 500 ms 翻转。`bd90a57` 的时钟、复位原因和 SWD-only 复用等完整台架记录仅作为历史证据保留，不替代当前提交复验。PR #4 已列出的外部仪表、目检与断电计时项目由维护者明确决定本轮不检，保持未验证且不阻塞；后续接口功能验收不受此决定影响。

## 可复现验证

- 在仓库根目录执行 `python tools/dev.py firmware`；确认构建告警为 0，并检查 `firmware/build/primary/zephyr/zephyr.map` 与 ELF 符号。2027-01-03 `DOWN=64` 构建为 `.dtcm_data @ 0x20000000`、`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000040`、`_SEGGER_RTT=0x20001040`；2027-01-02 `DOWN=16` 历史构建为 `0x20000000`、`0x20000010`、`0x20001010`。重编后以当前 ELF/map 为准。
- `python tools/dev.py test` 应保持 107 通过、2 个 Windows symlink 跳过（共 109 项）。`python tools/dev.py test-firmware` 应执行四套 46 个用例并全部通过。
- 烧录当前构建的 `firmware/build/primary/zephyr/zephyr.hex` 并独立回读；当前构建的 BIN/HEX 哈希见上。实板记录必须注明当前提交和镜像哈希。
- RTT 验收脚本在每轮复位后先记录新启动日志基线，执行全部 9 条命令并保存原始输出；若 JLinkRTTLogger 文件缺字或尾部异常，按当前 map 转储 `_acUpBuffer`（2027-01-03 构建为 4096 B @ `0x20000040`），按控制块 WrOff/RdOff 环形还原并核对。证据归入被忽略的 `build/`，不提交进分支。
- `run_led` 实板 Ztest 构建前核对 `.config` 无 `CONFIG_LED_GPIO=y`，设备树中 `status_led` 为 disabled，确认测试启动不配置 PE10；同时核对 `CONFIG_GPIO=y`/`CONFIG_GPIO_HOGS=y` 使板级 PC7/PD8 gpio-hogs 在测试期间生效。使用 `led_fake` 验证调度，PE10 电气行为另行采样。

## 维护者明确不检项（未验证，不阻塞 PR #4）

维护者于 2027-01-01 明确不再检查 PH0 物理波形、GPIO 静态电压/上电毛刺、D6 目检、真实断电冷启动计时，以及 VCAP 电容参数/电压/纹波。以上项目未执行或数值未取得，不由本次编译或 SWD/RTT 结果推断为通过。PR #12 实板复验提交 `324e66b` 已另行完成独立冷上电复测，见上节；本条保留为 PR #4 历史不检项，且不以 Trial 4 的 SWD 重连耗时替代。

## 后续功能阶段

六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实最坏栈水位验收仍按对应模块 PR 单独执行。真实安全事件触发 PE10 4 Hz 亦未验证，调试器注入不等于实板故障验收。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。SEGGER RTT 使用 Zephyr 原生 `CONFIG_SEGGER_RTT_SECTION_DTCM` 链接选项并在应用配置扩大上行环，未修改 Zephyr 或 SEGGER 模块。

## 2026-12-21：PR #1（分支 `docs/review-main-28ed716`）

对象：对 `main` @ `28ed716` 的审查修复，审查报告与逐条处理状态见 [审查报告](review/2026-12-21-main-28ed716.md)。环境：Windows 10、Python 3.13、Zephyr 4.5.1、Zephyr SDK 1.0.1（GNU Arm 14.3.0），本机原生构建。

**以下全部是编译、离线回归和 QEMU 仿真结果，不是实板验收；本次改动没有做实板验收。**

| 项目 | 结果 |
| --- | --- |
| `python -B tools/dev.py test` | 54 个用例：53 通过、1 跳过（需要符号链接权限的 POSIX 用例），退出码 0 |
| `python -B tools/dev.py test-firmware` | twister 在 `qemu_x86` 上执行 2 套测试、25 个用例：25 通过、0 失败、0 错误（`router` 16、`message` 9），退出码 0。报告在 `build/twister-out/`。本机耗时约 150 s，几乎全是 Windows 上 twister 读取 QEMU 控制台的时间（见 `tests/README.md`） |
| `python -B tools/dev.py firmware-rebuild` | 删除 `firmware/build/` 后从零配置并编译：退出码 0，完整日志中没有任何含 “warning” 的行。FLASH 60,360 B（text 59,980 + data 364）≤ 384 KiB；静态 RAM 134,723 B（data 364 + bss 134,359）≤ 256 KiB |
| `.config` 对比 | 与 `28ed716` 的构建逐项比较，只有 `CONFIG_PINCTRL=y` 变为未设置（当前没有驱动使用 pinctrl），其余配置相同 |
| 只读工作区 | 上述命令执行后，`deps/zephyr`、`hal/stm32`、`hal/cmsis`、`segger` 四个仓库没有已修改或未跟踪的文件。固件与测试的工具链能力缓存分别落在 `firmware/build/workbench-cache/` 和 `build/test-cache/`。排查超时问题时曾直接运行 `west twister` 而没有设置 `PYTHONDONTWRITEBYTECODE=1`，在 `deps/zephyr/scripts/` 下写入了 38 个被 git 忽略的 `.pyc`；这些文件和因此新建的 3 个空目录已删除，原有缓存未动 |
| CI | 同一组命令由 GitHub Actions 在 Ubuntu 24.04 上执行；运行链接、实际检出 SHA 和结果记录在 PR #1 的描述里。CI 的第一次通过并不成立：twister 在 PATH 上找不到 QEMU，把两套用例标为 “Test was built only” 仍然以 0 退出，作业显示成功（[运行 50673800298](https://github.com/moluxuanji-lab/bianliumokuai/actions/runs/50673800298)）。此后 `test-firmware` 会核对 twister 报告，CI 也把 SDK 的 QEMU 加入 PATH |

### 本次覆盖的范围

- 工具回归新增：本机工具文件的读取与报错、固件测试子命令的参数、Zephyr 版本检查、告警正则、只读布局检查、版本号解析复用、Windows junction 重定向守卫、twister 报告核对（只编译、有用例失败或缺少套件都判为失败）、工作流与仓库契约的否定断言。
- 路由测试新增：来源口 readiness 丢失后旧入口消息失效、不可用来源上的 `submit_wire` 不计数、无可用目的口时 `rx_dispatched` 仍递增、端口不可用时 `submit(port, NULL)` 仍返回 `-EINVAL`、两个来源线程并发提交时各来源内部顺序保持；套件初始化前断言全部入口的 `-EACCES`。

### 尚未执行（需要实板）

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收；路由临界区在目标板上的实际时长；PE4 空闲电平、PB3/PB4/PA15 的 JTAG 切换、上电时 GPIO hog 的毛刺。以上不由编译或仿真结果推断为通过。

## 2026-11-09 记录

日期：2026-11-09。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

### 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 约 58.7 KiB；静态 RAM 约 131.6 KiB，均小于 384/256 KiB 预算。精确数字以目标构建生成的 `zephyr.bin` 与 GNU size 输出为准。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。原工作区没有创建应用或构建输出；基线文件为原需求/引脚表的副本。

### 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

### 尚未执行

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由本次编译结果推断为通过。

### 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
