# SWD/RTT 上板与台架步骤

状态：**PR #20 在合入当前 `main` 后完成 RTT 下行缓冲补强与 Cache 开启场景复验（运行提交 `12a4165`）**，自该提交起的 PR 文档提交（包括已核对的 `cbbe3b9`）均不改变固件二进制，本次不另增实板验收对象。结果见 [VERIFICATION.md](VERIFICATION.md)：`DOWN=64` 修复 21 B 突发命令丢失；默认镜像 3/3 轮、隔离开启 Cache 镜像 10/10 轮完整命令回归通过，两镜像均完成 4 KiB 环回绕压力验证。实板当前保留默认候选镜像；默认配置仍不启用 Cache。以下 2027-01-02 `324e66b` 记录保留为历史依据，真实接口与安全事件等边界不变。

以下步骤保留作为后续新板联调的通用步骤；其中 PR #4 已列明的外部仪表、目检与断电冷启动项目按维护者决定在该 PR 不执行，未记为通过，后续接口功能验收不受影响。

1. 核对实板型号 STM32F765VGT6、3.3 V 供电、公共参考地、NRST 和 SWDIO/SWCLK。RCC 寄存器已确认 HSE bypass/ready，PR #4 不再检查 PH0 物理波形。原始原理图未画出 VCAP1/VCAP2 连接；当前台架已由现场维护者确认通过飞线补接去耦电容，不修改基线原理图。
2. 首次先以较低 SWD 速率连接并读取芯片 ID；保留现有固件、option bytes 和实际 Flash bank 模式记录。不要为当前版本改动 option bytes。
3. 使用应用自带脚本构建，检查控制台输出的内存报告和构建生成的设备树。加载生成的 `zephyr.hex` 到其声明地址；BIN 的装载地址必须是 `0x08000000`。ELF/HEX/BIN 均为无 MCUboot 的开发镜像；烧录会替换原应用。
4. 板级 runner 提供 J-Link，设备名 `STM32F765VG`，SWD 1000 kHz。可从 J-Link 工具加载 HEX；其他 SWD 探针使用其对应工具加载同一 HEX，不改变板级引脚和时钟配置。
5. 在复位前打开 J-Link RTT Viewer，接口选 SWD，设备 STM32F765VG，控制块地址自动搜索，查看通道 0。日志和 Shell 共用原生 RTT Shell 后端。当前配置把 RTT 控制块及环放在非缓存 DTCM：每次重编以当前 ELF/map 为准（2027-01-03 `DOWN=64` 构建为 `_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000040`、`_SEGGER_RTT=0x20001040`；2027-01-02 旧构建为 `0x20001010`）。不要连接 USART1 或 USB 作为控制台。
6. 正常复位后应看到 `Bianliu 0.1.0: ready`。Router 或安全 GPIO 初始化失败时应看到 `initialization fault` 而不是 `ready`；D6 可用时进入 4 Hz 故障闪烁。执行 `version`、`status`、`route stats`，核对六口 enabled=1、ready=0；`route status` 的实时队列深度 `tx_queue` 与 `route stats` 的累计入队数 `tx_enqueued` 均为零。执行 `kernel thread stacks`，记录 `comm_router` 的未用栈字节数。
7. 测量 PC7=低、PD8=低，确认 DSP 侧 VBUS 未被本程序开启。正常启动时 PE10/D6 约 1 Hz 闪烁（亮 500 ms、灭 500 ms）；其他模块初始化失败且 D6 可用时预期为 4 Hz（亮 125 ms、灭 125 ms）。D6 初始化或模式设置失败时应看到 `D6 unavailable`，以 RTT 错误日志为准。
8. 执行 `route enable usb off`、`route status`、`route enable usb on`，确认只改变管理开关，ready 始终为 0；重启后开关恢复启用。另将一条完整命令一次性写入 RTT 下行通道，确认不再因默认 16 B 环而只收到前半段。
9. 从上电至本地状态可查是否 ≤3 s：2027-01-02 对 `324e66b` 完成独立冷上电复测。用户人工断电/复电，脚本检测到掉电后记录复电时刻，复电检测时 `halted=False`，未暂停/复位/重启目标；RTT 启动横幅完整出现，`status` 返回 `uptime_ms=180`，检测到复电到状态响应 126.176 ms，`RCC_CSR=0x0E000000`（POR/BOR/PIN），满足 ≤3 s。此前 Trial 4 的 177.665 ms 是 SWD 重连观测，不作为独立冷上电证据。

## 2027-01-03 RTT 下行缓冲与 Cache 场景验证（`12a4165`）

- 实测问题：旧 `324e66b` 的 `SEGGER_RTT_BUFFER_SIZE_DOWN=16` 且模式为 `NO_BLOCK_SKIP`，一次写入 21 B `route enable usb off\r` 只回显 `route enable us`，命令未执行；8 B `version\r` 正常。详细结果见 `VERIFICATION.md` 与 `build/pr20-verify/down16-long01/burst-result.json`、`down16-short05/burst-result.json`。
- 修复：`firmware/prj.conf` 增加 `CONFIG_SEGGER_RTT_BUFFER_SIZE_DOWN=64`；`firmware/build/primary/zephyr/.config` 中 `SHELL_BYPASS_READ_BUF_SIZE=64`。RTT 布局随之变为 DTCM 4,328 B：下行 64 B @ `0x20000000`、上行 4096 B @ `0x20000040`、控制块 @ `0x20001040`。
- 默认候选：68,512 B，SHA-256 `4805EB3139DF1F330BC22A74B1C18DBEA5E371D7C8051D492E38F8864201DD7F`；Program & Verify 与 68,512 B 独立回读一致，`FLASH_OPTCR` 前后均为 `0xFFFFAAFD`。运行态 `PC=0x0800B9FE`、`PSP=0x2003BFA0`、`CCR=0x00040210`；默认配置未启用 `CONFIG_CACHE_MANAGEMENT`，DC/IC 仍为 0。3/3 轮 9 命令整行写入回归通过，每轮目标环 3,758 B、`WrOff=RdOff=0xEAE`；8 次 `route stats` 回绕压力通过（`WrOff=RdOff=0x5B`，最后统计块跨环边界完整）。
- 隔离 Cache 场景：仅在未跟踪临时配置加 `CONFIG_CACHE_MANAGEMENT=y`，得到 68,672 B 镜像，SHA-256 `A8FBC53E7F77937270107D9169D8D003B3567DE5B377515E17FD2D3A11CBB7C0`；烧录回读一致，运行态 `PC=0x0800BA9A`、`PSP=0x2003BFA0`、`CCR=0x00070210`（DC/IC 均置位）。10/10 轮整行写入命令回归与 8 次统计回绕均通过目标环核对。该验证不代表默认产品配置开启 Cache。
- 证据口径：`build/pr20-verify/cache64-10x/summary.json` 的 `wrap.pass=false` 来自原始 Logger 捕获阈值（6/8），并非目标环损坏；补跑 `cache64-wrap/summary.json` 为 Logger 7/8、`pass=true`，二者目标环均为 4 KiB 全覆盖、4 个完整统计块且末块跨环完整。原始 JSON 保留，7/8 不表述为全量捕获。
- 采集结论：JLinkRTTLogger V10.12 仍会偶发漏整段命令回显/输出；所有轮次均直接转储并重建目标 `_acUpBuffer`（`build/pr20-verify/*/summary.json` 与每轮 `ring-dump.log`），以目标环作为固件判据。原始证据保留在未跟踪 `build/pr20-verify/`，实板最终运行默认候选镜像。

## 2027-01-02 生产固件/实板复验提交（`324e66b`）

- 烧录与回读：68,464 B 生产 BIN，SHA-256 `6654023A008A3C05E60AC6ADC5009DCB1D03BB67DE334AEFC402F8D68E8D7613`，独立 `savebin` 回读一致；`FLASH_OPTCR=0xFFFFAAFD` 未修改。同轮回读时 J-Link 以 connect-under-reset 停于复位向量（`PC=0x08005614`、`PSP=0`，`soc_early_init_hook()` 尚未执行），此时读取 `CCR=0x00040200`（DC/IC 为 0，仅 BP 置位）；当前构建未启用 `CONFIG_CACHE_MANAGEMENT`，DC/IC 保持 0。该读法仅代表复位态，不是运行期缓存检查；后续启用缓存后应在启动后、无 connect-under-reset 状态下读取 `0xE000ED14`（确认 `PSP != 0` 或 PC 位于线程代码）再核对 DC/IC。
- 正常启动与 RTT：连续 3 轮复位启动均为 `Bianliu 0.1.0: ready`、`D6 running blink at 1 Hz`；每轮 9 条 Shell 命令（`version`、`status`、`route status`、`route stats`、`kernel thread stacks`、USB off/status/on/status）全部匹配；恢复生产镜像后再次复核通过。
- PE10：正常 1 Hz 采样 180 点/11 边沿，模式 `[1]`，半周期均值 500.322 ms；故障 4 Hz 采样 495～497 点、24 边沿，模式 `[2]`，均值约 125.1～125.2 ms。
- 启动故障：调试器注入 Router 失败（`comm_router_init` 返回 `-EINVAL`）和安全 GPIO 配置失败（`board_gpio_configure` 返回 `-EIO`）时，`run_led_set_mode` 均收到 `RUN_LED_FAULT`，RTT 无 `ready`、有故障日志与 `D6 blinks at 4 Hz`；注入 D6 初始化失败（`run_led_init` 返回 `-ENODEV`）时 RTT 为 `initialization fault; D6 unavailable`、无 `ready`、PE10 无翻转。
- `run_led` 实板 Ztest（`324e66b` 镜像）：36,648 B 测试镜像回读一致；`pass = 6, fail = 0, skip = 0, total = 6`（3.488 s）；`.config` 为 `CONFIG_LED_FAKE=y`、`CONFIG_LED_GPIO` 未设置、`CONFIG_GPIO` 未设置，设备树 `status_led` 为 disabled，测试启动不配置 PE10。新评审后板级配置增加 `CONFIG_GPIO=y`，测试补充为 8 个用例并修正重置顺序与原子事件计数，本地重编 BIN 42,164 B（SHA-256 `B21310006AF27B7BF75740A316D540E929A7E4D21AB157574056E059984DAA22`），`.config` 为 `CONFIG_GPIO=y`、`CONFIG_GPIO_HOGS=y`、`CONFIG_LED_GPIO` 未设置，DTS `status_led` disabled 且包含 PC7/PD8 gpio-hogs，ELF 包含 `gpio_hogs_init`、不含 `led_gpio_init`；新测试镜像未重新实板执行。
- 独立冷上电：掉电检测到复电检测间隔约 6.63 s（用户人工断电时间）；复电检测 `halted=False`，37 ms 内 RTT 完整启动横幅，`status` 响应 `uptime_ms=180`，检测复电到完整 `status` 响应 126.176 ms；无调试器恢复动作。

## 2027-01-02 PR #12 历史实板记录（旧 head，不替代当前提交）

### RTT DTCM + 4 KiB 上行缓冲（`b8aaff9`）

- 背景：旧 `df9b066` 的 `CONFIG_SEGGER_RTT_SECTION_CUSTOM=y` 把 RTT 放在可缓存 SRAM0 的 `.rtt_buff_data`（NOLOAD），控制块和上下行环共享 cache line 且无 cache 维护；上行环仅 1024 B，Shell 突发输出会实际丢数据。该布局在 Cortex-M7 D-Cache 开启时确实存在一致性风险，因此迁移到非缓存 DTCM，并将上行环扩大到 4096 B。
- 构建：`firmware/prj.conf` 设置 `CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`。旧 `b8aaff9` BIN 68,152 B，SHA-256 `CF413CA07BFDB58C798A36C3C19DC84616ACBC32B682A3ED34A436A389F14DDE`；map：`.dtcm_data @ 0x20000000`，`_acDownBuffer=0x20000000`、`_acUpBuffer=0x20000010`、`_SEGGER_RTT=0x20001010`，DTCM 共 4,280 B。该哈希和布局属于旧 head；`324e66b` 已重新构建、烧录、回读，见上节。
- RTT 回归：旧 `b8aaff9` 连续 3 轮，每轮执行 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、`route enable usb off`、`route status`、`route enable usb on`、`route status`。第 1、3 轮 Logger 文件完整匹配 9 条命令/响应和提示符；第 2 轮 Logger 捕获文件漏了部分回显/一条即时回复，但目标 `_acUpBuffer` 转储包含全部响应、正确回显和延迟日志，后续状态改变。三轮目标侧输出均完整，`route stats` 959 字符、六口计数全零。`324e66b` 已按上节重新完成 3 轮回归。
- 开关与复位：`usb off` 后 `usb enabled=0 ready=0`，其余五口 enabled=1；`on` 后恢复 enabled=1。关闭后复位，`status` 再次显示 `usb enabled=1 ready=0`。
- **CCR 读取的正确解释**：旧日志记录 `CCR=0x00040210`。按本工程 CMSIS `core_cm7.h`，DC 为 bit 16、IC 为 bit 17、BP 为 bit 18；`0x00040210 & 0x00030000 == 0`，即该次读取中 D-Cache 和 I-Cache 均未使能，仅 BP（bit 18）置位。同批日志里的 RTT 控制块在 `0x20020410`，对应旧 `df9b066` 布局。因此现有证据不能证明“缓存开启下完成回归”，也不足以把旧回显归因于 D-Cache；DTCM 配置应表述为消除未来开启缓存时的一致性风险，而非已验证缓存开启场景。若需声明缓存开启结果，必须补同一镜像启动后、无 connect-under-reset（确认 `PSP != 0` 或 PC 位于线程代码）时读取的 `CCR`（DC/IC=1）、RTT 地址和命令回归记录。
- **StrongCheck 与旧环**：旧 `df9b066` 及测试镜像的 `.rtt_buff_data` 为 NOLOAD，热复位后 RAM 可保留旧环；生产 DTCM 镜像的 `.dtcm_data` 由启动代码从 Flash 拷贝到 `0x20000000`，会覆盖旧环和控制块。因此“热复位保留旧 ring”只适用于旧自定义段/测试镜像，不适用于经过该启动路径的当前生产镜像。采集时应按当前 ELF/map 定位控制块，并以新启动横幅作为基线。
- **冷上电 Trial 4 的边界**：该轮是人工断电后通过 SWD 重连恢复的观测，日志显示 `halted=true, restarted=true`，脚本调用了 `link.restart()`；177.665 ms 从重连算起，不是复电起点。不能据此推断“复电到可查 <1 s”；`324e66b` 已按上节重新完成独立冷上电复测。

### `run_led` 与 PE10 历史实板记录（`df9b066`/`b8aaff9`）

- 旧 `df9b066` 生产镜像：PE10 正常 1 Hz 采样 151 点、9 次边沿，按 216 MHz 折算半周期均值 499.199 ms（范围 469.559～530.627 ms）；故障 4 Hz 由 GDB 硬件断点令启动期 `comm_router_init()` 返回 -11，日志含 `Router initialization failed`、`D6 fault blink at 4 Hz`，ODR 半周期均值 125.087 ms（111.297～130.916 ms）。这是调试器注入结论，不代表真实过流保护已实现，也不是示波器电气波形；真实安全事件触发仍未验证。
- 旧 `df9b066` 上 `run_led` 实板 Ztest 使用 `led_fake`，6 项全部通过（`pass=6, fail=0, skip=0`，耗时 3.488 s），覆盖 1 Hz、4 Hz、重复设置、模式切换及驱动错误恢复。旧测试镜像仍启用了板级 `/leds/status-led` 和 `CONFIG_LED_GPIO=y`，启动时会配置 PE10。`324e66b` 已通过 `tests/run_led/boards/bianliu_comm_f765vg.overlay` 禁用 `status_led` 并设置 `CONFIG_LED_GPIO=n`，实板 Ztest 也在 PE10 未配置的镜像上 6/6 通过。
- 旧 `df9b066` 与 `b8aaff9` 的生产启动日志来自旧 `main.c` 内联路径；PR #12 已改为 `startup.c` 统一判定并在故障时禁止打印 `ready`，`324e66b` 的正常与故障路径已在实板复验。

## 2027-01-01 `main` 实板记录

- 台架：J-Link V9 S/N `150711394`，SWD 1000 kHz，VTref 3.29–3.31 V；CPUID `0x411FC270`，DBGMCU IDCODE `0x10016451`（DEV_ID `0x451`），Flash 1 MiB。`FLASH_OPTCR=0xFFFFAAFD` 未修改，`nDBANK=1` 为 single-bank。
- 当前 60,600 B 镜像烧录：`loadfile` 执行擦除、编程和 `Program & Verify`，影响一个 64 KiB 范围（`build/hw-flash-2663ce5.log`）；烧录前后 `FLASH_OPTCR` 均为 `0xFFFFAAFD`。
- 当前镜像独立只读回读：另起不含 `loadfile`、擦除或编程的 J-Link Commander 会话，日志记录 15 段 `CPU_ReadMem`（前 14 段各 4096 B，末段为对齐读取 3264 B），`savebin` 实际导出 `0x08000000–0x0800ECB7` 共 60,600 B，未出现 `Read from flash cache`（`build/hw-readonly-2663ce5-internal.log`）。导出文件 `build/flash-readback-direct-2663ce5.bin` 与 CI BIN 逐字节一致，SHA-256 为 `597226A996230E904F1526B37E9C074F36649C71E2A8B2A57BB8B817D0F3DA38`。
- 当前镜像启动与 Shell：RTT 输出 Zephyr 4.5.1 横幅、`Bianliu 0.1.0: ready; physical communication links disabled` 和 `USB VBUS disabled; RS485 DE inactive; D6 indicates degraded mode`；`version`、`status`、`route status`、`route stats`、`kernel thread stacks` 返回正确。六口均为 `enabled=1 ready=0 tx_queue=0/16` 且累计 `tx_enqueued=0`；`comm_router` 栈用量 1272/3072 B（unused 1800）；`route enable usb off/on` 只修改管理开关且 ready 始终为 0（`build/rtt-2663ce5-captured.log`）。RTT telnet 输入有少数字符丢失，脚本经重试和响应断言得到完整语义输出。
- 当前镜像安全 GPIO：只读寄存器采样得到 `GPIOC_ODR=0`（PC7=0）、`GPIOD_ODR=0`（PD8=0）、`GPIOC_IDR=0x00009D42`（PC6=1，低有效过流未触发）；18 次间隔 50 ms 采样中 PE10 ODR bit10 先连续 8 次为高、随后连续 9 次为低、再回到高电平，约每 500 ms 翻转（`build/hw-gpio-2663ce5.log`）。
- 历史 `bd90a57` 实板证据（60,480 B，BIN SHA-256 `EB12954A792C798C0CD3507B98EC466CD73F1B38E6B26EEC4ADEB0B212C07E26`）：首次执行 J-Link 擦除/编程、独立只读回读与完整启动/统计/管理开关核验；以下板级特性和注入项也记录于该历史提交，不替代当前提交的上述复验：
  - 时钟：实时 `RCC_CR=0x03077883`，`HSEON/HSERDY/HSEBYP/PLLON/PLLRDY` 均置位；`PLLCFGR=0x29403604`、`CFGR=0x0000940A`，`SystemCoreClock=216000000`。寄存器链路确认 HSE bypass 为预期配置，PH0 物理波形由维护者明确在 PR #4 不检并保持未验证。
  - 复位运行态 `GPIOE_IDR=0x00007BFD`，其中 PE4 为高；原理图确认 PE4 经 R21 连到带 R28 10 kΩ 上拉和 C17 0.1 µF 的 `NRST-8720`。
  - 复位原因：清除 `RCC_CSR.RMVF` 后读回 0；J-Link core-only 复位（`RSetType 1`）保持 0；J-Link 仅驱动复位脚（`RSetType 2`）得到 `0x04000000`（`PINRSTF`）；默认复位策略得到 `0x14000000`（`SFTRSTF|PINRSTF`）。此前粘滞值 `0x1E000000` 同时含 BOR/PIN/POR/SFTRST，不能代表单次原因。
  - SWD-only 复用：在持久 J-Link GDB Server 会话中把 PA15 切至 AF6（`GPIOA_AFRH=0x60000000`）、PB3/PB4 切至 AF11（`GPIOB_AFRL=0x000BB000`）后，目标继续运行，随后仍可再次暂停，并通过 RTT 执行 `version` 得到 `bianliu_comm 0.1.0; protocol=1`。复位后 `GPIOA_MODER=A8000000`、`AFRH=0`，`GPIOB_MODER=00000280`、`AFRL=0`。这是寄存器注入验证；CAN3/SPI3 真实 pinctrl 接入时仍需复验。
- VCAP：现场维护者确认 VCAP1/VCAP2 已飞线补接电容，硬件整改关闭；本轮不再补测电容参数、直流电压或纹波，相关数值仍为未取得。

## 维护者明确不检项（未验证，不阻塞 PR #4）

下列项目由维护者于 2027-01-01 明确不再检查；它们未执行、未验证，不得写成“通过”。

- PH0 的 8 MHz 幅度、边沿及上电稳定性；D6/PE10、PC7/PC6、PD8、PE4 在上电、NRST 和空闲状态下的波形与毛刺。
- PC7/VBUS_EN 及其后级、PC6、PD8、PE4 的静态电压；D6 极性和实际亮灭目检。
- VCAP1/VCAP2 电容参数、直流电压和纹波。
- 真实断电冷启动到首次可查询状态的外部计时；现有 1.181 s 是 J-Link 受控复位且含主机启停开销，不是断电冷启动证据。PR #12 实板复验提交 `324e66b` 已另行完成独立冷上电复测，见上节；本条保留为 PR #4 历史不检项。

## 后续接口阶段验收

六口真实物理收发、CAN3/SPI3 真实 pinctrl 与总线、Ethernet PHY/PE4 输出控制时序、USB 运行期保护、RS485 DE 时序和分片重组，以及最坏负载栈水位、看门狗和异常恢复，仍按各模块 PR 单独验收。

## 后续新板首次联调记录模板

记录芯片 ID、Flash 实际容量/bank 模式、复位原因、固件 SHA-256、8 MHz 输入、主时钟、PE10 极性、PC7/PD8/PE4 电平、RTT 输出与启动耗时。若卡在进入 main 之前，先检查供电、VCAP、HSE bypass 与 SWD 复位连接。

## 2026-12-31 首次联调记录（旧 `df9b066`）

2026-12-31 使用 J-Link Commander/RTT Logger V10.12（S/N 已脱敏）完成首次联调，目标供电约 3.28～3.30 V；当时采用旧自定义 RTT 段和旧 `main.c` 内联运行灯路径，以下仅作历史参考：

- 芯片：STM32F765VG；SW-DP ID `0x5BA02477`，AHB-AP ID `0x74770001`；CPUID `0x411FC270`，`DBGMCU_IDCODE=0x10016451`。
- Flash：容量寄存器 `0x1FF0F442` 读回 `0x0400`，即 1024 KiB。旧镜像 SHA-256 `E54A1726B8152DB10BFB7CEBE9E119C69499B469ED6590B431B4C9D0E3CE23DC` 回读一致。
- 时钟：`RCC_CR=0x03077883`、`RCC_PLLCFGR=0x29403604`、`RCC_CFGR=0x0000940A`，系统时钟 216 MHz。
- RTT：旧自定义段输出启动横幅和 1 Hz 日志；旧布局下出现 RTT 下行旧字节回显，后续归因修正为“布局存在缓存一致性风险 + 1 KiB 缓冲压力 + 工具伪影叠加”，不能仅归因于 D-Cache。
- 电气：PC7 与 PD8 的 `ODR` 均为 0；PC6 的 `IDR` bit6 为 1；PE10 推挽输出以约 500 ms 翻转，灯体目视亮度和电压波形未测量。
- 旧 `df9b066` 实板 Ztest 的 6 项通过结果、PE10 1 Hz/4 Hz 采样详见上节历史记录。
